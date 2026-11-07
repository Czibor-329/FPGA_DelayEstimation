"""Small deterministic parser regression; no model assets, labels or benchmark."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--cpu", type=int, default=6)
    args = parser.parse_args()
    if sys.platform != "linux":
        parser.error("Use Linux/WSL")
    out = args.out_dir.resolve()
    if not out.is_relative_to(ROOT / "build") or out.exists():
        parser.error("Output must be a new directory under build/")
    out.mkdir(parents=True)
    sources = [ROOT / p for p in ["tests/csv_tail_equivalence.cpp", "src/runtime/csv_io_packed_query.hpp",
                                 "src/architecture/arch_data.hpp", "tools/test_csv_tail.py"]]
    hashes = {str(p.relative_to(ROOT)): sha(p) for p in sources}
    manifest = dict(status="running", source_sha256=hashes, cpu=args.cpu, variants=[],
                    compiler=subprocess.check_output(["g++", "--version"], text=True).splitlines()[0])
    record = out / "manifest.json"

    def save():
        record.write_text(json.dumps(manifest, indent=2) + "\n")

    save()
    try:
        for name, flags in [("original", ["-O2"]),
                            ("fast", ["-O2", "-DCSV_IO_TWO_COLUMN_FAST"]),
                            ("fast-sanitized", ["-O1", "-g", "-DCSV_IO_TWO_COLUMN_FAST",
                                                "-fsanitize=address,undefined", "-fno-omit-frame-pointer"])]:
            binary = out / name
            command = ["g++", "-std=c++17", "-mavx2", *flags, str(sources[0]), "-o", str(binary)]
            with (out / (name + ".build.log")).open("x") as log:
                subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, check=True)
            env = os.environ.copy()
            env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1"
            env["UBSAN_OPTIONS"] = "halt_on_error=1:print_stacktrace=1"
            run = ["taskset", "-c", str(args.cpu), str(binary), str(out / (name + "-cases"))]
            result = subprocess.run(run, cwd=ROOT, env=env, capture_output=True, text=True, timeout=60)
            (out / (name + ".run.log")).write_text(result.stdout + result.stderr)
            result.check_returncode()
            manifest["variants"].append(dict(name=name, command=command, run=run,
                                             binary_sha256=sha(binary), result=json.loads(result.stdout)))
            save()
        if {str(p.relative_to(ROOT)): sha(p) for p in sources} != hashes:
            raise RuntimeError("Source changed during regression")
        manifest["status"] = "passed"
        save()
        print(json.dumps(manifest, indent=2))
    except BaseException as error:
        manifest.update(status="failed", error=f"{type(error).__name__}: {error}")
        save()
        raise


if __name__ == "__main__":
    main()
