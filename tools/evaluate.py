"""Linux/WSL evidence runner. Estimator execution and scoring never overlap.

Each manifest item starts a new estimator process; shard CPU sums are diagnostics,
never a substitute for one complete 1B-input invocation or a platform time score.
"""
import argparse
import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import signal
import stat
import subprocess
import sys
import time
import zipfile

ROOT = Path(__file__).resolve().parents[1]
RSS_LIMIT = 2_000_000_000
COMPARISON_COUNTERS = ('improved_absolute_error', 'harmed_absolute_error', 'equal_absolute_error',
    'official_score_improved', 'official_score_harmed', 'official_score_equal',
    'original_exact_harmed', 'new_overestimate', 'prediction_lowered', 'prediction_raised', 'prediction_unchanged')


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def inside(path):
    path = Path(path).resolve()
    if not path.is_relative_to(ROOT):
        raise ValueError('Path must stay inside this workspace: ' + str(path))
    return path


def save(path, value):
    pending = path.with_suffix(path.suffix + '.tmp')
    pending.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + '\n', encoding='utf-8')
    pending.replace(path)


def stamp():
    return datetime.datetime.now(datetime.timezone.utc).isoformat()


def file_identity(path):
    return dict(path=str(path), bytes=path.stat().st_size, sha256=sha(path))


def output_stat(path):
    value = path.lstat()
    if not stat.S_ISREG(value.st_mode):
        raise ValueError('Estimator output must be a regular file, not a symlink: ' + str(path))
    return {key: getattr(value, 'st_' + key) for key in ('dev', 'ino', 'size', 'mtime_ns', 'ctime_ns', 'nlink')}


def reference_identity(path):
    before = output_stat(path)
    identity = file_identity(path)
    after = output_stat(path)
    if before != after:
        raise ValueError('Reference changed while hashing: ' + str(path))
    return dict(identity, stat_snapshot=after)


def scoring_identity(args, input_info, output_info):
    """Bind score reuse to content identities and detect changes between repeats."""
    def checked_input(info):
        path = Path(info['path'])
        snapshot = output_stat(path)
        # Unchanged stat reuses the initial full-file hash; final acceptance
        # independently hashes every input/golden again. Changed files rehash now.
        digest = info['sha256'] if snapshot == info['stat_snapshot'] else sha(path)
        return dict(path=str(path), bytes=snapshot['size'], sha256=digest, stat=snapshot)
    result = dict(input=checked_input(input_info), golden=checked_input(input_info['golden']),
                scorer=file_identity(args.scorer),
                output=dict(bytes=output_info['bytes'], sha256=output_info['sha256']))
    if getattr(args, 'reference_identity', None):
        result['reference_output'] = checked_input(args.reference_identity)
    return result


def reusable_score(reference, identity):
    return bool(reference and not reference.get('failure') and 'score' in reference and
                reference.get('scoring', {}).get('executed') is True and
                reference['scoring'].get('returncode') == 0 and
                reference.get('scoring_identity') == identity)


def discard_repeated_output(args, evidence, record, index, repeat):
    """Delete only this fresh invocation's fully scored, identical repeat CSV."""
    expected = args.out_dir / f'{index + 1:04d}-r{repeat + 1:02d}.csv'
    target = Path(record['output'])
    if (args.retain_outputs != 'first' or repeat < 1 or record.get('failure') or
            not record.get('output_created_by_this_run') or target != expected or
            not record.get('repeat_output_comparison', {}).get('identical_sha256')):
        raise ValueError('Output is not an eligible verified repeat')
    for path in (target, *target.parents):
        if path.is_symlink():
            raise ValueError('Refusing output deletion through a symlink: ' + str(path))
        if path == ROOT:
            break
    folder = args.out_dir.resolve(strict=True)
    resolved = target.resolve(strict=True)
    if resolved != expected or resolved.parent != folder or not resolved.is_relative_to(ROOT):
        raise ValueError('Output deletion escaped this fresh evidence directory')
    protected = [args.binary, args.assets, args.scorer, Path(__file__).resolve()]
    protected += [Path(item[field]['path']) if field else Path(item['path'])
                  for item in evidence['inputs'] for field in ('', 'golden')]
    protected += [Path(evidence[key]['path']) for key in ('manifest', 'package', 'reference_output') if evidence.get(key)]
    if any(resolved == path.resolve() or resolved.is_relative_to(path.resolve()) for path in protected):
        raise ValueError('Refusing deletion of an input, golden, executable or asset')
    current = output_stat(target)
    if current != record['output_stat_after_scoring'] or current['nlink'] != 1:
        raise ValueError('Output changed after scoring or has another hard link')
    target.unlink()
    record.update(output_retained=False, output_deleted_utc=stamp(),
                  output_deletion_reason='retain-outputs=first; strict score (executed or identity-verified reuse) and SHA256 match saved before deletion')


