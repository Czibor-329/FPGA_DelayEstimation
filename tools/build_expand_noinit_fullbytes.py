"""One actual noinit V/H expansion versus a streaming reference; no CSV inference."""
import argparse
import json
import sys
from pathlib import Path
import build_pgo as b
from build_envelope_runtime import dependencies


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out-dir', type=Path, required=True)
    p.add_argument('--small-proof', type=Path, default=Path('build/experiments/expand-noinit-audit-v1/manifest.json'))
    p.add_argument('--cpu', type=int, default=6)
    p.add_argument('--execute', action='store_true')
    a = p.parse_args()
    if sys.platform != 'linux':
        p.error('Linux/WSL only')
    out = b.inside(a.out_dir, b.ROOT / 'build')
    if out.exists():
        p.error('Fresh output directory required')
    source = b.ROOT / 'tests/expand_noinit_fullbytes.cpp'
    flags = b.BASE_FLAGS + ['-DRING_EXPAND_NOINIT']
    if not a.execute:
        print(json.dumps(dict(action='plan_only', source=str(source), flags=flags, cpu=a.cpu,
                              scope='One production V/H expansion; streaming old reference; no inference, no large output')))
        return
    compiler, identity = b.compiler_identity('g++')
    tool_paths = [Path(__file__).resolve(), b.ROOT / 'tools/build_pgo.py', b.ROOT / 'tools/build_envelope_runtime.py']
    tools = {str(path.relative_to(b.ROOT)): b.sha(path) for path in tool_paths}
    small_path = b.inside(a.small_proof, b.ROOT / 'build')
    small_sha = b.sha(small_path)
    small = json.loads(small_path.read_text())
    assert small['status'] == 'passed' and small['result']['status'] == 'passed'
    assert small['result']['poison_patterns'] == 2 and small['result']['coverage_cases'] == 10
    # Reuse the completed small proof only for the exact same source dependencies.
    for name, digest in small['sources'].items():
        assert b.sha(b.ROOT / name) == digest, name
    snapshots = dependencies(compiler, flags, source)
    registration = b.ROOT / 'build/experiments/lazy120-frozen-winners-v1/generation.json'
    registration_sha = b.sha(registration)
    required = json.loads(registration.read_text())['required_assets_sha256']
    asset_dir = b.ROOT / 'runtime/assets'
    assets = {path.name: b.sha(path) for path in sorted(asset_dir.iterdir()) if path.is_file()}
    assert assets == required and len(assets) == 22
    old_path = b.ROOT / 'build/experiments/terminal-pair-cse16-audit-v1/manifest.json'
    old_sha = b.sha(old_path)
    old = json.loads(old_path.read_text())
    assert old['status'] == 'passed' and old['assets'] == assets
    old_result = old['tests']['fulltiles']['result']
    out.mkdir(parents=True)
    record = dict(status='building', compiler=identity, flags=flags, cpu=a.cpu, sources=snapshots,
                  tools=tools, assets=assets, small_proof=dict(path=str(small_path.relative_to(b.ROOT)), sha256=small_sha),
                  frozen_assets_registration=dict(path=str(registration.relative_to(b.ROOT)), sha256=registration_sha),
                  historical_descriptor_crc=dict(path=str(old_path.relative_to(b.ROOT)), sha256=old_sha),
                  scope='Actual production noinit arrays versus every reference descriptor byte. One run; no estimator, no CSV, no performance ranking.')

    def save():
        b.save(out / 'manifest.json', record)

    save()
    try:
        binary = out / 'fullbytes'
        command = ['taskset', '-c', str(a.cpu), compiler, *flags, str(source), '-o', str(binary), '-llzma']
        record['compile'] = b.compile_stage(command, out / 'build.log')
        record['binary_sha256'] = b.sha(binary)
        save()
        record['run'] = b.train([str(binary), '-in', str(asset_dir)], out / 'run.log', 300, a.cpu)
        record['run']['scope'] = 'One full V/H byte correctness audit, not PGO training or performance ranking'
        save()
        if record['run']['failure']:
            raise RuntimeError(record['run']['failure'])
        result = json.loads((out / 'run.log').read_text().splitlines()[-1])
        record['result'] = result
        assert result['status'] == 'passed' and result['peak_rss_bytes'] <= 2_000_000_000
        for family, count in [('V', 799358976), ('H', 348641280)]:
            assert result[family]['descriptor_bytes'] == count
            assert result[family]['descriptor_crc64'] == old_result[family]['descriptor_crc64']
        assert dependencies(compiler, flags, source) == snapshots
        for name, digest in small['sources'].items():
            assert b.sha(b.ROOT / name) == digest, name
        assert b.sha(small_path) == small_sha and b.sha(registration) == registration_sha and b.sha(old_path) == old_sha
        assert {path.name: b.sha(path) for path in sorted(asset_dir.iterdir()) if path.is_file()} == assets
        assert b.sha(binary) == record['binary_sha256']
        for name, digest in tools.items():
            assert b.sha(b.ROOT / name) == digest, name
        record['status'] = 'passed'
        save()
        print(json.dumps(result))
    except BaseException as error:
        record.update(status='failed', error=str(error))
        save()
        raise


if __name__ == '__main__':
    main()
