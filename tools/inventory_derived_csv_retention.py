"""Metadata-only inventory of build CSVs. Never opens a CSV or deletes a file."""
import argparse
import datetime
import hashlib
import json
import os
import shutil
import stat
import subprocess
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIMIT = 100_000_000
MAX_METADATA = 10_000_000


def need(ok, message):
    if not ok:
        raise ValueError(message)


def local(value):
    value = str(value).replace('\\', '/')
    for prefix in ('/mnt/d/project/RD_EDA_minimal/', 'D:/project/RD_EDA_minimal/'):
        if value.startswith(prefix):
            value = value[len(prefix):]
    path = ROOT / value
    need(path.resolve().is_relative_to(ROOT), 'Outside minimal workspace')
    return path


def snap(path):
    s = path.lstat()
    return dict(dev=s.st_dev, ino=s.st_ino, size=s.st_size,
                mtime_ns=s.st_mtime_ns, ctime_ns=s.st_ctime_ns, nlink=s.st_nlink)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--output', required=True)
    args = ap.parse_args()
    output = local(args.output)
    need(not output.exists() and output.is_relative_to(ROOT / 'build/campaign'), 'New campaign output required')
    cache = {}

    def read(path):
        path = local(path)
        if path in cache:
            return cache[path]
        need(path.suffix == '.json' and path.stat().st_size <= MAX_METADATA, 'Not small JSON metadata')
        before = snap(path)
        raw = path.read_bytes()
        need(snap(path) == before, 'Metadata changed while reading')
        identity = dict(path=path.relative_to(ROOT).as_posix(), bytes=len(raw),
                        sha256=hashlib.sha256(raw).hexdigest())
        cache[path] = (json.loads(raw), identity, before)
        return cache[path]

    old_plan, _, _ = read('build/campaign/asset-codec-storage-plan-20261105-v2.json')
    plan_by_path = {local(x['identity']['path']): x for x in old_plan['potential_derived_reclamation']}
    links, links_id, _ = read('build/space-maintenance/uniform100m-hardlinks-20261104/manifest.json')
    link_by_path = {local(x['after']['path']): x for x in links['files']}
    report, report_id, _ = read('build/release/l120-fit-winner-campaign-final-v1/report.json')
    train, train_id, _ = read('build/experiments/lut-compact-U50M-v1/manifest.json')
    train_by_path = {local(x['predicted']['path']): x for x in train['inputs']}
    if shutil.which('rg'):
        names = subprocess.check_output(['rg', '--files', '--hidden', '--no-ignore', 'build', '-g', '*.csv'],
                                        cwd=ROOT, text=True).splitlines()
    else:
        names = []
        for directory, subdirs, files in os.walk(ROOT / 'build', followlinks=False):
            subdirs[:] = [x for x in subdirs if not (Path(directory) / x).is_symlink()]
            names.extend(str((Path(directory) / x).relative_to(ROOT)) for x in files if x.endswith('.csv'))
    rows = []
    for name in names:
        path = ROOT / name
        s = path.lstat()
        if s.st_size <= LIMIT:
            continue
        relative = path.relative_to(ROOT).as_posix()
        safe = stat.S_ISREG(s.st_mode) and not any(p.is_symlink() for p in [path, *path.parents] if p.is_relative_to(ROOT))
        row = dict(path=relative, exact_windows_path='D:\\project\\RD_EDA_minimal\\' + relative.replace('/', '\\'),
                   current_stat=snap(path), raw_retained=True, regular_no_symlink=safe,
                   role='unclassified_preserve', eligible_for_root_cleanup=False,
                   historical_identity=None, current_payload_rehashed=False)
        if '/patent-calibration-v1/' in relative:
            row.update(role='external_task_preserve_untouched', reason='Explicit external-task protection')
        elif relative.startswith('build/samples/') or '/stage-profile-input-U10M-v1/' in relative:
            row.update(role='required_query_golden_or_expected_input_preserve')
        elif '/l120-fit-winner-' in relative:
            row.update(role='best_W_output_preserve', evidence=[report_id],
                       reason='User/root explicitly retain W U100M/U500M/M100M/C1B; historical full report unchanged')
        elif '/w-stage-profile-U10M-v1/' in relative:
            row.update(role='active_diagnostic_output_preserve', reason='Keep while stage/CSE investigations remain active')
        elif path in train_by_path:
            x = train_by_path[path]
            row.update(role='fitted_LUT_reproduction_input_preserve', historical_identity=x['predicted'],
                       evidence=[train_id], rows=x['rows'],
                       reason='Predictions are inputs to the frozen U50M fit, not a redundant benchmark output')
        elif relative.startswith(('build/eval/', 'build/benchmarks/')):
            run_path = path.with_suffix('.run.json')
            if run_path.exists() and run_path.stat().st_size <= MAX_METADATA:
                run, run_id, _ = read(run_path)
                identity = run.get('output_identity', {})
                score = run.get('score', {})
                accepted = (run.get('returncode') == 0 and run.get('failure') is None
                            and run.get('scoring', {}).get('returncode') == 0
                            and score.get('all_query_fields_match') is True
                            and identity.get('path') and local(identity['path']) == path
                            and identity.get('bytes') == s.st_size and len(identity.get('sha256', '')) == 64)
                historical_stat = run.get('output_stat_after_scoring')
                evidence = [run_id]
                summary_path = path.parent / 'summary.json'
                if '/q64-native-U500M/' in relative:
                    summary_path = ROOT / 'build/eval/q64-native-U500M-single-closed-v2/summary.json'
                elif '/variants/' in relative:
                    summary_path = path.parent.parent.parent / 'summary.json'
                summary_status = None
                if summary_path.exists() and summary_path.stat().st_size <= MAX_METADATA:
                    summary, summary_id, _ = read(summary_path)
                    evidence.append(summary_id)
                    summary_status = summary.get('status')
                    if '/q64-native-U500M/' in relative:
                        selected = [r for r in summary.get('runs', [])
                                    if local(r.get('output_identity', {}).get('path', '')) == path]
                        need(len(selected) == 1, 'Ambiguous Q64 first-run finalization')
                        need(selected[0]['output_identity'] == identity, 'Q64 derived identity differs')
                        historical_stat = selected[0].get('output_stat_after_scoring')
                exact_stat = historical_stat == row['current_stat'] if historical_stat else False
                match_mode = 'full_historical_stat' if exact_stat else 'no_matching_closed_stat'
                if not exact_stat and path in plan_by_path:
                    p = plan_by_path[path]
                    if p['historical_stat'] == row['current_stat'] and p['identity'] == identity and p['matches_historical_stat']:
                        exact_stat = True
                        match_mode = 'prior_bound_plan_full_stat'
                if path in link_by_path:
                    lk = link_by_path[path]
                    portable = dict(ino=lk['after']['ino'], size=lk['after']['bytes'],
                                    mtime_ns=lk['after']['mtime_ns'], nlink=lk['after']['nlink'])
                    match = all(row['current_stat'][k] == v for k, v in portable.items())
                    row['hardlink_receipt_portable_fields_match'] = match
                    row['hardlink_receipt_after'] = lk['after']
                    evidence.append(links_id)
                    row['cross_os_stat_caution'] = 'Windows receipt dev/creation-time differs from WSL dev/ctime; root must check Windows receipt fields before cleanup.'
                    if match and identity.get('sha256') == lk['after_sha256']:
                        match_mode = 'historical_hardlink_receipt_portable_fields_only'
                row.update(role='old_prediction_cleanup_candidate', historical_identity=identity,
                           strict_run_passed=bool(accepted), summary_status=summary_status,
                           score={k: score.get(k) for k in ('rows', 'accuracy', 'score_sum', 'exact', 'under', 'over', 'all_query_fields_match')},
                           historical_stat=historical_stat, closed_stat_matches=exact_stat,
                           identity_binding=match_mode, evidence=evidence,
                           eligible_for_root_cleanup=bool(safe and accepted and exact_stat and
                                                        str(summary_status).startswith('passed')),
                           scope='Only this old derived prediction CSV; preserve its package/source/score/log and metadata. Historical reports are immutable; later receipt must state raw_retained=false.')
                if 'direct-native-coordinate-full1b' in relative or 'frozen-mechanism-full100m' in relative:
                    row['reference_dependency'] = 'Previously used reference; cleanup is now user-authorized in principle, but future candidate strict reference comparison must use protected W or regenerate old reference. Existing comparisons remain historical evidence.'
            else:
                row['reason'] = 'Missing or oversized bounded run metadata; preserve until separately reviewed'
        rows.append(row)

    groups = defaultdict(list)
    for row in rows:
        s = row['current_stat']
        groups[(s['dev'], s['ino'])].append(row)
    inode_groups = []
    for (dev, ino), items in groups.items():
        size = items[0]['current_stat']['size']
        nlink = items[0]['current_stat']['nlink']
        inode_groups.append(dict(dev=dev, ino=ino, bytes_once=size, nlink=nlink,
                                 known_paths=[x['path'] for x in items], all_links_in_inventory=len(items) == nlink,
                                 reclaim_if_all_listed_paths_removed=size if len(items) == nlink else 0))
    by_sha = defaultdict(list)
    for row in rows:
        h = (row['historical_identity'] or {}).get('sha256')
        if h:
            by_sha[h].append(row['path'])
    eligible = [x for x in rows if x['eligible_for_root_cleanup']]
    logical = sum(x['current_stat']['size'] for x in eligible)
    physical = sum(x['bytes_once'] for x in inode_groups
                   if x['all_links_in_inventory'] and all(any(r['path'] == p for r in eligible) for p in x['known_paths']))
    for path, (_, _, before) in cache.items():
        need(snap(path) == before, 'Metadata changed during inventory')
    for row in rows:
        need(snap(ROOT / row['path']) == row['current_stat'], 'CSV stat changed during inventory')
    document = dict(schema='derived-csv-retention-inventory-v1',
                    status='metadata_inventory_only_no_deletion', recorded_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                    user_authorization='User confirmed manual deletion and requested fewer retained historical CSV results; root will select exact cleanup paths.',
                    threshold_bytes_exclusive=LIMIT, free_bytes=shutil.disk_usage(ROOT).free,
                    raw_csv_payload_bytes_read=0, raw_csv_hashes_computed=0, deletions=0,
                    entries=sorted(rows, key=lambda x: (-x['current_stat']['size'], x['path'])),
                    inode_groups=inode_groups,
                    duplicate_historical_sha_groups=[dict(sha256=k, paths=v) for k, v in by_sha.items() if len(v) > 1],
                    totals=dict(paths=len(rows), logical_bytes=sum(x['current_stat']['size'] for x in rows),
                                unique_inode_bytes=sum(x['bytes_once'] for x in inode_groups),
                                strict_stat_bound_cleanup_paths=len(eligible), strict_stat_bound_cleanup_logical_bytes=logical,
                                strict_stat_bound_reclaim_upper_bound_bytes=physical),
                    limitations=['Space figures are metadata-based upper bounds, not guaranteed allocation reclamation.',
                                 'An old full SHA is inherited; no current CSV content hash was computed.',
                                 'Candidates without matching historical stat remain review-only.',
                                 'Root must recheck exact paths/stat/open users immediately before separately recording/executing deletion.',
                                 'Protected W, required inputs, fit reproduction inputs and every external task file stay untouched.'],
                    tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    with output.open('x', encoding='utf-8') as stream:
        json.dump(document, stream, indent=2)
        stream.write('\n')
    print(json.dumps(dict(output=str(output), free_bytes=document['free_bytes'], totals=document['totals'])))


if __name__ == '__main__':
    main()
