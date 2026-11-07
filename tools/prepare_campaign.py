"""Create immutable diagnostic slices and preserve the untouched rebuild."""
import hashlib
import json
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    target = ROOT / 'build/baseline'
    target.mkdir(parents=True, exist_ok=True)
    for source, name in [(ROOT / 'build/bin/estimate', 'estimate-rebuilt'),
                         (ROOT / 'build/build.json', 'rebuild.json')]:
        dest = target / name
        if not dest.exists():
            shutil.copy2(source, dest)
    samples = ROOT / 'build/samples'
    samples.mkdir(parents=True, exist_ok=True)
    source = ROOT / 'data/uniform_1b/data_01.csv'
    dest = samples / 'uniform01_1m.csv'
    if not dest.exists():
        with source.open('rb') as inp, dest.open('xb') as out:
            out.write(next(inp))
            for i in range(1_000_000):
                line = inp.readline()
                if not line:
                    raise RuntimeError(f'Short input at {i}')
                out.write(line)
        manifest = dict(source=str(source), selection='first 1000000 rows after header',
                        rows=1_000_000, role='diagnostic only',
                        output=str(dest), bytes=dest.stat().st_size, sha256=sha(dest))
        dest.with_suffix('.json').write_text(json.dumps(manifest, indent=2)+'\n')
    print(json.dumps(dict(sample=str(dest), sha256=sha(dest),
                          baseline_sha256=sha(target / 'estimate-rebuilt'))))


if __name__ == '__main__':
    main()
