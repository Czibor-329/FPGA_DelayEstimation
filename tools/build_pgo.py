"""Reproducible GCC PGO build using explicitly declared development CSVs.

Linux/WSL only. The frozen runtime binary and assets are never modified.
Example (inspect the plan first, then omit --plan to execute):
  python3 tools/build_pgo.py --run-dir build/pgo/candidate-01 \
    --data-role development --train-input data/public/public.csv --plan
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shlex
import shutil
import signal
import subprocess
import sys
import time


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src/ring/estimate.cpp"
BASE_FLAGS = ["-O3", "-std=c++17", "-mavx2", "-mtune=alderlake", "-static", "-s"]
RSS_LIMIT = 2_000_000_000
REGISTERED_UNIFORM_DEVELOPMENT = {
    ROOT / "data/uniform_1b" / f"data_{number:02d}.csv" for number in range(1, 6)
}
REGISTERED_UNIFORM_SAMPLE = ROOT / "build/samples/uniform01_1m.csv"
REGISTERED_UNIFORM_REQUEST = ROOT / "build/samples/uniform01_1m.request.csv"


def sha(path):
    with Path(path).open("rb") as stream:
        digest = hashlib.sha256()
        while block := stream.read(8 << 20):
            digest.update(block)
        return digest.hexdigest()


def inside(path, base=ROOT):
    path = Path(path).resolve()
    if not path.is_relative_to(base.resolve()):
        raise ValueError(f"Path is outside {base}: {path}")
    return path


def save(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def registered_sample_provenance(path, input_sha256):
    if path not in (REGISTERED_UNIFORM_SAMPLE, REGISTERED_UNIFORM_REQUEST):
        return {}
    sample_metadata_path = REGISTERED_UNIFORM_SAMPLE.with_suffix(".json")
    sample_metadata = json.loads(sample_metadata_path.read_text())
    expected_source = ROOT / "data/uniform_1b/data_01.csv"
    golden_hash = input_sha256 if path == REGISTERED_UNIFORM_SAMPLE else sha(REGISTERED_UNIFORM_SAMPLE)
    if (Path(sample_metadata.get("source", "")).resolve() != expected_source
            or Path(sample_metadata.get("output", "")).resolve() != REGISTERED_UNIFORM_SAMPLE
            or sample_metadata.get("sha256") != golden_hash):
        raise RuntimeError("Registered uniform01_1m sample provenance/hash does not match its metadata")
    evidence = {"sample_metadata_sha256": sha(sample_metadata_path), "golden_sha256": golden_hash}
    if path == REGISTERED_UNIFORM_REQUEST:
        request_metadata_path = path.with_suffix(path.suffix + ".json")
        request_metadata = json.loads(request_metadata_path.read_text())
        if (Path(request_metadata.get("golden", "")).resolve() != REGISTERED_UNIFORM_SAMPLE
                or Path(request_metadata.get("request", "")).resolve() != path
                or request_metadata.get("golden_sha256") != sample_metadata.get("sha256")
                or request_metadata.get("request_sha256") != input_sha256
                or request_metadata.get("rows") != sample_metadata.get("rows")
                or request_metadata.get("request_bytes") != path.stat().st_size):
            raise RuntimeError("Registered two-column request does not match its development golden/provenance/hash")
        evidence["request_metadata_sha256"] = sha(request_metadata_path)
    return evidence


def compiler_identity(compiler):
    found = shutil.which(compiler)
    if not found:
        raise ValueError(f"Compiler not found: {compiler}")
    executable = Path(found).resolve()
    identity = {
        "executable": str(executable),
        "sha256": sha(executable),
        "version": subprocess.check_output([str(executable), "--version"], text=True).strip(),
        "target": subprocess.check_output([str(executable), "-dumpmachine"], text=True).strip(),
    }
    for tool in ("cc1plus", "liblzma.a"):
        option = "-print-prog-name=" if tool == "cc1plus" else "-print-file-name="
        name = subprocess.check_output([str(executable), option + tool], text=True).strip()
        path = Path(name)
        if not path.is_absolute():
            path = Path(shutil.which(name) or name)
        if path.is_file():
            identity[tool] = {"path": str(path.resolve()), "sha256": sha(path)}
    return str(executable), identity


def source_snapshot(compiler, flags):
    command = [compiler, *flags, "-MM", "-MT", "dependencies", str(SOURCE)]
    dependency_text = subprocess.check_output(command, cwd=ROOT, text=True)
    dependencies = shlex.split(dependency_text.replace("\\\n", " ").split(":", 1)[1])
    result = {}
    for name in dependencies:
        path = inside(Path(name) if Path(name).is_absolute() else ROOT / name)
        result[path.relative_to(ROOT).as_posix()] = sha(path)
    return dict(sorted(result.items()))


def require_same_sources(compiler, flags, expected):
    current = source_snapshot(compiler, flags)
    if current != expected:
        changed = sorted(name for name in current.keys() | expected.keys()
                         if current.get(name) != expected.get(name))
        raise RuntimeError("Sources changed during PGO; start a new run: " + ", ".join(changed))


def compile_stage(command, logfile):
    print("Compiling: " + shlex.join(command), flush=True)
    started = time.monotonic()
    with logfile.open("xb") as output:
        result = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(f"Compiler exit {result.returncode}; see {logfile}")
    return {"command": command, "log": str(logfile), "wall_s": time.monotonic() - started}


def train(command, logfile, timeout, cpu):
    """Monitor the instrumented process; never treat /dev/null as a speed result."""
    import resource

    env = os.environ.copy()
    for key in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS"):
        env[key] = "1"
    for key in ("GCOV_PREFIX", "GCOV_PREFIX_STRIP", "GCOV_ERROR_FILE"):
        env.pop(key, None)

    def child_limits():
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        seconds = max(1, math.ceil(timeout))
        resource.setrlimit(resource.RLIMIT_CPU, (seconds, seconds + 1))
        if cpu is not None:
            os.sched_setaffinity(0, {cpu})

    print("PGO development input: " + command[command.index("-in") + 1], flush=True)
    started = time.monotonic()
    peak = threads = 0
    failure = None
    usage = None
    status = None
    with logfile.open("xb") as output:
        process = subprocess.Popen(command, cwd=ROOT, env=env, stdout=output, stderr=output,
                                   start_new_session=True, preexec_fn=child_limits)
        try:
            while True:
                pid, child_status, child_usage = os.wait4(process.pid, os.WNOHANG)
                if pid:
                    status, usage = child_status, child_usage
                    break
                try:
                    state = dict(line.split(":", 1) for line in
                                 Path(f"/proc/{process.pid}/status").read_text().splitlines()
                                 if ":" in line)
                    peak = max(peak, int(state.get("VmHWM", "0").split()[0]) * 1024)
                    threads = max(threads, int(state.get("Threads", "0")))
                except (FileNotFoundError, ProcessLookupError):
                    pass
                if peak > RSS_LIMIT:
                    failure = "RSS exceeds 2,000,000,000 bytes"
                elif threads > 1:
                    failure = "Training process has more than one thread"
                elif time.monotonic() - started > timeout:
                    failure = "Training wall timeout"
                if failure:
                    os.killpg(process.pid, signal.SIGKILL)
                    _, status, usage = os.wait4(process.pid, 0)
                    break
                time.sleep(0.02)
        finally:
            if status is None:
                try:
                    os.killpg(process.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                _, status, usage = os.wait4(process.pid, 0)
            process.returncode = os.waitstatus_to_exitcode(status)

    peak = max(peak, usage.ru_maxrss * 1024)
    if peak > RSS_LIMIT and failure is None:
        failure = "Final ru_maxrss exceeds 2,000,000,000 bytes"
    if process.returncode and failure is None:
        failure = f"Training exit {process.returncode}"
    return {
        "command": command, "log": str(logfile), "returncode": process.returncode,
        "failure": failure, "cpu_s": usage.ru_utime + usage.ru_stime,
        "wall_s": time.monotonic() - started, "peak_rss_bytes": peak,
        "sampled_threads": threads, "cpu_affinity": cpu,
        "fields": {key: float(value) for key, value in re.findall(
            r"(\w+)=([0-9.eE+-]+)", logfile.read_text())},
        "scope": "Development-only PGO training with /dev/null output; not a benchmark or accuracy check",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--run-dir", type=Path, required=True,
                        help="New directory under build/; existing directories are rejected")
    parser.add_argument("--train-input", type=Path, action="append", required=True,
                        help="Development CSV; repeat for multiple shards, never use acceptance/holdout data")
    parser.add_argument("--data-role", choices=["development"], required=True,
                        help="Explicit declaration that every input is development data, not a held-out test")
    parser.add_argument("--compiler", default="g++")
    parser.add_argument("--extra-flag", action="append", default=[],
                        help="Additional flag for both builds, e.g. --extra-flag=-flto")
    parser.add_argument("--cpu", type=int, help="Optional allowed logical CPU for each single-thread training run")
    parser.add_argument("--timeout", type=float, default=180,
                        help="Per-input wall/CPU limit in seconds; default 180")
    parser.add_argument("--plan", action="store_true", help="Validate and print the build plan without writing or training")
    args = parser.parse_args()
    if sys.platform != "linux":
        parser.error("PGO estimator builds require Linux/WSL")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--timeout must be finite and positive")
    if args.cpu is not None and args.cpu not in os.sched_getaffinity(0):
        parser.error("--cpu is not in this process's allowed CPU set")
    if any("profile" in flag or flag in ("-o", "-c", "-E", "-S") for flag in args.extra_flag):
        parser.error("--extra-flag cannot override profile or compiler output stages")

    run_dir = inside(args.run_dir, ROOT / "build")
    if run_dir.exists():
        parser.error(f"Refusing to reuse existing PGO directory: {run_dir}")
    inputs = []
    for supplied in args.train_input:
        path = inside(supplied)
        if not path.is_file():
            parser.error(f"Missing development input: {path}")
        if path.is_relative_to(ROOT / "data/uniform_1b") and path not in REGISTERED_UNIFORM_DEVELOPMENT:
            parser.error("Only preregistered uniform data_01..05 may train PGO; data_06 onward is excluded")
        if (path.is_relative_to(ROOT / "build/samples") and "uniform" in path.name.lower()
                and path not in (REGISTERED_UNIFORM_SAMPLE, REGISTERED_UNIFORM_REQUEST)):
            parser.error("Only preregistered uniform01_1m.csv and uniform01_1m.request.csv may train PGO from uniform samples")
        if path in inputs:
            parser.error(f"Duplicate training input: {path}")
        inputs.append(path)

    compiler, identity = compiler_identity(args.compiler)
    flags = BASE_FLAGS + args.extra_flag
    sources = source_snapshot(compiler, flags)
    binary = run_dir / "bin/estimate"
    profile_dir = run_dir / "profile"
    common = [compiler, *flags, str(SOURCE), "-o", str(binary), "-llzma"]
    generate = [*common, f"-fprofile-generate={profile_dir}"]
    use = [*common, f"-fprofile-use={profile_dir}", "-Werror=missing-profile", "-Werror=coverage-mismatch"]
    manifest = {
        "status": "planned", "scope": "Development-only PGO build; final binary requires independent correctness and performance checks",
        "root": str(ROOT), "run_dir": str(run_dir), "compiler": identity,
        "dependencies": sources, "data_role": args.data_role,
        "inputs": [{"path": str(path), "bytes": path.stat().st_size} for path in inputs],
        "uniform_split_policy": "docs/optimization-plan.md: data_01..05, uniform01_1m and its provenance-checked two-column request are development; data_06 onward and screening100M excluded",
        "split_policy_sha256": sha(ROOT / "docs/optimization-plan.md"),
        "rss_limit_bytes": RSS_LIMIT, "maximum_training_threads": 1,
        "timeout_per_input_s": args.timeout, "cpu_affinity": args.cpu,
        "generate_command": generate, "use_command": use,
        "profile_dir": str(profile_dir), "binary": str(binary), "training": [],
        "tool_sha256": sha(Path(__file__)),
    }
    if args.plan:
        print(json.dumps(manifest, ensure_ascii=False, indent=2))
        return 0

    run_dir.mkdir(parents=True, exist_ok=False)
    binary.parent.mkdir()
    profile_dir.mkdir()
    record = run_dir / "manifest.json"
    try:
        manifest["status"] = "hashing_inputs"
        save(record, manifest)
        for info, path in zip(manifest["inputs"], inputs):
            info["sha256"] = sha(path)
            info["mtime_ns"] = path.stat().st_mtime_ns
            info.update(registered_sample_provenance(path, info["sha256"]))
        manifest["asset_sha256"] = {path.name: sha(path) for path in sorted((ROOT / "runtime/assets").iterdir()) if path.is_file()}
        require_same_sources(compiler, flags, sources)
        manifest["status"] = "building_instrumented"
        save(record, manifest)
        manifest["generate_build"] = compile_stage(generate, run_dir / "generate-build.log")
        require_same_sources(compiler, flags, sources)
        manifest["instrumented_sha256"] = sha(binary)
        shutil.copyfile(binary, run_dir / "bin/estimate.instrumented")
        manifest["status"] = "training"
        save(record, manifest)
        for number, (path, info) in enumerate(zip(inputs, manifest["inputs"])):
            if path.stat().st_size != info["bytes"] or path.stat().st_mtime_ns != info["mtime_ns"]:
                raise RuntimeError(f"Development input changed before training: {path}")
            command = [str(binary), "--graph", str(ROOT / "runtime/assets"), "--model", str(ROOT / "runtime/assets"),
                       "-in", str(path), "-out", "/dev/null"]
            result = train(command, run_dir / f"training-{number:03d}.log", args.timeout, args.cpu)
            manifest["training"].append(result)
            save(record, manifest)
            if result["failure"]:
                raise RuntimeError(result["failure"])
            if path.stat().st_size != info["bytes"] or path.stat().st_mtime_ns != info["mtime_ns"]:
                raise RuntimeError(f"Development input changed during training: {path}")
        require_same_sources(compiler, flags, sources)
        profile_files = sorted(profile_dir.rglob("*.gcda"))
        if not profile_files:
            raise RuntimeError("Successful training produced no .gcda profile")
        manifest["profiles"] = {path.relative_to(profile_dir).as_posix(): {"bytes": path.stat().st_size, "sha256": sha(path)}
                                for path in profile_files}
        manifest["status"] = "building_optimized"
        save(record, manifest)
        manifest["use_build"] = compile_stage(use, run_dir / "use-build.log")
        require_same_sources(compiler, flags, sources)
        manifest["binary_sha256"] = sha(binary)
        manifest["binary_bytes"] = binary.stat().st_size
        manifest["pgo"] = True
        manifest["status"] = "complete"
        save(record, manifest)
        print(json.dumps({"binary": str(binary), "sha256": manifest["binary_sha256"],
                          "manifest": str(record), "validation": "PGO build only; not submission acceptance"}))
        return 0
    except BaseException as error:
        manifest["status"] = "failed"
        manifest["error"] = f"{type(error).__name__}: {error}"
        save(record, manifest)
        raise


if __name__ == "__main__":
    sys.exit(main())
