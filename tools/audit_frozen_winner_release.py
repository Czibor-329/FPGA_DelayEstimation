"""Bind a frozen L120 winner release using bounded metadata/source reads only.

No model assets, native binaries, submission ZIPs or prediction CSVs are read.
This validates an evidence chain, not fresh accuracy, RSS or platform scores.
"""
import argparse
import datetime
import hashlib
import io
import json
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LIMIT = 8 * 1024 * 1024
COUNT = 7188480
OLD_PROVENANCE_SHA = '316bc8a43cf9c1f386d0230ce7aa7a85933ed2a4373646275197ab64a61220ba'
OLD_EXTRACTION_SHA = 'eef4d0a70bb2b62e57e5ee084bd53e57f8c6fd24fb43702261f1163fadb55649'
RAW_SHA = 'd6b6da776ea8ee3f19f3e507df3a1af1ccc5fc4fbdc19fdb22cea9868e0647d6'
ENDPOINT = 'src/components/endpoint/endpoint_lazy120_runtime.hpp'
ESTIMATE = 'src/ring/estimate.cpp'
LOADER = 'src/components/endpoint/lazy120_frozen_winners.hpp'
DATA = 'src/components/endpoint/lazy120_frozen_winners_data.hpp'
MACRO = 'RING_ENDPOINT_LAZY120_FROZEN_WINNERS'


def need(ok, message):
    if not ok:
        raise ValueError(message)


def local(value):
    text = str(value).replace('\\', '/')
    for prefix in ('D:/project/RD_EDA_minimal/', '/mnt/d/project/RD_EDA_minimal/'):
        if text.startswith(prefix):
            text = text[len(prefix):]
    path = (ROOT / text).resolve()
    need(path.is_relative_to(ROOT), 'Evidence outside minimal workspace')
    return path


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def same(a, b):
    return a['sha256'] == b['sha256'] and a['bytes'] == b['bytes']


class Evidence:
    def __init__(self):
        self.files = {}

    def read(self, path, expected=None):
        path = local(path)
        if path not in self.files:
            before = path.stat()
            need(path.is_file() and before.st_size <= LIMIT, 'Not a bounded evidence file: ' + str(path))
            raw = path.read_bytes()
            after = path.stat()
            need(self.stat(before) == self.stat(after), 'Evidence changed during read')
            info = dict(path=path.relative_to(ROOT).as_posix(), bytes=len(raw), sha256=digest(raw))
            self.files[path] = (raw, info, self.stat(after))
        raw, info, _ = self.files[path]
        if expected is not None:
            need(same(info, expected), 'Evidence identity mismatch: ' + str(path))
        return raw

    @staticmethod
    def stat(value):
        return (value.st_dev, value.st_ino, value.st_size, value.st_mtime_ns, value.st_ctime_ns)

    def doc(self, value):
        return json.loads(self.read(value['path'], value) if isinstance(value, dict) else self.read(value))

    def info(self, path):
        self.read(path)
        return self.files[local(path)][1]

    def close(self):
        for path, (raw, info, saved) in self.files.items():
            need(self.stat(path.stat()) == saved and digest(path.read_bytes()) == info['sha256'],
                 'Evidence changed before closure: ' + str(path))


def source_map(evidence, provenance, pgo):
    rows = provenance['dependencies']
    mapping = {r['path']: r['manifest_sha256'] for r in rows}
    need(len(mapping) == len(rows) == provenance['dependencies_count'], 'Duplicate/missing compiled dependency')
    need(provenance['all_manifest_compiled_dependencies_exactly_match_commit'] is True,
         'Compiled source provenance incomplete')
    need(all(r['exact'] is True and r['commit_sha256'] == r['manifest_sha256'] for r in rows),
         'Compiled source differs from commit')
    need(mapping == pgo['dependencies'], 'Provenance/PGO dependency mismatch')
    archive = provenance['matched_source']
    need(archive['all_entries_readback_verified'] is True, 'Source archive not verified')
    raw = evidence.read(archive['path'], archive)
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        names = z.namelist()
        need(len(names) == len(set(names)) and set(names) == set(archive['entries']), 'Archive member mismatch')
        need(sum(i.file_size for i in z.infolist()) <= 32 * 1024 * 1024, 'Source archive expansion limit')
        blobs = {}
        for name in names:
            need(z.getinfo(name).file_size <= LIMIT, 'Source member too large')
            blob = z.read(name)
            need(same(dict(bytes=len(blob), sha256=digest(blob)), archive['entries'][name]), 'Archived source identity mismatch')
            blobs[name] = blob
        need(all(name in blobs and digest(blobs[name]) == sha for name, sha in mapping.items()),
             'Compiled source missing from archive')
    return mapping, blobs


