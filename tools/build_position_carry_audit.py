"""Build/run isolated position-carry correctness fixtures, never a benchmark."""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
PREPARED = ROOT / 'build/experiments/direct-position-v1'


def identity(path):
    path = path.resolve()
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    return dict(path=str(path), bytes=path.stat().st_size, sha256=digest)


def main(args):
    out = args.out_dir.resolve()
    assert out.is_relative_to(ROOT) and not out.exists()
    preparation = json.loads((PREPARED / 'manifest.json').read_text())
    for file in preparation['files']:
        actual = identity(PREPARED / file['path'])
        assert all(actual[k] == file[k] for k in ('bytes', 'sha256'))
    for file in preparation['shared_headers_after_prepare']:
        assert identity(ROOT / file['path'])['sha256'] == file['sha256']
    out.mkdir(parents=True)
    evidence = dict(status='running', purpose='Correctness fixtures only; no timing or platform-score claim',
        tool=identity(Path(__file__)), preparation=identity(PREPARED / 'manifest.json'), steps=[])
    def save():
        (out / 'manifest.json').write_text(json.dumps(evidence, indent=2) + '\n')
    def run(name, command, expected_exit=0):
        started = time.time()
        done = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / (name + '.log')).write_bytes(done.stdout)
        step = dict(name=name, command=command, returncode=done.returncode, wall_s=time.time()-started,
                    log=identity(out / (name + '.log')))
        evidence['steps'].append(step); save()
        if expected_exit == 'nonzero':
            assert done.returncode != 0 and b'requires RING_FOREST_LUT_DIRECT' in done.stdout
        else:
            assert done.returncode == expected_exit, done.stdout.decode(errors='replace')
        return done.stdout
    source = str(PREPARED / 'tests/position_carry_equivalence.cpp')
    common = ['g++', '-std=c++17', '-mavx2', '-mtune=alderlake', '-I.',
              '-Isrc/components/endpoint', '-Isrc/ring/runtime']
    try:
        evidence['compiler'] = subprocess.check_output(['g++', '--version'], text=True).splitlines()[0]
        for name, flags in [('off', ['-O3', '-DRING_FOREST_LUT_DIRECT']),
                            ('on', ['-O3', '-DRING_FOREST_LUT_DIRECT', '-DRING_FOREST_LUT_POSITION_CARRY']),
                            ('sanitize', ['-O1', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                                          '-DRING_FOREST_LUT_DIRECT', '-DRING_FOREST_LUT_POSITION_CARRY'])]:
            binary = out / ('position-' + name)
            dep_text = run(name + '-dependencies', [*common, *flags, '-MM', '-MT', 'dependencies', source]).decode()
            dependencies = shlex.split(dep_text.replace('\\\n', ' ').split(':', 1)[1])
            paths = [(Path(p) if Path(p).is_absolute() else ROOT / p).resolve() for p in dependencies]
            assert all(p.is_relative_to(ROOT) for p in paths)
            before = {str(p): identity(p) for p in paths}
            run(name + '-compile', ['taskset', '-c', str(args.cpu), *common, *flags, source, '-o', str(binary)])
            result = json.loads(run(name + '-run', ['taskset', '-c', str(args.cpu), str(binary)]))
            assert result['status'] == 'passed' and result['forest_states'] == 72576
            assert all(identity(Path(p)) == v for p, v in before.items())
            evidence[name] = dict(binary=identity(binary), dependencies=before, result=result)
            save()
        run('macro-without-direct-rejected', ['taskset', '-c', str(args.cpu), *common, '-O0',
            '-DRING_FOREST_LUT_POSITION_CARRY', '-fsyntax-only', source], expected_exit='nonzero')
        evidence['status'] = 'passed'
    except BaseException as error:
        evidence.update(status='failed', error=f'{type(error).__name__}: {error}')
        raise
    finally:
        save()
    print(json.dumps(dict(status=evidence['status'], out_dir=str(out))))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out-dir', type=Path, required=True)
    parser.add_argument('--cpu', type=int, default=8)
    main(parser.parse_args())
