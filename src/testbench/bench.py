import fcntl
import hashlib
import json
import os
import re
import resource
import shutil
import stat
import subprocess
import tempfile
import time
import zipfile
from contextlib import ExitStack
from pathlib import Path
import host_io
from score_policy import conditional_scores

CODE = Path(__file__).resolve().parent
ROOT = CODE.parents[1]
HOME = ROOT / "testbench"
HOME.mkdir(exist_ok=True)
RUNS = HOME / "runs"
INPUTS = HOME / "inputs"
for folder in (RUNS, INPUTS, HOME / "packages", HOME / "bin"):
    folder.mkdir(exist_ok=True)
SETS = {
    "U1B-FRESH-20261106": ("新均匀随机（无答案，仅计时）", "testbench/inputs/U1B-FRESH-20261106/request.csv", 10**9),
    "U1B": ("均匀随机", "data/uniform_1b/uniform_1b.csv", 10**9),
    "C1B": ("坐标采样", "build/samples/coordinate-full1b.csv", 10**9),
    "M100M": ("机制采样", "build/samples/mechanism-full100m.csv", 10**8),
    "U100M": ("均匀随机", "build/samples/uniform-screen100m.csv", 10**8),
    "U84": ("均匀随机第 84 片", "testbench/inputs/U84/gold.csv", 10**7),
    "U1M": ("均匀随机", "build/samples/uniform01_1m.csv", 10**6),
    "Public": ("公开样本", "data/public/public.csv", 10**6),
}

# Prepared two-column datasets can be used without inventing golden labels.
for manifest_path in INPUTS.glob('*/manifest.json'):
    try:
        metadata = json.loads(manifest_path.read_text(encoding='utf-8'))
        request_path = manifest_path.parent / 'request.csv'
        if metadata.get('unlabeled') and request_path.is_file():
            SETS.setdefault(manifest_path.parent.name, ('性能输入（仅前缀评分）' if metadata.get('score_prefix') else '无答案性能输入',
                            str(request_path.relative_to(ROOT)), int(metadata['rows'])))
        elif metadata.get('audit_gold') and request_path.is_file():
            gold_path = manifest_path.parent / 'gold.csv'
            if gold_path.is_file():
                SETS.setdefault(manifest_path.parent.name, ('赛题要求审计用例',
                                str(gold_path.relative_to(ROOT)), int(metadata['rows'])))
    except (OSError, ValueError, KeyError):
        pass

def read(p):
    return json.loads(p.read_text(encoding="utf-8"))

def save(p, value):
    tmp = p.with_suffix(".new")
    tmp.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding="utf-8")
    # Windows readers may briefly hold a handle without delete sharing. A
    # transient metadata read must not abort a multi-minute estimator run.
    for attempt in range(50):
        try:
            tmp.replace(p)
            break
        except PermissionError:
            if attempt == 49:
                raise
            time.sleep(0.02)

def packages():
    files = [*(ROOT / "dist").rglob("*.zip"), *(HOME / "packages").glob("*.zip")]
    return {str(p.relative_to(ROOT)): p for p in sorted(files) if "generators" not in p.parts}

def digest(p, update=lambda fraction: None):
    h = hashlib.sha256()
    size = p.stat().st_size
    with p.open("rb") as f:
        while chunk := f.read(8 << 20):
            h.update(chunk)
            update(f.tell()/size)
    return h.hexdigest()

def identity(p):
    s = p.stat()
    return [s.st_size, s.st_mtime_ns]

def cached(key):
    folder = INPUTS / key
    try:
        m = read(folder / "manifest.json")
        if (m.get("unlabeled") or m["gold"] == identity(ROOT / SETS[key][1])) and m["input"] == identity(folder / "request.csv"):
            return m
    except (OSError, ValueError, KeyError):
        pass

def helper(name, source, flags=()):
    path = HOME / "bin" / name
    source = ROOT / "tools" / source
    if not path.exists() or path.stat().st_mtime_ns < source.stat().st_mtime_ns:
        subprocess.run(["g++","-O3","-std=c++17",*flags,source,"-o",path.with_suffix(".new")],check=True)
        path.with_suffix(".new").replace(path)
    return path