def strip_frozen_branch(text):
    """Recover the exact default source; reject nested/unregistered macros."""
    lines = text.splitlines(keepends=True)
    result, state, blocks = [], None, 0
    for line in lines:
        token = line.strip()
        if token == '#ifdef ' + MACRO:
            need(state is None, 'Nested frozen conditional')
            state = False
            blocks += 1
        elif state is not None and token == '#else':
            need(state is False, 'Repeated frozen else')
            state = True
        elif state is not None and token == '#endif':
            state = None
        elif state is not None:
            need(not token.startswith('#if'), 'Nested frozen conditional')
            if state:
                result.append(line)
        else:
            result.append(line)
    need(state is None and blocks == 3, 'Wrong number of frozen integration blocks')
    return ''.join(result)


def validate_source_delta(old, new):
    old_endpoint = old[ENDPOINT].decode()
    need(strip_frozen_branch(new[ENDPOINT].decode()) == old_endpoint,
         'Endpoint default/query/geometry changed beyond registered frozen branch')
    added = ('#if defined(RING_ENDPOINT_LAZY120_FROZEN_WINNERS) && !defined(RING_ENDPOINT_LAZY120)\n'
             '#error "Frozen winners require the registered L120 model"\n#endif\n')
    estimate = new[ESTIMATE].decode()
    need(estimate.count(added) == 1 and estimate.replace(added, '') == old[ESTIMATE].decode(),
         'Estimator changed beyond registered macro guard')


def payloads(extraction):
    need(extraction['status'] == 'passed', 'Extraction not passed')
    for flag in ('safe_paths_verified', 'symlinks_absent', 'crc_verified', 'zip_limit_pass',
                 'executable_permission_verified', 'selected_payloads_match_pgo_manifest', 'asset_compressed_records_preserved'):
        need(extraction[flag] is True, 'Extraction gate not passed: ' + flag)
    entries = extraction['files']
    mapping = {r['name']: dict(bytes=r['bytes'], sha256=r['sha256']) for r in entries}
    need(len(mapping) == len(entries) == 23 and 'bin/estimate' in mapping, 'Expected binary plus 22 assets')
    assets = {k[len('bin/assets/'):]: v for k, v in mapping.items() if k.startswith('bin/assets/')}
    need(len(assets) == 22, 'Wrong asset count')
    return assets, mapping['bin/estimate']


def native_link(ev, path, provenance, assets):
    manifest = ev.doc(path)
    summary_path = local(path).parent / 'runs/summary.json'
    summary = ev.doc(summary_path)
    need(manifest['status'] == 'passed' and summary['status'] == 'passed_local_checks' and manifest['native_invocation'] is True and
         summary['native_invocation'] is True and manifest['evaluations_per_input'] == 1, 'Native validation incomplete')
    need(manifest['summary_sha256'] == ev.info(summary_path)['sha256'], 'Native summary hash mismatch')
    need(manifest['evaluator_sha256'] == summary['evaluator']['sha256'], 'Native evaluator identity mismatch')
    need(same(manifest['package'], provenance['package']) and same(summary['package'], provenance['package']) and
         manifest['binary_sha256'] == summary['binary']['sha256'] == provenance['binary']['sha256'], 'Native package/binary mismatch')
    need({k: dict(bytes=v['bytes'], sha256=v['sha256']) for k, v in summary['assets']['files'].items()} == assets,
         'Native asset mismatch')
    need(summary['artifacts_unchanged'] is True and summary['inputs_and_goldens_unchanged'] is True and
         summary['package']['all_payload_hashes_match_selected_binary_and_assets'] is True, 'Native identity closure missing')
    expected = ev.doc(manifest['expected_manifest'])
    need(ev.info(manifest['expected_manifest'])['sha256'] == manifest['expected_manifest_sha256'] ==
         'e7f628efe43423f37b4ced27ecbab7466221758309b0ebbc610f473aa6853ca8', 'Wrong fixed LUT plus L120 expected')
    need(expected['status'] == 'passed', 'Expected proof not passed')
    wanted = {'mechanism-balanced1m': 1000000, 'coordinate-balanced1m': 1000000,
              'uniform01-1m': 1000000, 'family62-full200k': 200000}
    need(set(manifest['datasets']) == set(wanted) and len(summary['runs']) == 4, 'Wrong native dataset set')
    outputs = {}
    for run in summary['runs']:
        need(run['returncode'] == 0 and run['failure'] is None and run['repeat'] == 1 and run['native_invocation'] is True and
             run['score']['all_query_fields_match'] is True and run['peak_rss_bytes'] <= 2000000000 and
             run['sampled_max_threads'] <= 1, 'Native run failed resource/correctness contract')
        sha = run['output_identity']['sha256']
        need(sha not in outputs, 'Duplicate native output mapping')
        outputs[sha] = run
    for name, count in wanted.items():
        item = manifest['datasets'][name]
        need(item['all_bytes_equal_expected'] is True and item['rows'] == count and
             item['output_sha256'] in outputs and outputs[item['output_sha256']]['score']['rows'] == count, 'Native expected output mismatch')
        run = outputs[item['output_sha256']]
        need(same(run['output_identity'], expected['datasets'][name]['expected']) and
             same(run['input']['golden'], expected['datasets'][name]['golden']), 'Native expected/golden identity mismatch')
    return dict(manifest=ev.info(path), summary=ev.info(summary_path), rows=3200000, evaluations_per_input=1,
                datasets=manifest['datasets'], peak_rss_bytes=max(r['peak_rss_bytes'] for r in summary['runs']),
                sampled_max_threads=max(r['sampled_max_threads'] for r in summary['runs']),
                scope='Four exposed development inputs; F62 is part of M100M. Not full U500M/M100M/C1B acceptance.')