def asset_identity(directory):
    files = {p.relative_to(directory).as_posix(): file_identity(inside(p)) for p in sorted(directory.rglob('*')) if p.is_file()}
    if not files:
        raise ValueError('Empty asset directory')
    canonical = json.dumps({name: [item['bytes'], item['sha256']] for name, item in files.items()}, sort_keys=True, separators=(',', ':')).encode()
    return dict(path=str(directory), tree_sha256=hashlib.sha256(canonical).hexdigest(), files=files)


def platform_identity():
    cpuinfo = Path('/proc/cpuinfo').read_text()
    match = re.search(r'^model name\s*:\s*(.+)$', cpuinfo, re.M)
    return dict(uname=list(platform.uname()), python=sys.version,
                cpu_model=match.group(1) if match else None,
                online_cpus=os.cpu_count(), affinity=sorted(os.sched_getaffinity(0)),
                kernel_version=Path('/proc/version').read_text().strip(),
                timing_source='os.wait4 ru_utime + ru_stime; complete child lifetime',
                rss_source='max(sampled /proc/PID/status VmHWM, wait4 ru_maxrss*1024)',
                thread_observation='sampled /proc/PID/status Threads and task children; transient activity between samples is not proved absent')


def package_identity(path, binary, assets):
    identity = file_identity(path)
    identity['zip_limit_pass'] = identity['bytes'] <= 104_857_600
    if not identity['zip_limit_pass']:
        raise ValueError('Package exceeds 100 MiB (104,857,600 bytes)')
    with zipfile.ZipFile(path) as archive:
        names = archive.namelist()
        expected = {'bin/estimate': binary['sha256']}
        expected.update({'bin/assets/' + name: item['sha256'] for name, item in assets['files'].items()})
        if len(names) != len(set(names)) or set(names) != set(expected):
            raise ValueError('Package payload names differ from selected binary/assets')
        for name, digest in expected.items():
            with archive.open(name) as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != digest:
                    raise ValueError('Package payload differs: ' + name)
        if not archive.getinfo('bin/estimate').external_attr >> 16 & 0o111:
            raise ValueError('Packaged estimator lacks executable permission')
    identity['all_payload_hashes_match_selected_binary_and_assets'] = True
    return identity


def load_inputs(args):
    if args.manifest:
        manifest = inside(args.manifest)
        content = json.loads(manifest.read_text(encoding='utf-8-sig'))
        items = content.get('shards', content.get('inputs')) if isinstance(content, dict) else content
        if not isinstance(items, list) or not items:
            raise ValueError('Manifest must be a nonempty list or {"shards": [...]}')
        base = manifest.parent
    else:
        manifest, items, base = None, args.input, Path.cwd()
    result = []
    for item in items:
        entry = dict(item) if isinstance(item, dict) else {'path': item}
        path = inside(base / entry['path'])
        if not path.is_file():
            raise ValueError('Missing input: ' + str(path))
        identity = file_identity(path)
        identity['stat_snapshot'] = output_stat(path)
        if entry.get('sha256') and entry['sha256'].lower() != identity['sha256']:
            raise ValueError('Manifest SHA256 mismatch: ' + str(path))
        golden_value = entry.get('golden', args.golden)
        golden_path = inside(base / golden_value) if golden_value else path
        if not golden_path.is_file():
            raise ValueError('Missing golden CSV: ' + str(golden_path))
        golden_identity = dict(identity) if golden_path == path else file_identity(golden_path)
        golden_identity['stat_snapshot'] = output_stat(golden_path)
        if entry.get('golden_sha256') and entry['golden_sha256'].lower() != golden_identity['sha256']:
            raise ValueError('Manifest golden SHA256 mismatch: ' + str(golden_path))
        with path.open('rb') as stream:
            input_header = stream.readline(1024).rstrip(b'\r\n')
        with golden_path.open('rb') as stream:
            golden_header = stream.readline(1024).rstrip(b'\r\n')
        expected_header = b'From,To' if golden_value else b'From,To,delay'
        if input_header != expected_header or golden_header != b'From,To,delay':
            raise ValueError('Expected two-column input with separate --golden, otherwise three-column golden input')
        identity['input_format'] = 'request_two_columns' if golden_value else 'golden_three_columns'
        identity['golden'] = golden_identity
        if 'rows' in entry:
            if not isinstance(entry['rows'], int) or isinstance(entry['rows'], bool) or entry['rows'] <= 0:
                raise ValueError('Expected rows must be a positive integer')
            identity['expected_rows'] = entry['rows']
        result.append(identity)
    if len({item['path'] for item in result}) != len(result):
        raise ValueError('Duplicate input path in manifest')
    return result, file_identity(manifest) if manifest else None


