"""Materialize one immutable CSV invocation, preserving shard order and evidence."""
import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def inside(value):
    path = Path(value).resolve()
    if not path.is_relative_to(ROOT):
        raise ValueError(f'Outside this workspace: {path}')
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, action='append', required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--role', required=True)
    args = parser.parse_args()
    sources = [inside(p) for p in args.input]
    output = inside(args.output)
    manifest = output.with_suffix('.concat.json')
    if len(set(sources)) != len(sources) or output in sources:
        raise ValueError('Duplicate input or output aliases input')
    if output.exists() or manifest.exists():
        raise ValueError('Refusing to overwrite an existing artifact')
    output.parent.mkdir(parents=True, exist_ok=True)
    output_hash = hashlib.sha256()
    entries = []
    with output.open('xb') as dst:
        header = b'From,To,delay\n'
        dst.write(header)
        output_hash.update(header)
        for source in sources:
            digest = hashlib.sha256()
            count, size, last = 0, 0, None
            before = source.stat()
            with source.open('rb') as src:
                source_header = src.readline()
                if source_header.rstrip(b'\r\n') != b'From,To,delay':
                    raise ValueError(f'Unexpected input header: {source}')
                digest.update(source_header)
                size += len(source_header)
                while block := src.read(8 << 20):
                    dst.write(block)
                    output_hash.update(block)
                    digest.update(block)
                    count += block.count(b'\n')
                    size += len(block)
                    last = block[-1]
            if last != 10:
                raise ValueError(f'Empty input or missing final newline: {source}')
            after = source.stat()
            if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
                raise ValueError(f'Input changed while copying: {source}')
            entries.append(dict(path=str(source), bytes=size, rows=count, sha256=digest.hexdigest()))
            print(json.dumps(entries[-1]), flush=True)
    result = dict(path=str(output), bytes=output.stat().st_size,
                  rows=sum(e['rows'] for e in entries), sha256=output_hash.hexdigest(),
                  role=args.role, inputs=entries, order='listed input order; one header',
                  caveat='Concatenation neither creates independent samples nor establishes dataset generation identity')
    with manifest.open('x', encoding='utf-8') as stream:
        json.dump(result, stream, ensure_ascii=False, indent=2)
        stream.write('\n')
    print(json.dumps(result, ensure_ascii=False))


if __name__ == '__main__':
    main()