def audit(a):
    ev = Evidence()
    tool = ev.info(__file__)
    generation = ev.doc(a.generation)
    ev.read(generation['generator']['path'], generation['generator'])
    codec = ev.doc(a.codec)
    old = ev.doc(a.old_provenance)
    new = ev.doc(a.provenance)
    need(ev.info(a.old_provenance)['sha256'] == OLD_PROVENANCE_SHA, 'Unregistered old model provenance')
    need(generation['status'] == codec['status'] == 'passed', 'Generation/codec not passed')
    need(generation['raw']['bytes'] == COUNT and generation['raw']['sha256'] == RAW_SHA,
         'Unregistered winner bytes')
    need(generation['full_byte_roundtrip'] is True and generation['source_scan_tie_rule'] == 'strict <, first original Arc wins',
         'Missing full transpose/tie proof')
    need(codec['generation_sha256'] == ev.info(a.generation)['sha256'] and
         codec['raw_sha256'] == RAW_SHA and codec['encoded_sha256'] == generation['encoded']['sha256'], 'Codec identity mismatch')
    cr = codec['result']
    need(cr['status'] == 'passed' and cr['decoded_bytes_checked_per_path'] == COUNT and cr['valid_decode_paths'] == 2 and
         cr['negative_cases'] >= 23 and cr['negative_output_unchanged'] is True and
         codec['run']['returncode'] == 0 and codec['run']['failure'] is None, 'Codec proof incomplete')
    prototype = ev.doc(generation['prototype'])
    contract = ev.doc(generation['contract'])
    previous = ev.doc(generation['production_full_winner_audit'])
    need(previous['status'] == prototype['status'] == 'passed', 'Historical full audit failed')
    need(previous['reference_sha256'] == generation['prototype']['sha256'] and
         previous['reference_inputs']['contract.json'] == generation['contract']['sha256'] and
         previous['reference_inputs']['winner.u8'] == RAW_SHA, 'Historical reference identity mismatch')
    ar = previous['audit_result']
    need(ar['passed'] is True and ar['winner_bytes_compared'] == ar['minimum_checks'] == COUNT and
         ar['prototype_queries'] == 629544 and ar['synthetic_negative_branches'] >= 1,
         'Historical full winner/closure/query proof incomplete')
    need(previous['sources'] == generation['production_audit_source_dependencies'] and
         previous['binary_sha256'] == generation['production_audit_binary_sha256'] and
         previous['test_binary_sha256'] == generation['production_audit_test_binary_sha256'], 'Historical production identity mismatch')
    need(prototype['export']['closure_rows'] == COUNT and prototype['export']['certificate_false_positives'] == 0,
         'Prototype closure/certificate proof incomplete')
    old_pgo, new_pgo = ev.doc(old['manifest']), ev.doc(new['manifest'])
    old_ex, new_ex = ev.doc(old['extraction_evidence']), ev.doc(new['extraction_evidence'])
    need(old['extraction_evidence']['sha256'] == OLD_EXTRACTION_SHA, 'Unregistered old extraction')
    old_assets, old_binary = payloads(old_ex)
    new_assets, new_binary = payloads(new_ex)
    need(old_assets == new_assets, 'Released assets changed from old L120-FIT')
    assets_sha = {name: item['sha256'] for name, item in new_assets.items()}
    need(assets_sha == generation['required_assets_sha256'] == previous['assets'] == old_pgo['asset_sha256'] == new_pgo['asset_sha256'],
         'Frozen C proof does not match all 22 released assets')
    for p, m, x, binary in ((old, old_pgo, old_ex, old_binary), (new, new_pgo, new_ex, new_binary)):
        need(p['status'] == 'packaging_and_compiled_source_provenance_verified' and m['status'] == 'complete', 'Release/PGO not complete')
        need(p['plan_tools_manifest_and_binary_unchanged'] is True, 'Packaging identity closure missing')
        need(same(p['package'], x['zip']) and 0 < p['package']['bytes'] <= 104857600, 'ZIP identity/size mismatch')
        need(same(p['binary'], binary) and binary['sha256'] == m['binary_sha256'] == x['binary_sha256'] and binary['bytes'] == m['binary_bytes'], 'Binary lineage mismatch')
    old_deps, old_src = source_map(ev, old, old_pgo)
    new_deps, new_src = source_map(ev, new, new_pgo)
    need(new_pgo['compiler']['liblzma.a']['sha256'] == codec['compiler']['liblzma.a']['sha256'],
         'Release XZ library differs from codec audit')
    need(set(new_deps) == set(old_deps) | {LOADER, DATA}, 'Unexpected compiled dependency addition/removal')
    changes = {name for name in old_deps if old_deps[name] != new_deps[name]}
    need(changes == {ESTIMATE, ENDPOINT}, 'C/model dependencies changed outside reviewed integration: ' + str(sorted(changes)))
    validate_source_delta(old_src, new_src)
    need(new_deps[DATA] == generation['header']['sha256'] == codec['sources'][DATA] and
         new_deps[LOADER] == codec['sources'][LOADER], 'Release decoder/header differs from codec audit')
    need(all(new_deps[k] == v == codec['sources'][k] for k, v in generation['architecture_headers_sha256'].items()), 'Architecture fingerprint inputs differ')
    # All C readers/loaders and architecture must match the full historical audit.
    c_prefixes = ('src/architecture/', 'src/tables/', 'src/model/', 'src/components/corner-source/',
                  'src/components/source-derived/', 'src/components/integrated/')
    c_names = [k for k in previous['sources'] if k.startswith(c_prefixes) or
               (k.startswith('src/ring/') and k not in {ESTIMATE, 'src/ring/runtime/forest_lut_fast.hpp', 'src/ring/runtime/site-pipeline.hpp'})]
    need(all(new_deps.get(k) == previous['sources'][k] for k in c_names), 'Historical packed C reconstruction dependency changed')
    old_def = [x for x in old_pgo['use_command'] if x.startswith('-D')]
    new_def = [x for x in new_pgo['use_command'] if x.startswith('-D')]
    need(new_def == old_def + ['-D' + MACRO], 'Unregistered compile-time model/geometry selection')
    native = native_link(ev, a.native_manifest, new, new_assets) if a.native_manifest else None
    ev.close()
    return dict(schema='frozen-winner-release-chain-v1', status='passed_metadata_and_archived_source_chain',
        created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
        package=new['package'], binary=new['binary'], source_commit=new['source_commit'],
        tool=tool, generation=ev.info(a.generation), codec=ev.info(a.codec), provenance=ev.info(a.provenance),
        old_provenance=ev.info(a.old_provenance), assets=new_assets, unchanged_assets=22,
        unchanged_old_compiled_dependencies=len(old_deps)-2, inherited_c_dependencies=sorted(c_names),
        historical_full_winner_bytes=COUNT, historical_closure_rows=COUNT, codec_full_bytes_per_path=COUNT,
        new_runtime_full_closure_executed=False, source_delta='Only frozen include, shape assert, constructor branch and estimator macro guard; remaining old source bytes unchanged.',
        checks=dict(assets_inherited=True, archived_c_sources_inherited=True, archived_query_and_gate_unchanged=True,
                    header_and_loader_match_codec=True, release_package_binary_bound=True),
        evidence=[value[1] for value in ev.files.values()],
        read_scope='Only bounded metadata and source archives; no asset, binary, submission ZIP, raw winner or CSV was opened. Payload hashes are inherited from strict packaging and prior audit evidence.',
        native_validation=native,
        full_dataset_acceptance='Not provided by this evidence chain; requires same-package full U500M/M100M/C1B summaries.',
        platform_time_score=None, platform_composite_score=None)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--generation', default='build/experiments/lazy120-frozen-winners-v1/generation.json')
    p.add_argument('--codec', default='build/experiments/lazy120-frozen-codec-audit-v3/manifest.json')
    p.add_argument('--old-provenance', default='build/release-provenance/l120-fit-u50m/provenance.json')
    p.add_argument('--provenance', required=True)
    p.add_argument('--native-manifest', help='Optional completed four-case native validator manifest; never executes inference')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    output = local(a.output)
    need(not output.exists(), 'Refuse to replace existing evidence')
    result = audit(a)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open('x', encoding='utf-8') as f:
        json.dump(result, f, indent=2)
        f.write('\n')
    print(json.dumps(dict(status=result['status'], output=str(output), package=result['package'])))


if __name__ == '__main__':
    main()
