"""Audit fitted LUT values/key mapping and emitted table storage, not speed."""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def identity(path):
    data = path.read_bytes()
    return dict(path=str(path), bytes=len(data), sha256=hashlib.sha256(data).hexdigest())


def main(args):
    out = args.out_dir.resolve()
    assert out.is_relative_to(ROOT) and not out.exists()
    out.mkdir(parents=True)
    source = ROOT / 'tests/forest_lut_support_equivalence.cpp'
    new = ROOT / 'build/experiments/lut-support-U50M-v1/fitted_lut.i8'
    old = ROOT / 'build/experiments/lut-support-U50M-v1/old_lut.i8'
    assert identity(new)['sha256'] == '958eeeeeb63b6098c03974a8d92ce904cdcc169ce69b609bf3de54f34b8b6df5'
    report = dict(status='running', tool=identity(Path(__file__).resolve()),
        new_table=identity(new), old_table=identity(old), steps=[], configurations={})
    def save(): (out / 'manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    def run(name, argv):
        result = subprocess.run(argv, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = out / (name + '.log'); log.write_bytes(result.stdout)
        report['steps'].append(dict(name=name, command=argv, returncode=result.returncode, log=identity(log)))
        save()
        assert result.returncode == 0, result.stdout.decode(errors='replace')
        return result.stdout
    common = ['g++', '-std=c++17', '-mavx2', '-mtune=alderlake', '-I.']
    try:
        for name, flags in [('optimized', ['-O3']),
                            ('sanitized', ['-O1', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer'])]:
            deps = run(name + '-dependencies', [*common, *flags, '-MM', '-MT', 'dependencies', str(source)])
            names = shlex.split(deps.decode().replace('\\\n', ' ').split(':', 1)[1])
            paths = [(Path(p) if Path(p).is_absolute() else ROOT / p).resolve() for p in names]
            assert all(p.is_relative_to(ROOT) for p in paths)
            before = {str(p): identity(p) for p in paths}
            binary = out / name
            run(name + '-compile', ['taskset', '-c', str(args.cpu), *common, *flags, str(source), '-o', str(binary)])
            result = json.loads(run(name + '-run', ['taskset', '-c', str(args.cpu), str(binary), str(new), str(old)]))
            assert result['status'] == 'passed' and result['keys'] == 72576 and result['changed_keys'] == 1895
            assert all(identity(Path(p)) == v for p, v in before.items())
            report['configurations'][name] = dict(result=result, dependencies=before, binary=identity(binary))
        symbols = run('optimized-symbols', ['nm', '-S', '--size-sort', '-C', str(out / 'optimized')]).decode()
        fitted = [line for line in symbols.splitlines() if line.endswith('fitted_lut_support::TABLE')]
        assert len(fitted) == 1 and int(fitted[0].split()[1], 16) == 72579
        assert 'compact_forest4_lut_base_identity::TABLE' not in symbols
        report.update(status='passed', fitted_table_symbols=1, fitted_table_emitted_bytes=72579,
                      original_table_symbol_emitted=False, performance_claim=False)
        print(json.dumps(dict(status=report['status'], out_dir=str(out))))
    except BaseException as error:
        report.update(status='failed', error=f'{type(error).__name__}: {error}')
        raise
    finally:
        save()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out-dir', type=Path, required=True)
    parser.add_argument('--cpu', type=int, default=8)
    main(parser.parse_args())