def process_state(pid):
    values = {}
    for line in Path(f'/proc/{pid}/status').read_text().splitlines():
        if ':' in line:
            key, value = line.split(':', 1)
            values[key] = value.strip()
    rss = int(values.get('VmHWM', '0').split()[0]) * 1024
    threads = int(values.get('Threads', '0'))
    children = set()
    for task in Path(f'/proc/{pid}/task').iterdir():
        try:
            children.update(int(x) for x in (task / 'children').read_text().split())
        except (FileNotFoundError, ProcessLookupError):
            pass
    return rss, threads, children


def run_one(args, input_info, folder, index, repeat, score_reference=None):
    stem = f'{index + 1:04d}-r{repeat + 1:02d}'
    output, log = folder / (stem + '.csv'), folder / (stem + '.log')
    record_path = folder / (stem + '.run.json')
    if output.exists() or output.is_symlink():
        raise ValueError('Output already exists before this run: ' + str(output))
    cmd = [str(args.binary)]
    if not args.native_invocation:
        cmd += ['--graph', str(args.assets), '--model', str(args.assets)]
    cmd += ['-in', input_info['path'], '-out', str(output)]
    if args.cpu is not None:
        cmd = ['taskset', '-c', str(args.cpu)] + cmd
    env = os.environ.copy()
    enforced = {key: '1' for key in ['OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS', 'NUMEXPR_NUM_THREADS']}
    env.update(enforced)
    record = dict(schema=1, started_utc=stamp(), input=input_info, command=cmd, cwd=str(ROOT),
                  record_path=str(record_path),
                  enforced_environment=enforced, output=str(output), log=str(log), repeat=repeat + 1,
                  native_invocation=args.native_invocation,
                  output_existed_before_run=False, output_created_by_this_run=False, output_retained=False,
                  rss_limit_bytes=args.rss_limit, timeout_s=args.timeout, sample_interval_s=args.sample_interval,
                  scope='one estimator process; scorer starts only after estimator exits')
    save(record_path, record)
    peak = max_threads = max_children = 0
    failure = None
    started = time.monotonic()
    proc = None
    with log.open('xb') as errors:
        try:
            proc = subprocess.Popen(cmd, cwd=ROOT, stdout=errors, stderr=errors, env=env, start_new_session=True)
            while True:
                try:
                    rss, threads, children = process_state(proc.pid)
                    peak = max(peak, rss)
                    max_threads = max(max_threads, threads)
                    max_children = max(max_children, len(children))
                except (FileNotFoundError, ProcessLookupError):
                    pass
                if peak > args.rss_limit:
                    failure = 'rss_limit_exceeded'
                elif max_threads > 1:
                    failure = 'multiple_threads_observed'
                elif max_children:
                    failure = 'child_process_observed'
                elif time.monotonic() - started > args.timeout:
                    failure = 'wall_timeout'
                if failure:
                    try:
                        os.killpg(proc.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    _, status, usage = os.wait4(proc.pid, 0)
                    break
                pid, status, usage = os.wait4(proc.pid, os.WNOHANG)
                if pid:
                    break
                time.sleep(args.sample_interval)
            proc.returncode = os.waitstatus_to_exitcode(status)
        except BaseException:
            if proc is not None and proc.returncode is None:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                    _, status, usage = os.wait4(proc.pid, 0)
                    proc.returncode = os.waitstatus_to_exitcode(status)
                except (ProcessLookupError, ChildProcessError):
                    pass
            raise
    wall = time.monotonic() - started
    peak = max(peak, usage.ru_maxrss * 1024)
    if peak > args.rss_limit:
        failure = 'rss_limit_exceeded'
    if proc.returncode and failure is None:
        failure = 'nonzero_exit'
    record.update(finished_utc=stamp(), returncode=proc.returncode, failure=failure,
                  cpu_s=usage.ru_utime + usage.ru_stime, user_s=usage.ru_utime, system_s=usage.ru_stime,
                  wall_s=wall, peak_rss_bytes=peak, sampled_max_threads=max_threads,
                  sampled_max_direct_children=max_children,
                  output_retained=output.exists() or output.is_symlink(),
                  estimator_fields={k: float(v) for k, v in re.findall(r'(\w+)=([0-9.eE+-]+)', log.read_text(errors='replace'))})
    save(record_path, record)
    if failure:
        return record
    if not output.is_file():
        record['failure'] = 'missing_output'
        save(record_path, record)
        return record
    # Output hashing and correctness scoring are outside estimator CPU/wall measurement.
    before_scoring = output_stat(output)
    record['output_created_by_this_run'] = True
    record['output_identity'] = file_identity(output)
    record['scoring_identity'] = scoring_identity(args, input_info, record['output_identity'])
    score_cmd = [str(args.scorer), input_info['golden']['path'], str(output)]
    if getattr(args, 'reference_identity', None):
        reference = args.reference_identity
        record['reference_output'] = reference
        expected_reference = dict(path=reference['path'], bytes=reference['bytes'], sha256=reference['sha256'], stat=reference['stat_snapshot'])
        if record['scoring_identity']['reference_output'] != expected_reference:
            record['failure'] = 'reference_output_changed_before_scoring'
            save(record_path, record)
            return record
        score_cmd.append(reference['path'])
    if args.reuse_identical_score and reusable_score(score_reference, record['scoring_identity']):
        record['score'] = dict(score_reference['score'])
        record['score_reused_from'] = score_reference['record_path']
        record['score_reuse_basis'] = dict(
            identity=record['scoring_identity'],
            first_full_score_record=file_identity(Path(score_reference['record_path'])),
            verification='Full output SHA matched; same input/golden content identity and stat, same scorer SHA; final input/golden hashes remain mandatory')
        record['scoring'] = dict(executed=False, method='identical_output_sha256_reuse',
                                 command=None, returncode=None, wall_s=0, stderr='')
    else:
        score_start = time.monotonic()
        scored = subprocess.run(score_cmd, cwd=ROOT, capture_output=True, text=True)
        record['scoring'] = dict(executed=True, method='strict_full_csv', command=score_cmd,
                                 returncode=scored.returncode,
                                 wall_s=time.monotonic() - score_start, stderr=scored.stderr)
        if scored.returncode:
            record['failure'] = 'scorer_rejected_output'
        else:
            record['score'] = json.loads(scored.stdout)
            if getattr(args, 'reference_identity', None) and (
                    not record['score'].get('all_reference_query_fields_match') or
                    record['score'].get('comparison', {}).get('rows') != record['score']['rows']):
                record['failure'] = 'missing_strict_reference_comparison'
    if 'score' in record:
        if input_info.get('expected_rows') is not None and input_info['expected_rows'] != record['score']['rows']:
            record['failure'] = 'manifest_row_count_mismatch'
    if scoring_identity(args, input_info, record['output_identity']) != record['scoring_identity']:
        record['failure'] = 'scoring_inputs_changed'
    record['output_stat_after_scoring'] = output_stat(output)
    if record['output_stat_after_scoring'] != before_scoring:
        record['failure'] = 'output_changed_during_scoring'
    save(record_path, record)
    return record


def aggregate(records):
    scored = [record['score'] for record in records if not record.get('failure') and 'score' in record]
    rows = sum(item['rows'] for item in scored)
    result = dict(rows=rows, accepted_runs=len(scored), attempted_runs=len(records),
                  restart_cpu_s_sum=math.fsum(item['cpu_s'] for item in records if 'cpu_s' in item),
                  restart_wall_s_sum=math.fsum(item['wall_s'] for item in records if 'wall_s' in item),
                  peak_rss_bytes=max((item.get('peak_rss_bytes', 0) for item in records), default=0),
                  sampled_max_threads=max((item.get('sampled_max_threads', 0) for item in records), default=0),
                  timing_interpretation='sum of separate process lifetimes including repeated startup; not a single full-input time or platform score')
    if rows:
        result.update(accuracy=100 * math.fsum(item.get('score_sum', item['accuracy'] * item['rows'] / 100) for item in scored) / rows,
                      mae=math.fsum(item['mae'] * item['rows'] for item in scored) / rows,
                      exact=sum(item['exact'] for item in scored))
        for key in ('mean_signed_error',):
            if all(key in item for item in scored):
                result[key] = math.fsum(item[key] * item['rows'] for item in scored) / rows
        for key in ('under', 'over'):
            if all(key in item for item in scored):
                result[key] = sum(item[key] for item in scored)
        if all('comparison' in item for item in scored):
            result['comparison'] = aggregate_comparisons([item['comparison'] for item in scored])
    return result


def aggregate_comparisons(items):
    rows = sum(item['rows'] for item in items)
    reference_sum = math.fsum(item['reference']['score_sum'] for item in items)
    delta_sum = math.fsum(item['score_delta_sum'] for item in items)
    reference = dict(rows=rows, score_sum=reference_sum, accuracy=100 * reference_sum / rows,
        mae=math.fsum(item['reference']['mae'] * item['rows'] for item in items) / rows,
        mean_signed_error=math.fsum(item['reference']['mean_signed_error'] * item['rows'] for item in items) / rows,
        **{key: sum(item['reference'][key] for item in items) for key in ('exact', 'under', 'over')})
    return dict(rows=rows, reference=reference, score_delta_sum=delta_sum, accuracy_delta=100 * delta_sum / rows,
        **{key: sum(item[key] for item in items) for key in COMPARISON_COUNTERS})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    inputs = parser.add_mutually_exclusive_group(required=True)
    inputs.add_argument('--input', action='append', help='Golden CSV; repeat for explicitly ordered shards')
    inputs.add_argument('--manifest', type=Path, help='JSON list or {shards:[{path,golden?,rows?,sha256?,golden_sha256?}]}; paths relative to manifest')
    parser.add_argument('--golden', type=Path, help='Single-input mode: run two-column --input, score against this separate three-column golden')
    parser.add_argument('--reference-output', type=Path,
                        help='Single-input mode: strictly compare each prediction with this existing frozen prediction CSV; disables score reuse')
    parser.add_argument('--binary', type=Path, default=ROOT / 'runtime/estimate')
    parser.add_argument('--assets', type=Path, default=ROOT / 'runtime/assets')
    parser.add_argument('--native-invocation', action='store_true',
                        help='Pass only -in/-out to estimator; assets must be exactly binary.parent/assets')
    parser.add_argument('--scorer', type=Path, default=ROOT / 'build/bin/score')
    parser.add_argument('--package', type=Path, help='Optional ZIP; require exact payload correspondence and <=100 MiB (104,857,600 bytes)')
    parser.add_argument('--out-dir', type=Path, required=True, help='New directory; never overwrites prior evidence')
    parser.add_argument('--cpu', type=int, help='Estimator CPU affinity; scorer is run afterward')
    parser.add_argument('--timeout', type=float, default=3600, help='Per-process wall deadline in seconds')
    parser.add_argument('--rss-limit', type=int, default=RSS_LIMIT, help='May tighten but never exceed decimal 2GB')
    parser.add_argument('--sample-interval', type=float, default=.01)
    parser.add_argument('--repeats', type=int, default=1, help='5 for local output-consistency evidence')
    parser.add_argument('--retain-outputs', choices=('all', 'first'), default='all',
                        help='first deletes later per-input repeat CSVs only after complete scoring and matching SHA256 evidence is saved')
    parser.add_argument('--reuse-identical-score', action='store_true',
                        help='Reuse a prior strict score only for identical full output SHA and identical input/golden/scorer identities')
    parser.add_argument('--accuracy-min', type=float, help='Require weighted accuracy strictly greater than this value')
    args = parser.parse_args()
    if sys.platform != 'linux':
        parser.error('Run this command inside Linux/WSL')
    if not 0 < args.rss_limit <= RSS_LIMIT or not 0 < args.timeout <= 86400 or not .001 <= args.sample_interval <= .1 or args.repeats < 1:
        parser.error('Invalid RSS limit, timeout, sampling interval, or repeats')
    if args.accuracy_min is not None and not 0 <= args.accuracy_min <= 100:
        parser.error('accuracy-min must be between 0 and 100')
    if args.golden is not None and (args.manifest is not None or len(args.input or []) != 1):
        parser.error('--golden requires exactly one --input; use each manifest entry golden field for shards')
    if args.reference_output is not None:
        if args.manifest is not None or len(args.input or []) != 1:
            parser.error('--reference-output requires exactly one --input, without --manifest')
        if args.reuse_identical_score:
            parser.error('--reference-output cannot be combined with --reuse-identical-score')
        args.reference_output = inside(args.reference_output)
        if not args.reference_output.is_file():
            parser.error('Missing reference output CSV')
    if args.cpu is not None and args.cpu not in os.sched_getaffinity(0):
        parser.error('Requested CPU is outside current affinity')
    for name in ('binary', 'assets', 'scorer', 'out_dir'):
        setattr(args, name, inside(getattr(args, name)))
    if not args.binary.is_file() or not args.scorer.is_file() or not args.assets.is_dir():
        parser.error('Missing binary, scorer or assets; build scorer first with tools/project.py build-scorer')
    if args.native_invocation and args.assets != args.binary.parent / 'assets':
        parser.error('--native-invocation requires --assets exactly at binary.parent/assets')
    if args.out_dir.exists():
        parser.error('Output directory already exists; choose a fresh evidence directory')
    args.out_dir.mkdir(parents=True)
    summary_path = args.out_dir / 'summary.json'
    evidence = dict(schema=1, started_utc=stamp(), status='preparing', argv=sys.argv,
                    platform=platform_identity(), evaluator=file_identity(Path(__file__).resolve()), runs=[],
                    query_uniqueness_verified=False,
                    native_invocation=args.native_invocation,
                    reuse_identical_score=args.reuse_identical_score,
                    output_retention_policy=args.retain_outputs,
                    acceptance_limits=dict(rss_bytes=args.rss_limit, sampled_threads=1, timeout_s=args.timeout,
                                           accuracy_strictly_greater_than=args.accuracy_min),
                    cautions=['Local timing is not platform timing.',
                              'Input SHA does not establish sampling identity, cross-dataset exclusion or an unseen test.',
                              'Hashing inputs before execution warms the filesystem cache; no cold-cache claim.',
                              'RSS and thread guards are sampled; wait4 independently supplies lifetime peak RSS.'])
    save(summary_path, evidence)
    try:
        evidence['binary'] = file_identity(args.binary)
        evidence['assets'] = asset_identity(args.assets)
        evidence['scorer'] = file_identity(args.scorer)
        evidence['inputs'], evidence['manifest'] = load_inputs(args)
        args.reference_identity = None
        if args.reference_output is not None:
            args.reference_identity = reference_identity(args.reference_output)
            with args.reference_output.open('rb') as stream:
                if stream.readline(1024).rstrip(b'\r\n') != b'From,To,delay':
                    raise ValueError('Invalid reference CSV header')
            evidence['reference_output'] = args.reference_identity
        if args.package:
            args.package = inside(args.package)
            evidence['package'] = package_identity(args.package, evidence['binary'], evidence['assets'])
        evidence['status'] = 'running'
        save(summary_path, evidence)
        print(json.dumps({'status': 'running', 'inputs': len(evidence['inputs']), 'repeats': args.repeats, 'summary': str(summary_path)}), flush=True)
        first_outputs = {}
        first_full_scores = {}
        for repeat in range(args.repeats):
            for index, input_info in enumerate(evidence['inputs']):
                record = run_one(args, input_info, args.out_dir, index, repeat,
                                 first_full_scores.get(input_info['path']))
                record_path = args.out_dir / f'{index + 1:04d}-r{repeat + 1:02d}.run.json'
                if not record['failure']:
                    first = first_outputs.setdefault(input_info['path'], record['output_identity'])
                    record['repeat_output_comparison'] = dict(
                        first_successful_output=first['path'], first_sha256=first['sha256'],
                        identical_sha256=record['output_identity']['sha256'] == first['sha256'])
                    if not record['repeat_output_comparison']['identical_sha256']:
                        record['failure'] = 'inconsistent_output_sha256'
                    if not record['failure'] and record['scoring']['executed']:
                        first_full_scores.setdefault(input_info['path'], record)
                evidence['runs'].append(record)
                evidence['aggregate'] = aggregate(evidence['runs'])
                save(record_path, record)
                save(summary_path, evidence)
                if args.retain_outputs == 'first' and repeat > 0 and not record['failure']:
                    # Both evidence files now contain the full score and comparison.
                    # The estimator has exited; output I/O remains in its measured lifetime.
                    discard_repeated_output(args, evidence, record, index, repeat)
                    save(record_path, record)
                    save(summary_path, evidence)
                print(json.dumps({'input': index + 1, 'repeat': repeat + 1, 'failure': record['failure'],
                                  'cpu_s': record['cpu_s'], 'peak_rss_bytes': record['peak_rss_bytes'],
                                  'accuracy': record.get('score', {}).get('accuracy')}), flush=True)
                if record['failure']:
                    raise RuntimeError('Run failed: ' + record['failure'])
        evidence['artifacts_unchanged'] = (
            file_identity(args.binary) == evidence['binary'] and
            asset_identity(args.assets) == evidence['assets'] and
            file_identity(args.scorer) == evidence['scorer'] and
            (not args.package or file_identity(args.package)['sha256'] == evidence['package']['sha256']))
        checked_inputs = {}
        for item in evidence['inputs']:
            checked_inputs[item['path']] = item['sha256']
            checked_inputs[item['golden']['path']] = item['golden']['sha256']
        evidence['inputs_and_goldens_unchanged'] = all(sha(path) == digest for path, digest in checked_inputs.items())
        evidence['inputs_unchanged'] = evidence['inputs_and_goldens_unchanged']
        evidence['reference_output_unchanged'] = (args.reference_identity is None or
            reference_identity(args.reference_output) == args.reference_identity)
        consistency = []
        for item in evidence['inputs']:
            runs = [record for record in evidence['runs'] if record['input']['path'] == item['path']]
            consistency.append(dict(input=item['path'], completed_repeats=len(runs),
                                    identical_output_sha256=len({record['output_identity']['sha256'] for record in runs}) == 1))
        evidence['consistency'] = consistency
        evidence['consistency_five_runs_verified'] = args.repeats >= 5 and all(item['identical_output_sha256'] for item in consistency)
        evidence['input_rows_per_repeat'] = sum(record['score']['rows'] for record in evidence['runs'] if record['repeat'] == 1)
        evidence['per_repeat'] = [aggregate([record for record in evidence['runs'] if record['repeat'] == repeat + 1]) for repeat in range(args.repeats)]
        if len(evidence['inputs']) == 1:
            evidence['single_input_process_timing'] = dict(rows=evidence['input_rows_per_repeat'], repetitions=args.repeats,
                mean_cpu_s=math.fsum(record['cpu_s'] for record in evidence['runs']) / args.repeats,
                mean_wall_s=math.fsum(record['wall_s'] for record in evidence['runs']) / args.repeats,
                scope='complete local single-input execution; no platform time-score inference')
        evidence['accuracy_target_pass'] = args.accuracy_min is None or evidence['aggregate']['accuracy'] > args.accuracy_min
        evidence['status'] = 'passed_local_checks' if (
            evidence['artifacts_unchanged'] and evidence['inputs_unchanged'] and evidence['accuracy_target_pass'] and
            evidence['reference_output_unchanged'] and
            all(item['identical_output_sha256'] for item in consistency)) else 'failed_local_checks'
    except BaseException as error:
        evidence['status'] = 'failed'
        evidence['error'] = f'{type(error).__name__}: {error}'
    evidence['finished_utc'] = stamp()
    save(summary_path, evidence)
    print(json.dumps({'status': evidence['status'], 'summary': str(summary_path), 'aggregate': evidence.get('aggregate'), 'error': evidence.get('error')}), flush=True)
    return 0 if evidence['status'] == 'passed_local_checks' else 1


if __name__ == '__main__':
    sys.exit(main())