def execute(job):
    job_started = time.monotonic()
    job["harness_sha256"] = {
        name: digest(CODE / name) for name in (
            "bench.py", "worker.py", "host_io.py", "drive_view.py",
            "compressed_output.py", "scratch_device.py", "linux_score.py",
            "compact_gold.py", "repeat_score.py", "package_io.py", "estimator_process.py", "score_policy.py", "prefix_score.py")
    }
    folder = RUNS / job["id"]
    status = folder / "status.json"
    last = 0
    phase_started = time.monotonic()
    def stage(label, fraction=None, force=False):
        nonlocal last, phase_started
        now = time.monotonic()
        if job.get('phase') != label:
            old = job.get('phase', '等待开始')
            job.setdefault('phase_seconds', {})[old] = job.setdefault('phase_seconds', {}).get(old, 0) + now-phase_started
            phase_started = now
        if not force and job.get("phase")==label and time.monotonic()-last < 1: return
        last=time.monotonic()
        job.update(phase=label, fraction=fraction)
        save(status,job)
    def monitored(cmd, label, watched, log, output, progress=None):
        with log.open("ab") as err, output.open("wb") as out:
            if label == "运行估计器":
                import estimator_process
                def estimator_progress(pid):
                    ratio = None
                    for fd in Path(f"/proc/{pid}/fd").glob("*"):
                        try:
                            if os.readlink(fd) == str(watched):
                                pos = int(re.search(r"pos:\s*(\d+)", Path(f"/proc/{pid}/fdinfo/{fd.name}").read_text())[1])
                                ratio = min(1, pos/watched.stat().st_size)
                                break
                        except (OSError, TypeError):
                            pass
                    stage(label, ratio)
                return estimator_process.run(cmd, out, err, job, estimator_progress)
            proc=subprocess.Popen(cmd, stdout=out, stderr=err)
            try:
                while proc.poll() is None:
                    ratio=None
                    if label == "运行估计器":
                        try:
                            proc_status = Path(f"/proc/{proc.pid}/status").read_text()
                            rss = re.search(r"^VmHWM:\s+(\d+) kB", proc_status, re.M)
                            threads = re.search(r"^Threads:\s+(\d+)", proc_status, re.M)
                            if rss:
                                job["sampled_peak_rss_bytes"] = max(job.get("sampled_peak_rss_bytes", 0), int(rss[1]) * 1024)
                            if threads:
                                job["sampled_max_threads"] = max(job.get("sampled_max_threads", 0), int(threads[1]))
                        except (FileNotFoundError, ProcessLookupError):
                            pass
                    if progress is not None:
                        try:
                            ratio = min(1, int(progress.read_text().strip()) / job["rows"])
                        except (OSError, ValueError):
                            pass
                    for fd in (() if progress is not None else Path(f"/proc/{proc.pid}/fd").glob("*")):
                        try:
                            if os.readlink(fd)==str(watched):
                                pos=int(re.search(r"pos:\s*(\d+)",Path(f"/proc/{proc.pid}/fdinfo/{fd.name}").read_text())[1])
                                ratio=min(1,pos/watched.stat().st_size)
                                break
                        except (OSError,TypeError): pass
                    stage(label,ratio)
                    try: proc.wait(timeout=.4)
                    except subprocess.TimeoutExpired: pass
                if proc.returncode: raise ValueError(f"{label}失败，退出码 {proc.returncode}，详见 run.log")
            finally:
                if proc.poll() is None: proc.kill();proc.wait()
    key=job["dataset"]
    gold=ROOT / SETS[key][1]
    cache=INPUTS/key
    cache.mkdir(exist_ok=True)
    request=cache/"request.csv"
    m=cached(key)
    log=folder/"run.log"
    timing_only = key == "U1B-FRESH-20261106" or bool(m and m.get('unlabeled'))
    if timing_only and (not m or not m.get("unlabeled")):
        raise ValueError("无答案输入尚未生成或身份发生变化")
    if not m:
        original=identity(gold)
        if shutil.disk_usage(cache).free < original[0]+2**30: raise ValueError("准备输入的磁盘空间不足")
        with tempfile.TemporaryDirectory(dir=cache) as temp:
            part=Path(temp)/"request.csv"
            stage("准备输入")
            monitored([helper("strip","strip_labels.cpp"),gold,part],"准备输入",gold,log,folder/"input.json")
            report=read(folder/"input.json")
            if report["rows"]!=SETS[key][2] or original!=identity(gold): raise ValueError("输入行数或黄金文件发生变化")
            h=digest(part,lambda v:stage("校验输入",v))
            part.replace(request)
            m=dict(rows=report["rows"],gold=original,input=identity(request),sha256=h)
            save(cache/"manifest.json",m)
    if timing_only and job.get("storage", "workspace") != "workspace":
        raise ValueError("无答案计时使用 workspace 普通文件")
    job["rows"]=m["rows"]
    job["request_sha256"]=m["sha256"]
    if job["kind"]=="prepare":
        if job.get('gold_mode') == 'compact':
            import compact_gold
            stage('准备精简金标')
            with compact_gold.index(HOME, gold, job):
                pass
        stage('准备完成', force=True)
        job['total_seconds'] = time.monotonic()-job_started
        return
    pack=packages()[job["package"]]
    job["package_sha256"]=digest(pack)
    temp_root = folder
    native = job.get('storage', 'workspace') == 'wsl-local'
    if native:
        from local_files import prepare
        request, gold, temp_root = prepare(ROOT, cache, request, gold, m, job, stage, read, save, identity)
    with tempfile.TemporaryDirectory(dir=temp_root, prefix=job['id']+'-') as temp, ExitStack() as holds:
        area=Path(temp)
        host = not native and host_io.supported(area)
        stage("展开提交包")
        with zipfile.ZipFile(pack) as z:
            entries=z.infolist()
            # Two query fields are preserved; allow comma + signed int32 per
            # row, a header, and the existing reserve without assuming labels.
            prediction_bound = request.stat().st_size + 12*m['rows'] + 64 if timing_only else gold.stat().st_size
            # As with full gold datasets, use gold text size for capacity
            # planning when the input is a declared exact repetition. Add a
            # further byte per row; this is an estimate, not a delay limit.
            if timing_only and m.get('score_prefix') and m.get('repeat_count'):
                prefix = m['score_prefix']
                copies = int(m['repeat_count'])
                if copies <= 0 or int(prefix['rows']) <= 0 or copies*int(prefix['rows']) != m['rows']:
                    raise ValueError('重复输入与前缀行数不匹配')
                prefix_gold = cache/'gold-prefix.csv'
                if digest(prefix_gold) != prefix['sha256']:
                    raise ValueError('前缀金标身份不匹配')
                with prefix_gold.open('rb') as stream:
                    header_bytes = len(stream.readline())
                prediction_bound = header_bytes+(prefix_gold.stat().st_size-header_bytes)*copies+m['rows']
                job['prediction_space_estimate'] = dict(basis='repeated-prefix-gold-plus-one-byte-per-row',bytes=prediction_bound)
            if shutil.disk_usage(area).free < sum(e.file_size for e in entries)+prediction_bound+2**30: raise ValueError("预测输出的磁盘空间不足")
            for e in entries:
                if not (area/e.filename).resolve().is_relative_to(area) or stat.S_ISLNK(e.external_attr>>16): raise ValueError("提交包路径无效")
        import package_io
        job['package_io'] = package_io.extract(pack, area, windows_native=host)
        exe=area/"bin/estimate"
        exe.chmod(0o755)
        out=area/"prediction.csv"
        job['verification_io'] = 'windows-native' if host else 'linux'
        if not native:
            stage("校验输入")
            if host:
                check = holds.enter_context(host_io.verified_request(request, m, cache/"request-verification.json", job['id'], None if timing_only else gold))
                if not timing_only and identity(gold) != m['gold']:
                    raise ValueError('运行前黄金文件发生变化，请重新准备输入')
                job.update(input_verification=check['method'], input_hashed_in=check['hashed_in'])
                if check.get('gold_token'):
                    job['gold_ntfs'] = check['gold_token']
                input_hash = check['sha256']
            else:
                input_hash = digest(request,lambda v:stage("校验输入",v))
            if input_hash != m["sha256"]:
                (cache/"manifest.json").unlink(missing_ok=True)
                raise ValueError("输入哈希不一致，请重新准备输入")
        stage("同步文件")
        os.sync()
        time.sleep(2)
        from drive_view import estimator_paths
        compressed = job.get("storage") == "workspace-compressed"
        with ExitStack() as transport:
            views = holds if compressed else transport
            input_path, output_path = views.enter_context(estimator_paths(request, out, job))
            if compressed:
                import compressed_output
                out = holds.enter_context(compressed_output.prediction(area, output_path.parent, gold.stat().st_size, job))
                output_path = out
            job["environment"] = dict(kernel=os.uname().release, machine=os.uname().machine,
                                      cpu_model=next((line.split(":", 1)[-1].strip()
                                          for line in Path("/proc/cpuinfo").read_text().splitlines()
                                          if line.startswith("model name")), "unknown"),
                                      cpu_affinity=[2], storage=job["estimator_io"],
                                      msize=job.get("estimator_msize"), cache=job.get("estimator_cache"),
                                      prediction=job.get("prediction_storage", job["estimator_io"]))
            stage("运行估计器",0,True)
            monitored(["taskset","-c","2",exe,"-in",input_path,"-out",output_path],
                      "运行估计器",input_path,log,folder/"stdout.log")
        s=log.read_text(errors="replace")
        for key2,field in [("query","query_cpu_s"),("init","init_cpu_s")]:
            match=re.search(r"\b"+field+r"[= ]([\d.]+)",s)
            if match: job[key2]=float(match[1])
        if compressed:
            stage("同步预测")
            with out.open("rb") as prediction_file:
                os.fsync(prediction_file.fileno())
        if timing_only:
            label = "核对输出字段与行序（不评分）"
            stage(label)
            native_verifier = host_io.request_output_verifier(HOME) if host else None
            verifier = native_verifier or helper('verify-unlabeled', 'verify_unlabeled_output.cpp', ['-DSCORE_LINUX_SHA256'])
            names = [host_io.windows_path(p) for p in (request, out)] if native_verifier else [request, out]
            job['output_verifier_sha256'] = digest(verifier)
            job['output_verifier_source_sha256'] = digest(ROOT/'tools/verify_unlabeled_output.cpp')
            monitored([verifier, *names], label, out, log, folder/'output-verification.json')
            summary = read(folder/'output-verification.json')
            output_rows = summary['rows']
            job['output_sha256'] = summary['sha256']
            job['all_query_fields_match'] = summary['all_query_fields_match']
            job['all_delays_nonnegative_int32'] = summary['all_delays_nonnegative_int32']
            job['output_validation'] = 'all-rows-query-order-int32'
            if output_rows != m['rows']:
                raise ValueError('预测输出行数不完整')
            job.update(scoring_executed=False, timing_purpose="unlabeled-performance",
                       output_rows=output_rows, output_bytes=out.stat().st_size, accuracy_evaluated=False)
            if m.get('score_prefix'):
                import prefix_score
                stage('评分前缀')
                prefix_score.run(HOME, cache, area, out, folder, job, m)
        else:
            stage("评分")
            windows_scorer = host_io.scorer(HOME) if host and not compressed else None
            if compressed:
                import linux_score
                scorer_path = linux_score.scorer(HOME)
            else:
                scorer_path = windows_scorer or helper("score-buffered","score_output.cpp",["-DSCORE_BUFFER_BYTES=8388608"])
            job["scorer_sha256"] = digest(scorer_path)
            job["scoring_executed"] = True
            if job.get('repeat_of'):
                import repeat_score
                try:
                    repeat_score.reuse(job, RUNS, folder, cache, gold, out,
                                       host_io.digest if host and not compressed else digest)
                except (OSError, ValueError, subprocess.SubprocessError) as exc:
                    job['repeat_verification'] = str(exc)
            if job["scoring_executed"] and compressed:
                linux_score.run(HOME, gold, out, folder, monitored, job)
            elif job["scoring_executed"]:
                progress = None
                if windows_scorer:
                    progress = area/"score.progress"
                    score_cmd = [windows_scorer, host_io.windows_path(gold), host_io.windows_path(out),
                                 "--progress", host_io.windows_path(progress)]
                else:
                    score_cmd = [scorer_path,gold,out]
                    if job.get('gold_mode') == 'compact':
                        job['compact_fallback'] = '当前存储使用原始金标评分器'
                job["scorer_backend"] = "windows-native" if windows_scorer else "linux"
                compact_done = False
                if windows_scorer and job.get('gold_mode') == 'compact':
                    import compact_gold
                    try:
                        with compact_gold.index(HOME, gold, job) as index:
                            monitored([windows_scorer, "--compact", host_io.windows_path(index), *score_cmd[2:]],
                                      "评分", gold, log, folder/"score.json", progress)
                        job["scorer_backend"] = "windows-native-compact-gold"
                        compact_done = True
                    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
                        job['compact_fallback'] = str(exc)
                if not compact_done:
                    monitored(score_cmd,"评分",gold,log,folder/"score.json",progress)
            result=read(folder/"score.json")
            if result["rows"]!=m["rows"] or not result["all_query_fields_match"]: raise ValueError("预测行或顺序校验失败")
            job["score_sha256"] = digest(folder/"score.json")
            job["accuracy"]=result["accuracy"]
            # Preserve a byte-for-byte comparison after the temporary prediction is removed.
            job["output_bytes"]=out.stat().st_size
            if 'output_sha256' in result:
                job['output_sha256'] = result['output_sha256']
            elif not job.get('output_sha256'):
                stage("校验预测")
                job["output_sha256"]=host_io.digest(out) if host else digest(out,lambda v:stage("校验预测",v))
            job["timing_purpose"] = "compressed-file-validation" if compressed else "submission-score"
            if m["rows"]==10**9 and not compressed:
                job.update(conditional_scores(result['accuracy'],job['cpu']))
    job['output_deleted'] = not out.exists()
    stage('清理完成', force=True)
    job['total_seconds'] = time.monotonic()-job_started
    job['repeat_seconds'] = job['total_seconds']-job.get('local_cache_seconds', 0)

