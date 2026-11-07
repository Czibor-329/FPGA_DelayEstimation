"""Prepare metadata-only candidate ZIP cleanup plan. Does not hash ZIPs or delete."""
import argparse
import datetime
import hashlib
import json
from pathlib import Path
import report_local_candidate as r


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--keep', required=True, help='Tentative/current winner under dist/candidates')
    ap.add_argument('--output', required=True)
    args = ap.parse_args()
    keep, output = r.local(args.keep), r.local(args.output)
    folder = r.ROOT/'dist/candidates'
    r.need(keep.parent == folder and keep.suffix == '.zip' and keep.is_file(), 'One existing candidate ZIP required')
    r.need(not output.exists() and output.is_relative_to(r.ROOT/'build/campaign'), 'Fresh campaign metadata required')
    observed = {}

    def read(p):
        r.need(p.suffix == '.json' and p.stat().st_size < 5_000_000, 'Small JSON only')
        before = r.snapshot(p)
        raw = p.read_bytes()
        r.need(before == r.snapshot(p), 'Metadata changed')
        observed[p] = before
        return json.loads(raw), dict(path=p.relative_to(r.ROOT).as_posix(), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())

    provenance = []
    for p in sorted((r.ROOT/'build/release-provenance').glob('*/provenance.json')):
        value, identity = read(p)
        provenance.append((value, identity))
    entries, snapshots = [], {}
    for path in sorted(folder.glob('*.zip')):
        before = r.snapshot(path)
        package, evidence = read(path.with_suffix('.json'))
        r.need(r.local(package['path']) == path and package['bytes'] == before['size'], 'Package metadata/path/size differs')
        r.content_id(package)
        r.need(package.get('zip_limit_pass') is True and package.get('all_payload_bytes_and_crc_verified') is True,
               'Closed package verification absent')
        lineage = []
        for value, identity in provenance:
            if (isinstance(value.get('package'), dict) and value['package'].get('sha256') == package['sha256']
                or value.get('binary', {}).get('sha256') == package.get('binary_sha256')):
                lineage.append(identity)
        entry = dict(identity={k: package[k] for k in ('path', 'bytes', 'sha256')},
                     current_stat=before, package_metadata=evidence, source_build_provenance=lineage,
                     binary_sha256=package.get('binary_sha256'),
                     action_after_final_decision='retain_current_winner' if path == keep else 'candidate_for_later_exact_single_file_removal',
                     exact_windows_path='D:\\project\\RD_EDA_minimal\\'+str(path.relative_to(r.ROOT)).replace('/', '\\'),
                     raw_zip_retained=True, fresh_zip_hash_computed=False)
        if not lineage:
            entry['lineage_note']='No direct provenance package/binary match in this small index; package metadata still retained, root must ensure source/profile evidence is indexed before final cleanup.'
        entries.append(entry);snapshots[path] = before
    state, state_id = read(r.ROOT/'build/campaign/state.json')
    original = r.local(state['protected_baseline_package'])
    r.need(original == r.ROOT/'dist/ring-corner12stream.zip', 'Initial baseline identity unexpectedly changed')
    original_stat = r.snapshot(original)
    for p, s in {**observed, **snapshots}.items():
        r.need(r.snapshot(p) == s, 'File stat changed during plan')
    total = sum(x['identity']['bytes'] for x in entries if r.local(x['identity']['path']) != keep)
    result = dict(schema='single-best-candidate-zip-retention-plan-v1',
                  status='prepared_only_wait_for_final_candidate_and_packager_dependencies',
                  recorded_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                  tentative_keep=str(keep.relative_to(r.ROOT)), final_winner_decision_complete=False,
                  candidate_zip_count=len(entries), candidate_removal_count=len(entries)-1,
                  logical_bytes_removable_after_final_decision=total, entries=entries,
                  initial_baseline_preserved=dict(path=str(original.relative_to(r.ROOT)),
                                                 historical_sha256=state['protected_baseline_sha256'],
                                                 current_stat=original_stat, source_state_identity=state_id,
                                                 fresh_zip_hash_computed=False),
                  never_in_scope=['dist/ring-corner12stream.zip', 'dist/generators', 'dist/baselines',
                                  'all original data, runtime/model assets, source/build/profile/log/score/provenance metadata',
                                  'external task files and protected canonical W CSV results'],
                  preconditions=['Finalize noinit candidate decision first; current W is tentative.',
                                 'Finish current package/release tools whose protected-old-ZIP lists still require these files.',
                                 'Refresh inventory if a new candidate ZIP appears or final winner changes.',
                                 'Root verifies exact paths/stat and, if scheduled, fresh ZIP SHA before literal single-file cleanup.',
                                 'Retain every identity/source/profile record and append completion receipt with zip_retained=false; never rewrite historical package verification as current retention.',
                                 'Future packaging tools must handle deliberately archived/deleted historical candidate payloads without pretending they remain present.'],
                  execution_authorized_now=False, deletion_executed=False, zip_payload_bytes_read=0,
                  tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                  helper_sha256=hashlib.sha256(Path(r.__file__).read_bytes()).hexdigest())
    with output.open('x') as stream:
        json.dump(result, stream, indent=2);stream.write('\n')
    print(json.dumps(dict(output=str(output), candidate_zips=len(entries), removals=len(entries)-1,
                         potential_bytes=total, deletion_executed=False)))


if __name__ == '__main__':
    main()
