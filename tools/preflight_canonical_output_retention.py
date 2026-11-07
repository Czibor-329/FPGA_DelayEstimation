"""Prepare exact duplicate-prediction cleanup evidence; never delete anything."""
import argparse
import datetime
import hashlib
import json
from pathlib import Path
import report_local_candidate as r


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--candidate-summary', required=True)
    p.add_argument('--baseline-summary', required=True)
    p.add_argument('--output', required=True)
    p.add_argument('--comparison-basis', choices=['scorer_reference', 'full_output_sha256_identity'], default='scorer_reference')
    a = p.parse_args()
    meta = r.Metadata()

    def read(name):
        path = r.local(name)
        r.need(path.suffix == '.json' and path.stat().st_size <= 64_000_000, 'Bounded JSON only')
        raw = path.read_bytes()
        identity = dict(path=path.relative_to(r.ROOT).as_posix(), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
        return meta.read(identity), identity

    candidate, cid = read(a.candidate_summary)
    baseline, bid = read(a.baseline_summary)
    r.need(baseline['package']['sha256'] == r.W_PACKAGE and baseline['binary']['sha256'] == r.W_BINARY,
           'Canonical baseline must be protected W')
    rows = baseline['runs'][0]['score']['rows']
    cr, br = r.single_run(candidate, rows), r.single_run(baseline, rows)
    if a.comparison_basis == 'scorer_reference':
        comparison = r.exact_comparison(cr, br, rows)
        r.equal_id(candidate['reference_output'], br['output_identity'], 'Reference not W')
    else:
        comparison = r.derived_equal_comparison(candidate, baseline, rows)
    target, keep = cr['output_identity'], br['output_identity']
    tp, kp = r.local(target['path']), r.local(keep['path'])
    r.need(tp != kp and tp.parent == r.local(a.candidate_summary).parent and tp.is_relative_to(r.ROOT/'build/eval'),
           'Target is not a fresh candidate evaluation output')
    r.need('l120-fit-winner-' in str(kp) and 'l120-fit-winner-' not in str(tp), 'Protected W path collision')
    ts = meta.check_stat(target, cr['output_stat_after_scoring'])
    ks = meta.check_stat(keep, br['output_stat_after_scoring'])
    r.need(ts['nlink'] == ks['nlink'] == 1 and (ts['dev'], ts['ino']) != (ks['dev'], ks['ino']),
           'Require distinct, singly linked files')
    forbidden = [candidate['binary']['path'], candidate['package']['path'], baseline['binary']['path'], baseline['package']['path']]
    for summary in (candidate, baseline):
        for item in summary['inputs']:
            forbidden += [item['path'], item.get('golden', item)['path']]
        forbidden += [x['path'] for x in summary['assets']['files'].values()]
    r.need(all(tp != r.local(x) for x in forbidden), 'Target is an input, asset, binary, or package')
    for key in ('input', 'golden') + (('reference_output',) if a.comparison_basis == 'scorer_reference' else ()):
        i = cr['scoring_identity'][key]
        meta.check_stat(i, i['stat'])
    meta.close()
    out = r.local(a.output)
    r.need(not out.exists() and out.is_relative_to(r.ROOT/'build/campaign'), 'New campaign receipt required')
    record = dict(schema='canonical-output-retention-v1', status='preflight_passed_pending_root_execution',
                  checked_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                  candidate_summary=cid, baseline_summary=bid,
                  removed_output={**target, 'stat_before': ts}, canonical_output={**keep, 'stat': ks},
                  exact_windows_target='D:\\project\\RD_EDA_minimal\\'+str(tp.relative_to(r.ROOT)).replace('/', '\\'),
                  expected_windows_last_write_utc_ticks=ts['mtime_ns']//100+621355968000000000,
                  complete_scoring_succeeded=True, full_sha_equal=True,
                  comparison_basis=a.comparison_basis,
                  scorer_reference_comparison_executed=a.comparison_basis == 'scorer_reference',
                  strict_comparison=comparison if a.comparison_basis == 'scorer_reference' else None,
                  derived_comparison=comparison if a.comparison_basis == 'full_output_sha256_identity' else None,
                  new_output_retained=True, canonical_raw_retained=True, deletion_executed=False,
                  full_payload_rehashed=False, payload_reads=0,
                  authorization='User requested retaining fewer historical CSV results; root owns the exact single-file execution.',
                  execution_boundary='Root rechecks exact LiteralPath, regular/non-reparse attributes, length/mtime and both closed stats immediately. Delete only this new candidate CSV after estimator/scorer exit. Stop on approval rejection.',
                  completion_contract='Write a new receipt with status=completed, new_output_retained=false, canonical_raw_retained=true and preserved summary/output identities. Original summary and this preflight stay immutable.',
                  tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                  reporter_sha256=hashlib.sha256(Path(r.__file__).read_bytes()).hexdigest())
    with out.open('x', encoding='utf-8') as stream:
        json.dump(record, stream, indent=2)
        stream.write('\n')
    print(json.dumps(dict(path=str(out), bytes=target['bytes'], target=record['exact_windows_target'],
                         expected_windows_last_write_utc_ticks=record['expected_windows_last_write_utc_ticks'])))


if __name__ == '__main__':
    main()
