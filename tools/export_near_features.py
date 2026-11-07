"""Build and verify a label-free C++ near-feature export inside this workspace."""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "tools/export_near_features.cpp"


def sha(path):
    with Path(path).open("rb") as stream:
        digest = hashlib.sha256()
        while block := stream.read(8 << 20):
            digest.update(block)
        return digest.hexdigest()


def inside(path):
    path = Path(path).resolve()
    if not path.is_relative_to(ROOT):
        raise ValueError("Path must remain in this workspace: " + str(path))
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--reference-csv", type=Path)
    args = parser.parse_args()
    if sys.platform != "linux":
        parser.error("Run in Linux/WSL")
    output = inside(args.out_dir)
    if output.exists():
        parser.error("Output directory must be new")
    reference = inside(args.reference_csv) if args.reference_csv else None
    if reference is not None and not reference.is_file():
        parser.error("Reference CSV does not exist")
    compiler = Path(shutil.which("g++") or "g++").resolve()
    flags = ["-O2", "-std=c++17", "-mavx2"]
    deps = subprocess.check_output([str(compiler), *flags, "-MM", "-MT", "deps", str(SOURCE)], cwd=ROOT, text=True)
    paths = [inside(name) for name in shlex.split(deps.replace("\\\n", " ").split(":", 1)[1])]
    hashes = {path.relative_to(ROOT).as_posix(): sha(path) for path in paths}
    output.mkdir(parents=True, exist_ok=False)
    binary, csv, header = output / "export-near-features", output / "profiles.csv", output / "profile_map.hpp"
    command = [str(compiler), *flags, str(SOURCE), "-o", str(binary)]
    manifest = dict(status="building", command=command, source_dependencies=hashes,
                    compiler=str(compiler), compiler_sha256=sha(compiler),
                    compiler_version=subprocess.check_output([str(compiler), "--version"], text=True).splitlines()[0],
                    wrapper_sha256=sha(Path(__file__)), labels_used=False, path_search=False,
                    scope="Offline feature contract export; not a fitted correction or performance benchmark")
    record = output / "manifest.json"
    def save():
        record.write_text(json.dumps(manifest, indent=2) + "\n")
    save()
    try:
        with (output / "build.log").open("x") as log:
            subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, check=True)
        manifest["selftest"] = json.loads(subprocess.check_output([str(binary), "--selftest"], text=True))
        manifest["export"] = json.loads(subprocess.check_output([str(binary), str(csv), str(header)], text=True))
        if any(sha(path) != hashes[path.relative_to(ROOT).as_posix()] for path in paths):
            raise RuntimeError("Source dependency changed during export")
        manifest.update(binary_sha256=sha(binary), csv_sha256=sha(csv), header_sha256=sha(header))
        if reference is not None:
            manifest["reference_csv"] = str(reference)
            manifest["reference_sha256"] = sha(reference)
            manifest["reference_byte_equal"] = csv.read_bytes() == reference.read_bytes()
            if not manifest["reference_byte_equal"]:
                raise RuntimeError("C++ feature export differs from existing training CSV")
        manifest["status"] = "passed"
        save()
        print(json.dumps(manifest, indent=2))
    except BaseException as error:
        manifest.update(status="failed", error=f"{type(error).__name__}: {error}")
        save()
        raise


if __name__ == "__main__":
    main()
