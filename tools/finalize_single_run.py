"""Finalize the FIRST completed run after user-cancelled repeat evaluation.

No estimator or scorer is executed. Original evidence is immutable; this emits
a separately identified single-run summary after completing content checks.
"""
import argparse
import copy
import json
from pathlib import Path
import sys

import evaluate as ev


def require(condition, message):
    if not condition:
        raise ValueError(message)


def checked(info):
    path = ev.inside(info['path'])
    before = ev.output_stat(path)
    actual = ev.file_identity(path)
    after = ev.output_stat(path)
    require(before == after, 'File changed while hashing: ' + str(path))
    require(actual['bytes'] == info['bytes'] and actual['sha256'] == info['sha256'],
            'Content differs from completed run: ' + str(path))
    return dict(actual, stat_snapshot=after)


def expected_files(original, first):
    values = [original[name] for name in ('binary', 'scorer', 'evaluator', 'package') if original.get(name)]
    for item in original['inputs']:
        values += [item, item['golden']]
    values.append(first['output_identity'])
    require(len({str(ev.inside(x['path'])) for x in values}) == len(values), 'Duplicate closure paths')
    return values


def finalize(source, out, previous_finalization=None):
    source, out = ev.inside(source), ev.inside(out)
    require(not out.exists(), 'Refusing to overwrite finalization evidence')
    original_identity = ev.reference_identity(source)
    original = json.loads(source.read_text())
    require(not original.get('reference_output'), 'Reference-output mode is unsupported by this single-run finalizer')
    require(original.get('status') == 'failed' and original.get('error', '').startswith('KeyboardInterrupt:'),
            'Expected the preserved user-interrupted repeat evaluator')
    require(len(original['inputs']) == 1 and original['runs'], 'Expected one complete input with a saved first run')
    first = original['runs'][0]
    require(first['repeat'] == 1 and first.get('failure') is None and first['returncode'] == 0,
            'First run did not complete successfully')
    require(first['scoring'].get('executed') is True and first['scoring']['returncode'] == 0 and
            first['score']['all_query_fields_match'] is True, 'First run lacks executed strict scoring')
    record = ev.inside(first['record_path'])
    record_identity = ev.reference_identity(record)
    require(json.loads(record.read_text()) == first, 'First run record differs from source summary')
    require(first['peak_rss_bytes'] <= 2_000_000_000 and first['sampled_max_threads'] == 1 and
            first['sampled_max_direct_children'] == 0, 'First run resource limits failed')
    required = expected_files(original, first)
    prior = prior_identity = prior_summary_identity = None
    if previous_finalization is not None:
        previous_finalization = ev.inside(previous_finalization)
        prior_identity = ev.reference_identity(previous_finalization)
        prior = json.loads(previous_finalization.read_text())
        prior_summary_path = previous_finalization.parent / 'summary.json'
        prior_summary_identity = ev.reference_identity(prior_summary_path)
        prior_summary = json.loads(prior_summary_path.read_text())
        require(prior_summary.get('status') == 'passed_local_checks' and
                all(prior_summary['single_run_finalization'][k] == prior_identity[k] for k in ('path', 'bytes', 'sha256')) and
                prior_summary.get('runs') == [first] and
                all(prior_summary[k] == original[k] for k in ('binary', 'assets', 'scorer', 'evaluator', 'package', 'inputs')),
                'Previous derived summary does not bind the previous finalization and same first run')
        require(prior.get('status') == 'passed' and prior['selected_repeat'] == 1 and
                prior['estimator_executions'] == prior['scorer_executions'] == 0 and
                prior['source_summary'] == original_identity, 'Previous finalization does not bind this interrupted source')
        require(all(prior['first_run_record'][k] == record_identity[k] for k in ('path', 'bytes', 'sha256')),
                'Previous finalization first record differs')
        previous_files = {str(ev.inside(x['path'])): x for x in prior['checked_files']}
        require(len(previous_files) == len(prior['checked_files']) == len(required) and
                set(previous_files) == {str(ev.inside(x['path'])) for x in required}, 'Previous hash closure is incomplete')
        for info in required:
            saved = previous_files[str(ev.inside(info['path']))]
            require(all(saved[k] == info[k] for k in ('bytes', 'sha256')) and
                    ev.output_stat(ev.inside(info['path'])) == saved['stat_snapshot'],
                    'Previously hashed content stat/identity changed; cannot inherit: ' + info['path'])
    out.mkdir(parents=True)
    tool_path = Path(__file__).resolve()
    tool_identity = ev.reference_identity(tool_path)
    tool_snapshot = out / 'finalizer-source.py'
    tool_snapshot.write_bytes(tool_path.read_bytes())
    require(ev.sha(tool_snapshot) == tool_identity['sha256'], 'Finalizer source changed while archiving')
    note = dict(schema=2, status='checking', started_utc=ev.stamp(), reason='User instructed local evaluation once only; pending repeats cancelled.',
                source_summary=original_identity, source_status=original['status'], source_error=original['error'],
                first_run_record=record_identity, selected_repeat=1,
                historical_completed_runs=len(original['runs']), additional_runs_used_for_acceptance=False,
                estimator_executions=0, scorer_executions=0, tool=tool_identity,
                tool_snapshot=ev.file_identity(tool_snapshot), checked_files=[], asset_files_checked=[],
                previous_finalization=prior_identity, previous_summary=prior_summary_identity, final_stat_closure=False,
                closure_method='Reuse prior full SHA only under exact unchanged stat; fresh asset hashes; final all-file stat closure' if prior else
                               'Fresh content hashes followed by final all-file stat closure')
    ev.save(out / 'finalization.json', note)
    try:
        for info in required:
            if prior:
                saved = previous_files[str(ev.inside(info['path']))]
                require(ev.output_stat(ev.inside(info['path'])) == saved['stat_snapshot'], 'Prior hash stat changed before reuse')
                note['checked_files'].append(dict(saved, verification='prior_full_sha256_plus_unchanged_stat'))
            else:
                note['checked_files'].append(dict(checked(info), verification='fresh_full_sha256'))
        asset_root = ev.inside(original['assets']['path'])
        actual_members = {p.relative_to(asset_root).as_posix() for p in asset_root.rglob('*') if p.is_file()}
        require(actual_members == set(original['assets']['files']), 'Asset member list changed')
        for name, info in original['assets']['files'].items():
            require(ev.inside(info['path']) == asset_root / name, 'Asset path differs from registered member')
            note['asset_files_checked'].append(checked(info))
        note['assets'] = original['assets']
        require(ev.reference_identity(source) == original_identity, 'Original evidence changed during finalization')
        require(ev.reference_identity(record) == record_identity and json.loads(record.read_text()) == first, 'First record changed during finalization')
        if prior:
            require(ev.reference_identity(previous_finalization) == prior_identity, 'Prior finalization changed')
            require(ev.reference_identity(prior_summary_path) == prior_summary_identity, 'Prior derived summary changed')
        require(ev.reference_identity(tool_path) == tool_identity, 'Finalizer changed during execution')
        for info in note['checked_files'] + note['asset_files_checked']:
            require(ev.output_stat(ev.inside(info['path'])) == info['stat_snapshot'], 'File changed after content check: ' + info['path'])
        note['final_stat_closure'] = True
        result = copy.deepcopy(original)
        result.pop('error', None)
        result['source_evaluator_argv'] = result.pop('argv')
        result['runs'] = [first]
        result['aggregate'] = ev.aggregate([first])
        result['per_repeat'] = [result['aggregate']]
        result['input_rows_per_repeat'] = first['score']['rows']
        result['artifacts_unchanged'] = True
        result['inputs_and_goldens_unchanged'] = True
        result['inputs_unchanged'] = True
        result['reference_output_unchanged'] = True
        result['reuse_identical_score'] = False
        result['consistency'] = []
        result['consistency_five_runs_verified'] = False
        result['consistency_status'] = 'not_assessed_single_run_per_user_instruction'
        result['single_input_process_timing'] = dict(rows=first['score']['rows'], repetitions=1,
            cpu_s=first['cpu_s'], wall_s=first['wall_s'],
            scope='First completed local execution only; no platform score or repeated-run estimate')
        limit = original['acceptance_limits']['accuracy_strictly_greater_than']
        result['accuracy_target_pass'] = limit is None or first['score']['accuracy'] > limit
        require(result['accuracy_target_pass'], 'First run accuracy target failed')
        note.update(status='passed', finished_utc=ev.stamp())
        ev.save(out / 'finalization.json', note)
        result['single_run_finalization'] = ev.file_identity(out / 'finalization.json')
        result['status'] = 'passed_local_checks'
        result['finished_utc'] = ev.stamp()
        result['cautions'].append('Original repeat campaign was interrupted by user instruction. This derived summary selects the first run only and completes content verification without rerunning the estimator or scorer.')
        ev.save(out / 'summary.json', result)
        return dict(status=result['status'], summary=str(out / 'summary.json'), accuracy=first['score']['accuracy'], cpu_s=first['cpu_s'])
    except BaseException as error:
        note.update(status='failed', error=f'{type(error).__name__}: {error}', finished_utc=ev.stamp())
        ev.save(out / 'finalization.json', note)
        raise


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out-dir', type=Path, required=True)
    parser.add_argument('--previous-finalization', type=Path,
                        help='Repair prior hash evidence using exact saved stats; never rehash unchanged large CSVs')
    args = parser.parse_args()
    print(json.dumps(finalize(args.source, args.out_dir, args.previous_finalization)))
