"""Create a two-column request using a bounded-memory C++ stream transformer.

The output preserves every query, including duplicates and ordering. Removing
golden labels does not create a new or independent dataset.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def inside(path):
    path = Path(path).resolve()
    if not path.is_relative_to(ROOT):
        raise ValueError('Path must stay inside this workspace: ' + str(path))
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--golden', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--rows', type=int, help='Expected row count')
    parser.add_argument('--sha256', help='Expected golden SHA256')
    args = parser.parse_args()
    if sys.platform != 'linux':
        parser.error('Run inside Linux/WSL')
    golden, output = inside(args.golden), inside(args.output)
    partial = output.with_suffix(output.suffix + '.partial')
    metadata = output.with_suffix(output.suffix + '.json')
    if not golden.is_file() or any(path.exists() for path in (output, partial, metadata)):
        parser.error('Golden must exist; request, partial, and metadata must all be new')
    if args.rows is not None and args.rows <= 0:
        parser.error('Expected rows must be positive')
    output.parent.mkdir(parents=True, exist_ok=True)
    source = ROOT / 'tools/strip_labels.cpp'
    source_hash = sha(source)
    binary = ROOT / 'build/bin' / ('strip-labels-' + source_hash[:16])
    build_manifest = binary.with_suffix('.build.json')
    if not binary.exists():
        binary.parent.mkdir(parents=True, exist_ok=True)
        command = ['g++', '-O3', '-std=c++17', str(source), '-o', str(binary)]
        subprocess.run(command, cwd=ROOT, check=True)
        build_manifest.write_text(json.dumps(dict(command=command, source_sha256=source_hash,
            binary_sha256=sha(binary), compiler=subprocess.check_output(['g++', '--version'], text=True).splitlines()[0]), indent=2) + '\n')
    build = json.loads(build_manifest.read_text())
    if build['source_sha256'] != source_hash or build['binary_sha256'] != sha(binary):
        raise ValueError('Transformer build identity mismatch')
    golden_hash = sha(golden)
    if args.sha256 and golden_hash != args.sha256.lower():
        raise ValueError('Golden SHA256 differs from expected value')
    started = time.monotonic()
    command = [str(binary), str(golden), str(partial)]
    report = json.loads(subprocess.check_output(command, cwd=ROOT, text=True))
    elapsed = time.monotonic() - started
    if args.rows is not None and report['rows'] != args.rows:
        raise ValueError('Golden row count differs from expected value; partial output retained')
    if golden_hash != sha(golden):
        raise ValueError('Golden changed during transformation; partial output retained')
    if partial.stat().st_size != report['request_bytes']:
        raise ValueError('Request file length mismatch; partial output retained')
    request_hash = sha(partial)
    if output.exists():
        raise ValueError('Output appeared during transformation; partial output retained')
    # Same-directory rename publishes only the completed, verified file.
    partial.rename(output)
    report.update(schema=1, golden=str(golden), golden_sha256=golden_hash,
                  golden_bytes=golden.stat().st_size, request=str(output), request_sha256=request_hash,
                  command=command, transform_wall_s=elapsed, transformer_build=build,
                  wrapper_sha256=sha(Path(__file__).resolve()),
                  transformation='Remove the final integer delay field; preserve all query bytes and row order; normalize CRLF to LF.',
                  independent_new_dataset=False, query_uniqueness_verified=False)
    with metadata.open('x', encoding='utf-8') as stream:
        json.dump(report, stream, ensure_ascii=False, indent=2)
        stream.write('\n')
    print(json.dumps(report), flush=True)


if __name__ == '__main__':
    main()
