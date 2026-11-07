"""Read-only evidence report for one package on U500M, M100M and C1B.

Only the ZIP and small provenance/evidence files are hashed. No estimator,
scorer, CSV hashing or benchmark is run. Missing or invalid evidence requires
--draft and can never produce a local acceptance claim. Platform is unverified.
"""
import argparse
import datetime
import hashlib
import json
import math
from pathlib import Path
import re
import sys
import zipfile
from evaluate import output_stat

from release_acceptance import local, identity, require, valid_sha, asset_map

ROOT = Path(__file__).resolve().parents[1]
COUNTERS = ('improved_absolute_error', 'harmed_absolute_error', 'equal_absolute_error',
    'official_score_improved', 'official_score_harmed', 'official_score_equal',
    'original_exact_harmed', 'new_overestimate', 'prediction_lowered', 'prediction_raised', 'prediction_unchanged')
DATASETS = {'U500M': (500_000_000, 50, 10_000_000, None),
            'M100M': (100_000_000, 500, 200_000, 25_000),
            'C1B': (1_000_000_000, 100, 10_000_000, 40_000)}
SAMPLES = {'uniform01-1m': ('U1M', 1_000_000), 'coordinate-balanced1m': ('C1M', 1_000_000),
           'mechanism-balanced1m': ('M1M', 1_000_000), 'family62-full200k': ('F62-200K', 200_000)}


def timing_evidence(accuracy, mean_cpu_s, repetitions, identical):
    """Report local measurements without borrowing either platform window's scale."""
    require(math.isfinite(mean_cpu_s) and mean_cpu_s >= 0, 'Invalid local CPU time')
    require(math.isfinite(accuracy) and 0 <= accuracy <= 100, 'Invalid reference accuracy')
    require(type(repetitions) is int and repetitions > 0, 'Invalid repetition count')
    return dict(mean_complete_process_cpu_s=mean_cpu_s, repetitions=repetitions,
        five_identical_runs_verified=repetitions >= 5 and identical,
        local_reference_time_score=None, local_reference_composite_score=None, platform_time_score=None,
        platform_composite_score=None, platform_time_target_96_verified=False,
        platform_1b_target=dict(average_cpu_s=72,time_score=96),
        platform_100m_screen_target=dict(cpu_s_approximate=12,source='User clarification; approximate screening criterion, not a local gate or conversion formula'),
        scope='Local CPU is not converted into any time or composite score. Only actual platform 1B evidence supports its time-score scale; platform 100M uses the separate approximate 12-second screening target.')


class Evidence:
    def __init__(self):
        self.cache = {}

    def read(self, path):
        path = local(path)
        if path not in self.cache:
            before = path.stat()
            raw = path.read_bytes()
            after = path.stat()
            require((before.st_size, before.st_mtime_ns, before.st_ctime_ns) ==
                    (after.st_size, after.st_mtime_ns, after.st_ctime_ns), 'Evidence changed while reading: ' + str(path))
            info = dict(path=path.relative_to(ROOT).as_posix(), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
            self.cache[path] = (json.loads(raw.decode('utf-8-sig')), info)
        return self.cache[path][0]

    def info(self, path):
        self.read(path)
        return self.cache[local(path)][1]


def same_content(a, b):
    return a['bytes'] == b['bytes'] and valid_sha(a['sha256']) == valid_sha(b['sha256'])


def same_file(a, b):
    return same_content(a, b) and local(a['path']) == local(b['path'])


def score_valid(score, rows):
    require(score['rows'] == rows and rows > 0, 'Scored row count mismatch')
    total, accuracy = score['score_sum'], score['accuracy']
    require(math.isfinite(total) and 0 <= total <= rows and math.isfinite(accuracy) and
            abs(100 * total / rows - accuracy) <= 1e-8, 'Invalid official score')
    require(all(type(score[k]) is int and score[k] >= 0 for k in ('exact', 'under', 'over')) and
            score['exact'] + score['under'] + score['over'] == rows, 'Invalid score counters')
    require(math.isfinite(score['mae']) and score['mae'] >= 0 and math.isfinite(score['mean_signed_error']), 'Invalid error statistics')


def comparison_valid(score, width=None):
    c, rows = score['comparison'], score['rows']
    require(c['rows'] == rows, 'Comparison row count mismatch')
    score_valid(c['reference'], rows)
    require(all(type(c[k]) is int and 0 <= c[k] <= rows for k in COUNTERS), 'Invalid comparison counters')
    for keys in (COUNTERS[:3], COUNTERS[3:6], COUNTERS[8:11]):
        require(sum(c[k] for k in keys) == rows, 'Comparison partition does not cover all rows')
    require(c['original_exact_harmed'] <= c['reference']['exact'] and c['new_overestimate'] <= score['over'], 'Impossible harm counters')
    delta = c['score_delta_sum']
    require(math.isfinite(delta) and abs(100 * delta / rows - c['accuracy_delta']) <= 1e-8 and
            abs(score['accuracy'] - c['reference']['accuracy'] - c['accuracy_delta']) <= 1e-8, 'Invalid score delta')
    if width:
        groups = score['fixed_row_groups']
        require(score['fixed_group_rows'] == width and len(groups) * width == rows, 'Fixed groups do not cover complete population')
        for group in groups:
            score_valid(group, width)
            comparison_valid(group)
        require(all(sum(g['comparison'][k] for g in groups) == c[k] for k in COUNTERS), 'Grouped comparison counters differ')
        require(abs(100 * math.fsum(g['comparison']['score_delta_sum'] for g in groups) / rows - c['accuracy_delta']) <= 1e-8,
                'Grouped score delta differs')
        require(abs(100 * math.fsum(g['comparison']['reference']['score_sum'] for g in groups) / rows - c['reference']['accuracy']) <= 1e-8,
                'Grouped reference score differs')
    return c


def package_context(args, evidence):
    package = identity(args.package)
    extracted = evidence.read(args.extraction)
    require(extracted['status'] == 'passed' and same_content(package, extracted['zip']), 'Package/extraction identity mismatch')
    for key in ('safe_paths_verified', 'symlinks_absent', 'crc_verified', 'zip_limit_pass',
                'executable_permission_verified', 'selected_payloads_match_pgo_manifest'):
        require(extracted.get(key) is True, 'Missing extraction check: ' + key)
    require(package['bytes'] <= 104_857_600, 'ZIP exceeds 100 MiB (104,857,600 bytes)')
    files = extracted['files']
    mapping = {f['name']: f for f in files}
    require(len(mapping) == len(files) and 'bin/estimate' in mapping, 'Duplicate/missing package member')
    require(all(n == 'bin/estimate' or n.startswith('bin/assets/') for n in mapping), 'Unexpected ZIP payload')
    binary = mapping['bin/estimate']
    require(binary['sha256'] == extracted['binary_sha256'], 'Extraction binary identity differs')
    assets = {n[len('bin/assets/'):]: [f['bytes'], valid_sha(f['sha256'])] for n, f in mapping.items() if n != 'bin/estimate'}
    require(bool(assets), 'Package has no assets')
    with zipfile.ZipFile(local(args.package)) as archive:
        require(len(archive.namelist()) == len(mapping) and set(archive.namelist()) == set(mapping), 'ZIP structure differs from extraction')
        for entry in archive.infolist():
            require(entry.file_size == mapping[entry.filename]['bytes'], 'ZIP uncompressed size differs')
            require((entry.external_attr >> 16) & 0o170000 != 0o120000, 'ZIP symlink')
        require(archive.getinfo('bin/estimate').external_attr >> 16 & 0o111, 'ZIP binary lacks execution bit')
        with archive.open('bin/estimate') as stream:
            require(hashlib.file_digest(stream, 'sha256').hexdigest() == binary['sha256'], 'ZIP binary content mismatch')
    return dict(package=package, binary=dict(bytes=binary['bytes'], sha256=binary['sha256']), assets=assets,
                assets_tree_sha256=hashlib.sha256(json.dumps(assets, sort_keys=True, separators=(',', ':')).encode()).hexdigest(),
                extraction=evidence.info(args.extraction))


def bind_summary(summary, context, evidence, *, rows=None, reference=False, two_columns=False):
    require(summary.get('status') == 'passed_local_checks', 'Evaluation missing, running or failed')
    if summary.get('single_run_finalization'):
        finalization_info = summary['single_run_finalization']
        finalization = evidence.read(finalization_info['path'])
        require(same_content(finalization_info, evidence.info(finalization_info['path'])) and
                finalization.get('schema') == 2 and finalization.get('final_stat_closure') is True and
                finalization['status'] == 'passed' and finalization['selected_repeat'] == 1 and
                finalization['estimator_executions'] == finalization['scorer_executions'] == 0,
                'Unbound or invalid single-run finalization')
        source_info = finalization['source_summary']
        original = evidence.read(source_info['path'])
        require(same_content(source_info, evidence.info(source_info['path'])) and
                original.get('status') == 'failed' and original.get('error', '').startswith('KeyboardInterrupt:') and
                len(summary['runs']) == 1 and summary['runs'][0] == original['runs'][0],
                'Finalization did not preserve the original FIRST completed run')
        require(all(summary[k] == original[k] for k in ('binary', 'assets', 'scorer', 'package', 'inputs')),
                'Finalized content identities differ from original evidence')
        first = original['runs'][0]
        require(same_file(finalization['first_run_record'], evidence.info(first['record_path'])),
                'Finalization does not bind original first-run record bytes')
        required = [summary[k] for k in ('binary', 'scorer', 'evaluator', 'package') if summary.get(k)]
        for item in summary['inputs']:
            required += [item, item['golden']]
        required.append(first['output_identity'])
        checked = finalization['checked_files']
        checks = {str(local(x['path'])): x for x in checked}
        require(len(checks) == len(checked) == len(required) and
                set(checks) == {str(local(x['path'])) for x in required}, 'Incomplete/duplicate finalization file closure')
        for info in required:
            closure = checks[str(local(info['path']))]
            require(same_file(closure, info) and output_stat(local(info['path'])) == closure['stat_snapshot'],
                    'Finalized content or retained file stat changed')
        asset_checks = finalization['asset_files_checked']
        by_path = {str(local(x['path'])): x for x in asset_checks}
        expected_assets = {str(local(x['path'])): x for x in summary['assets']['files'].values()}
        require(finalization['assets'] == summary['assets'] and len(by_path) == len(asset_checks) and
                set(by_path) == set(expected_assets), 'Finalized asset coverage differs')
        for path, info in expected_assets.items():
            require(same_file(by_path[path], info) and output_stat(local(path)) == by_path[path]['stat_snapshot'],
                    'Finalized asset content/stat changed')
        require(same_content(finalization['tool_snapshot'], identity(local(finalization['tool_snapshot']['path']))) and
                same_content(finalization['tool_snapshot'], finalization['tool']), 'Finalizer source snapshot is unbound')
        if finalization.get('previous_finalization'):
            prior_info = finalization['previous_finalization']; prior = evidence.read(prior_info['path'])
            require(same_content(prior_info, evidence.info(prior_info['path'])) and prior['status'] == 'passed' and
                    same_file(prior['source_summary'], source_info) and prior['selected_repeat'] == 1 and
                    prior['estimator_executions'] == prior['scorer_executions'] == 0 and
                    same_file(prior['first_run_record'], finalization['first_run_record']),
                    'Inherited full-hash provenance differs')
            prior_summary_info = finalization['previous_summary']; previous_summary = evidence.read(prior_summary_info['path'])
            require(same_content(prior_summary_info, evidence.info(prior_summary_info['path'])) and
                    previous_summary['status'] == 'passed_local_checks' and previous_summary['runs'] == [first] and
                    same_file(previous_summary['single_run_finalization'], prior_info) and
                    all(previous_summary[k] == summary[k] for k in ('binary', 'assets', 'scorer', 'evaluator', 'package', 'inputs')),
                    'Previous derived summary does not bind inherited hash evidence')
            previous_checks = {str(local(x['path'])): x for x in prior['checked_files']}
            require(len(previous_checks) == len(prior['checked_files']) == len(checks) and set(previous_checks) == set(checks),
                    'Inherited hash checks are incomplete')
            for path, check in checks.items():
                require(same_file(check, previous_checks[path]) and check['stat_snapshot'] == previous_checks[path]['stat_snapshot'],
                        'Inherited hash/stat closure differs from original checked evidence')
    require(summary.get('artifacts_unchanged') is True and summary.get('inputs_and_goldens_unchanged') is True, 'Final identities not verified')
    require(same_content(summary['binary'], context['binary']) and asset_map(summary) == context['assets'], 'Binary/assets differ from selected ZIP')
    pkg = summary.get('package', {})
    require(same_content(pkg, context['package']) and pkg.get('all_payload_hashes_match_selected_binary_and_assets') is True and
            pkg.get('zip_limit_pass') is True, 'Evaluation does not bind selected package payload')
    require(summary.get('native_invocation') is True and local(summary['assets']['path']) == local(summary['binary']['path']).parent / 'assets', 'Native adjacent-asset invocation required')
    inputs = {str(local(i['path'])): i for i in summary['inputs']}
    require(len(inputs) == len(summary['inputs']) and bool(inputs), 'Duplicate or empty evaluation inputs')
    if rows is not None:
        require(len(inputs) == 1 and summary['input_rows_per_repeat'] == rows, 'Expected one complete input, not shard/sample aggregation')
    if two_columns:
        require(all(i['input_format'] == 'request_two_columns' for i in inputs.values()), 'U500M requires real two-column requests')
    has_reference = bool(summary.get('reference_output'))
    if reference:
        require(has_reference, 'Required frozen reference is absent')
    if has_reference:
        require(summary.get('reference_output_unchanged') is True and summary.get('reference_output') and
                summary.get('reuse_identical_score') is False, 'Reference identity/reuse contract not verified')
    outputs, repeats, scores, first_scores = {}, {}, [], {}
    for run in summary['runs']:
        require(run.get('failure') is None and run.get('returncode') == 0, 'Estimator run failed')
        require(evidence.read(run['record_path']) == run, 'Run record differs from summary')
        key = str(local(run['input']['path']))
        require(key in inputs and same_file(run['input'], inputs[key]) and same_file(run['input']['golden'], inputs[key]['golden']), 'Run input/golden identity mismatch')
        repeats.setdefault(key, []).append(run['repeat'])
        outputs.setdefault(key, set()).add(valid_sha(run['output_identity']['sha256']))
        score = run['score']; score_valid(score, rows if rows is not None else score['rows'])
        require(first_scores.setdefault(key, score) == score, 'Identical-output repeats have different strict scores')
        require(score.get('all_query_fields_match') is True, 'Strict query matching not recorded')
        require(run.get('native_invocation') is True, 'Run was not native')
        command = run['command'][3:] if run['command'][:1] == ['taskset'] else run['command']
        require(command == [summary['binary']['path'], '-in', run['input']['path'], '-out', run['output']], 'Native command differs from -in/-out contract')
        require(0 < run['peak_rss_bytes'] <= 2_000_000_000 and 0 < run['rss_limit_bytes'] <= 2_000_000_000, 'RSS gate failed')
        require(run['sampled_max_threads'] == 1 and run['sampled_max_direct_children'] == 0, 'Thread/child-process gate failed')
        require(all(math.isfinite(run[k]) and run[k] > 0 for k in ('cpu_s', 'wall_s')), 'Missing whole-process CPU/wall time')
        scoring = run['scoring']; bound = run['scoring_identity']
        require(same_file(bound['input'], run['input']) and same_file(bound['golden'], run['input']['golden']) and
                same_content(bound['output'], run['output_identity']) and same_content(bound['scorer'], summary['scorer']), 'Scoring content identities differ')
        if scoring.get('executed') is True:
            require(scoring['returncode'] == 0, 'Strict scoring failed')
            expected = [summary['scorer']['path'], run['input']['golden']['path'], run['output']]
            if has_reference: expected.append(summary['reference_output']['path'])
            require(scoring['command'] == expected, 'Strict scorer command does not bind declared inputs')
        else:
            require(not has_reference and scoring.get('method') == 'identical_output_sha256_reuse', 'Unsupported score reuse')
            first = evidence.read(run['score_reused_from'])
            require(first['scoring'].get('executed') is True and first['scoring']['returncode'] == 0 and
                    not first.get('failure') and first['score'] == score and first['scoring_identity'] == bound and
                    first['output_identity']['sha256'] == run['output_identity']['sha256'] and
                    run['score_reuse_basis']['identity'] == bound and
                    evidence.info(run['score_reused_from'])['sha256'] == run['score_reuse_basis']['first_full_score_record']['sha256'], 'Unbound reused score')
        if has_reference:
            require(score.get('all_reference_query_fields_match') is True and
                    same_file(run['reference_output'], summary['reference_output']) and
                    same_file(bound['reference_output'], summary['reference_output']) and
                    bound['reference_output']['stat'] == summary['reference_output']['stat_snapshot'], 'Reference scoring identity differs')
            comparison_valid(score)
        scores.append(score)
    require(set(repeats) == set(inputs) and all(v == list(range(1, len(v) + 1)) for v in repeats.values()), 'Missing, repeated or out-of-order runs')
    require(all(len(v) == 1 for v in outputs.values()) and len({len(v) for v in repeats.values()}) == 1, 'Repeat output/number mismatch')
    return dict(repetitions=next(iter(map(len, repeats.values()))),
                execution_rows=sum(s['rows'] for s in scores), input_rows_counted_once=sum(r['score']['rows'] for r in summary['runs'] if r['repeat'] == 1),
                peak_rss_bytes=max(r['peak_rss_bytes'] for r in summary['runs']), sampled_max_threads=1,
                identical_output_sha256=True if next(iter(map(len, repeats.values()))) > 1 else None,
                five_identical_runs_verified=next(iter(map(len, repeats.values()))) >= 5,
                consistency_status='not_assessed_single_run' if next(iter(map(len, repeats.values()))) == 1 else 'historical_repeated_outputs_identical',
                mean_complete_process_cpu_s=math.fsum(r['cpu_s'] for r in summary['runs']) / len(summary['runs']),
                mean_complete_process_wall_s=math.fsum(r['wall_s'] for r in summary['runs']) / len(summary['runs']),
                input_formats=sorted({i['input_format'] for i in inputs.values()}), native_invocation=True,
                timing_scope='Local complete process only; repeated or separate-input times are not a platform time score')


def bind_lineage(code, summary, lineage_path, evidence):
    rows, shard_count, shard_rows, _ = DATASETS[code]
    lineage = evidence.read(lineage_path); info = summary['inputs'][0]
    require(same_file(lineage, info['golden']) and lineage['rows'] == rows, 'Concat is not evaluated golden')
    shards = lineage['inputs']
    require(len(shards) == shard_count and [Path(i['path']).name for i in shards] ==
            [f'data_{i:02d}.csv' for i in range(1, shard_count + 1)] and all(i['rows'] == shard_rows for i in shards), 'Wrong full-population shard order/rows')
    require(len({str(local(i['path'])) for i in shards}) == shard_count and len({valid_sha(i['sha256']) for i in shards}) == shard_count, 'Duplicate input shard identity')
    if code != 'U500M':
        plan_path = ROOT / 'data' / ('mechanism_100m' if code == 'M100M' else 'coordinate_1b') / 'summary.json'
        plan = evidence.read(plan_path)
        require([(Path(i['path']).name, i['rows'], i['sha256']) for i in shards] ==
                [(i['name'], i['rows'], i['sha256']) for i in plan['files']], 'Concat content differs from full dataset plan')
    else:
        require(lineage.get('role') == 'user-designated-final-comprehensive-acceptance', 'U500M lineage lacks designated role')
    result = dict(concat=evidence.info(lineage_path), shard_count=shard_count, rows=rows)
    if info['input_format'] == 'request_two_columns':
        meta_path = Path(str(local(info['path'])) + '.json'); meta = evidence.read(meta_path)
        require(meta['rows'] == rows and meta['golden_sha256'] == info['golden']['sha256'] and
                meta['golden_bytes'] == info['golden']['bytes'] and local(meta['golden']) == local(info['golden']['path']) and
                meta['request_sha256'] == info['sha256'] and meta['request_bytes'] == info['bytes'] and
                local(meta['request']) == local(info['path']) and meta.get('query_fields_and_order_preserved') is True and
                meta.get('independent_new_dataset') is False, 'Unbound label stripping')
        result['request_transform'] = evidence.info(meta_path)
    return result


def bind_reference(summary, baseline_path, evidence, rows, width):
    baseline = evidence.read(baseline_path)
    require(baseline.get('status') == 'passed_local_checks' and baseline.get('artifacts_unchanged') is True and
            baseline.get('inputs_and_goldens_unchanged') is True and len(baseline['inputs']) == 1, 'Frozen reference evaluation incomplete')
    first = baseline['runs'][0]
    # Earlier frozen baselines predate the explicit executed flag. Their exact
    # three-argument command + successful strict output is the execution proof;
    # an explicit reused/false execution record is never accepted here.
    baseline_command = [baseline['scorer']['path'], baseline['inputs'][0]['golden']['path'], first['output']]
    require(not first.get('failure') and first['scoring'].get('executed') is not False and
            first['scoring']['command'] == baseline_command and not first.get('score_reused_from') and first['scoring']['returncode'] == 0 and
            first['score'].get('all_query_fields_match') is True, 'Reference was not strictly scored')
    score_valid(first['score'], rows)
    require(same_file(summary['reference_output'], first['output_identity']) and
            same_file(summary['inputs'][0]['golden'], baseline['inputs'][0]['golden']), 'Reference output/golden not the frozen baseline')
    comparison = comparison_valid(summary['runs'][0]['score'], width)
    require(abs(comparison['reference']['accuracy'] - first['score']['accuracy']) <= 1e-8 and
            all(comparison['reference'][key] == first['score'][key] for key in ('rows', 'exact', 'under', 'over')), 'Reference comparison disagrees with frozen baseline score')
    return dict(frozen_evaluation=evidence.info(baseline_path), output=summary['reference_output'], **comparison)


def bind_pgo(args, context, evidence):
    pgo = evidence.read(args.pgo); provenance = evidence.read(args.provenance)
    require(pgo.get('status') == 'complete' and pgo.get('pgo') is True and
            pgo['binary_sha256'] == context['binary']['sha256'] and pgo['binary_bytes'] == context['binary']['bytes'], 'PGO binary differs')
    require(pgo['asset_sha256'] == {k: v[1] for k, v in context['assets'].items()}, 'PGO assets differ')
    require(same_content(provenance['manifest'], evidence.info(args.pgo)) and same_content(provenance['binary'], context['binary']) and
            same_content(provenance['package'], context['package']), 'Source/build provenance identity differs')
    source_flag = 'all_manifest_dependencies_exactly_match_commit'
    compiled_flag = 'all_manifest_compiled_dependencies_exactly_match_commit'
    flags_present = [provenance[k] for k in (source_flag, compiled_flag) if k in provenance]
    require(flags_present and all(v is True for v in flags_present) and
            re.fullmatch('[0-9a-f]{40}', provenance['source_commit']), 'Missing exact source commit')
    deps = provenance['dependencies']
    require(len(deps) == len(pgo['dependencies']) == provenance['dependencies_count'] and
            {d['path']: d['manifest_sha256'] for d in deps} == pgo['dependencies'] and
            all(d['exact'] is True and d['commit_sha256'] == d['manifest_sha256'] for d in deps), 'Source dependencies do not match PGO manifest')
    profile_expected = {str(local(pgo['profile_dir']) / name): info for name, info in pgo['profiles'].items()}
    require(len(profile_expected) > 0 and {str(local(p['path'])) for p in provenance['profiles']} == set(profile_expected), 'PGO profile paths differ')
    for p in provenance['profiles']:
        require(same_content(p, profile_expected[str(local(p['path']))]) and same_content(identity(p['path']), p), 'PGO profile changed')
    for key in ('matched_source', 'full_commit_archive', 'build_evidence'):
        require(same_content(identity(provenance[key]['path']), provenance[key]), 'Source/build archive changed: ' + key)
    require(all(r['returncode'] == 0 and r['failure'] is None for r in pgo['training']), 'PGO training failed')
    return dict(manifest=evidence.info(args.pgo), provenance=evidence.info(args.provenance), source_commit=provenance['source_commit'],
                profile_count=len(profile_expected), dependency_count=len(deps),
                bit_identical_rebuild_executed=provenance.get('bit_identical_rebuild_executed') is True,
                training_inputs=pgo['inputs'], training_scope='PGO execution with /dev/null is not accuracy acceptance or real-output timing')


def bind_expected(args, context, evidence):
    validation = evidence.read(args.expected_validation); summary = evidence.read(args.expected_summary)
    oracle = evidence.read(args.expected_manifest)
    require(validation.get('status') == oracle.get('status') == 'passed' and
            validation['binary_sha256'] == context['binary']['sha256'] and
            validation['expected_manifest_sha256'] == evidence.info(args.expected_manifest)['sha256'], 'Native expected validation identity mismatch')
    if 'package' in validation:
        require(same_content(validation['package'], context['package']), 'Native validator package differs')
    if 'summary_sha256' in validation:
        require(valid_sha(validation['summary_sha256']) == evidence.info(args.expected_summary)['sha256'], 'Native validator summary differs')
    if 'evaluator_sha256' in validation:
        require(valid_sha(validation['evaluator_sha256']) == summary['evaluator']['sha256'], 'Native validator evaluator differs')
    require(set(validation['datasets']) == set(oracle['datasets']) == set(SAMPLES), 'Expected sample list differs')
    checks = bind_summary(summary, context, evidence)
    require(len(summary['runs']) == 4 and checks['repetitions'] == 1, 'Expected four native development cases')
    outputs = {r['output_identity']['sha256']: r for r in summary['runs']}
    require(len(outputs) == len(summary['runs']), 'Ambiguous expected output-to-run mapping')
    samples = {}
    for name, (label, rows) in SAMPLES.items():
        v, o = validation['datasets'][name], oracle['datasets'][name]
        digest = v['output_sha256']; require(digest in outputs, 'Validated sample output absent from summary')
        run = outputs[digest]
        require(v['all_bytes_equal_expected'] is True and v['rows'] == o['rows'] == run['score']['rows'] == rows and
                digest == o['expected']['sha256'] and same_file(run['input']['golden'], o['golden']), 'Sample expected output/input differs')
        samples[label] = dict(rows=rows, accuracy=run['score']['accuracy'], output_sha256=digest,
                              run_record=evidence.info(run['record_path']), input_format=run['input']['input_format'],
                              cpu_s=run['cpu_s'], peak_rss_bytes=run['peak_rss_bytes'],
                              sampled_max_threads=run['sampled_max_threads'],
                              full_population_coverage_added=0, subset_of='M100M' if label in ('M1M', 'F62-200K') else 'C1B' if label == 'C1M' else 'U500M')
    return dict(validation=evidence.info(args.expected_validation), summary=evidence.info(args.expected_summary),
                oracle=evidence.info(args.expected_manifest), samples=samples, **checks)


def report_status(complete, gates):
    return 'draft' if not complete else 'local_gates_passed' if all(gates.values()) else 'local_gates_failed'


def native_u1m_from_expected(bound):
    require(bound is not None, 'Cannot inherit U1M from invalid expected validation')
    sample = bound['samples']['U1M']
    require(sample['rows'] == 1_000_000 and sample['input_format'] == 'request_two_columns',
            'Inherited U1M is not the complete two-column native sample')
    return dict(evidence=bound['summary'], run_record=sample['run_record'], coverage_rows_added=0,
                reused_existing_execution=True, additional_estimator_executions=0,
                method='U1M from the same-package four-case strict native expected validation',
                **{k: v for k, v in sample.items() if k != 'run_record'})


def gate_results(complete, context, uniform):
    return dict(complete_bound_evidence=complete,
        U500M_accuracy_strictly_above_99_3=bool(uniform and uniform['accuracy'] > 99.3),
        ZIP_at_most_104857600=bool(context and context['package']['bytes'] <= 104_857_600),
        all_evaluated_runs_RSS_at_most_2000000000=complete,
        all_evaluated_runs_sampled_threads_exactly_1=complete,
        same_package_binary_assets_everywhere=complete)


def create_report(args):
    out = local(args.out_dir); require(not out.exists(), 'Refusing to overwrite report directory')
    evidence = Evidence(); errors = []; report = dict(schema=1, created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
        status='draft', local_acceptance_pass=False, datasets={}, evidence_errors=errors,
        platform=dict(verified=False, accuracy_score=None, time_score=None, time_target=96, time_target_pass=None,
                      note='No platform result is supplied or inferred by this report'),
        data_roles='User authorizes U/C/M optimization. U500M is designated comprehensive acceptance; exposure/overlap is disclosed, not claimed blind.',
        coverage=dict(query_uniqueness_verified=False, cross_dataset_independence_verified=False,
                      samples_added_to_full_population_rows=0, F62_200K='Subset of M100M; not a fourth full dataset'),
        tool=identity(Path(__file__)), helper=identity(ROOT / 'tools/release_acceptance.py'))
    def attempt(name, function):
        try: return function()
        except (OSError, ValueError, KeyError, TypeError, IndexError, AssertionError) as error:
            errors.append(dict(evidence=name, error=f'{type(error).__name__}: {error}')); return None
    context = attempt('package/extraction', lambda: package_context(args, evidence))
    if context:
        report.update(package=context['package'], binary=context['binary'], assets_tree_sha256=context['assets_tree_sha256'])
        report['pgo'] = attempt('PGO/source', lambda: bind_pgo(args, context, evidence))
        for code, summary_path, lineage_path, baseline_path in (
            ('U500M', args.u_summary, args.u_lineage, None), ('M100M', args.m_summary, args.m_lineage, args.m_reference),
            ('C1B', args.c_summary, args.c_lineage, args.c_reference)):
            def full():
                summary = evidence.read(summary_path); rows, _, _, width = DATASETS[code]
                checks = bind_summary(summary, context, evidence, rows=rows, reference=baseline_path is not None, two_columns=code == 'U500M')
                if code == 'U500M': require(checks['repetitions'] >= args.required_u_repeats, 'U500M repetition requirement incomplete')
                score = summary['runs'][0]['score']
                result = dict(evidence=evidence.info(summary_path), full_population_rows=rows, accuracy=score['accuracy'],
                    score_sum=score['score_sum'], exact=score['exact'], under=score['under'], over=score['over'],
                    mae=score['mae'], mean_signed_error=score['mean_signed_error'], lineage=bind_lineage(code, summary, lineage_path, evidence), **checks)
                result['time_and_composite'] = timing_evidence(result['accuracy'],
                    result['mean_complete_process_cpu_s'], result['repetitions'], result['identical_output_sha256'])
                if baseline_path: result['comparison'] = bind_reference(summary, baseline_path, evidence, rows, width)
                return result
            report['datasets'][code] = attempt(code, full)
        report['expected_native_samples'] = attempt('native expected samples', lambda: bind_expected(args, context, evidence))
        def smoke():
            if getattr(args, 'native_from_expected', False):
                return native_u1m_from_expected(report['expected_native_samples'])
            summary=evidence.read(args.native_summary); checks=bind_summary(summary,context,evidence,rows=1_000_000,two_columns=True)
            oracle=evidence.read(args.expected_manifest)['datasets']['uniform01-1m']
            require(summary['runs'][0]['output_identity']['sha256']==oracle['expected']['sha256'] and
                    same_file(summary['inputs'][0]['golden'],oracle['golden']), 'Native U1M differs from expected oracle')
            return dict(evidence=evidence.info(args.native_summary), coverage_rows_added=0, **checks)
        report['native_U1M'] = attempt('native U1M', smoke)
    complete = context is not None and not errors
    u = report['datasets'].get('U500M')
    report['gates'] = gate_results(complete, context, u)
    report['status'] = report_status(complete, report['gates'])
    report['local_acceptance_pass'] = report['status'] == 'local_gates_passed'
    report['timing_note'] = 'Local native complete-I/O CPU/wall only; no local time/composite-score conversion. Platform 1B: 72s corresponds to time score96. Platform100M: approximately12s is a separate screening target, not a formula. Three-column M/C timing is diagnostic; datasets differ in size/distribution. Platform time/composite remain unverified.'
    report['score_formula_source'] = identity(ROOT / 'docs/赛题描述.md')
    require(complete or args.draft, 'Incomplete/invalid evidence requires --draft: ' + json.dumps(errors, ensure_ascii=False))
    out.mkdir(parents=True)
    (out/'report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    lines=['# Candidate campaign report','',f"Status: **{report['status']}**. Platform verification: **not available**.",'']
    if context:
        lines += [f"Package: `{context['package']['path']}` ({context['package']['bytes']:,} bytes).",
                  f"ZIP SHA256: `{context['package']['sha256']}`.",f"Binary SHA256: `{context['binary']['sha256']}`.",'']
    lines += ['| Dataset | Complete rows counted once | Runs | Accuracy | Local CPU (s) | Platform time score | Peak RSS |',
              '| --- | ---: | ---: | ---: | ---: | --- | ---: |']
    for code in DATASETS:
        d=report['datasets'].get(code)
        if d:
            lines.append(f"| {code} | {d['full_population_rows']:,} | {d['repetitions']} | {d['accuracy']:.10f} | {d['mean_complete_process_cpu_s']:.6f} | not measured | {d['peak_rss_bytes']:,} |")
        else:
            lines.append(f'| {code} | incomplete/unverified | — | — | — | not measured | — |')
    lines += ['', 'Repeated executions do not add coverage. U1M/C1M/M1M are samples; F62-200K belongs to M100M. Sample rows add zero to full-population coverage.', '',
              'U500M gate: accuracy > 99.3. Resource gates: RSS ≤ 2,000,000,000 bytes, sampled threads = 1, ZIP ≤ 104,857,600 bytes.', '']
    if report.get('expected_native_samples'):
        lines += ['| Exposed native sample | Rows | Accuracy | Full dataset |', '| --- | ---: | ---: | --- |']
        for name, sample in report['expected_native_samples']['samples'].items():
            lines.append(f"| {name} | {sample['rows']:,} | {sample['accuracy']:.10f} | subset of {sample['subset_of']} |")
        lines += ['', 'These sample results do not replace missing full C1B/M100M results. U1M may be inherited from this existing validation without a second execution.', '']
    for code in ('M100M','C1B'):
        d=report['datasets'].get(code)
        if d:
            c=d['comparison'];lines += [f"{code}: score delta {c['accuracy_delta']:+.10f}; absolute-error improved/harmed/equal {c['improved_absolute_error']:,}/{c['harmed_absolute_error']:,}/{c['equal_absolute_error']:,}; original-exact harmed {c['original_exact_harmed']:,}; new overestimates {c['new_overestimate']:,}; predictions lowered {c['prediction_lowered']:,}.", '']
    lines += ['Absolute-error changes and computed official-score changes are separate JSON counters; tanh saturation can tie scores despite unequal errors.', '',
              report['data_roles'], '', report['timing_note'], '', 'Platform accuracy/time score and the ≥96 time target remain unverified.']
    if errors:lines += ['', 'Draft evidence gaps:']+[f"- {x['evidence']}: {x['error']}" for x in errors]
    (out/'README.md').write_text('\n'.join(lines)+'\n',encoding='utf-8')
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__)
    defaults=dict(package='dist/candidates/ring-q64-pgo-20261104.zip',extraction='build/release-smoke/q64-pgo/extraction.json',
        pgo='build/pgo/endpoint-q64-csv-01/manifest.json',provenance='build/release-provenance/q64-pgo/provenance.json',
        u_summary='build/eval/q64-native-U500M-single-closed-v2/summary.json',m_summary='build/eval/q64-native-mechanism-full100m/summary.json',
        c_summary='build/eval/q64-native-coordinate-full1b/summary.json',u_lineage='build/samples/U500M.concat.json',
        m_lineage='build/samples/mechanism-full100m.concat.json',c_lineage='build/samples/coordinate-full1b.concat.json',
        m_reference='build/eval/frozen-mechanism-full100m/summary.json',c_reference='build/eval/direct-native-coordinate-full1b/summary.json',
        native_summary='build/eval/q64-pgo-native-u1m/summary.json',expected_summary='build/eval/q64-pgo-native-development/summary.json',
        expected_validation='build/eval/q64-pgo-native-development/validation.json',
        expected_manifest='build/experiments/endpoint-envelope-v3-64-q2clip127/expected-production-v1/manifest.json')
    for name,value in defaults.items():p.add_argument('--'+name.replace('_','-'),type=Path,default=ROOT/value)
    p.add_argument('--out-dir',type=Path,required=True);p.add_argument('--draft',action='store_true')
    p.add_argument('--native-from-expected',action='store_true',help='Reuse the already validated two-column U1M run in the four-case native expected summary; no separate smoke or new execution')
    p.add_argument('--required-u-repeats',type=int,default=1,choices=[1],help='User requires one local execution per candidate/input; repeated runs are not required')
    a=p.parse_args()
    if a.required_u_repeats < 1:p.error('required-u-repeats must be positive')
    try:
        report=create_report(a);print(json.dumps(dict(status=report['status'],out_dir=str(local(a.out_dir)),errors=report['evidence_errors'])))
        return 0 if report['status'] in ('draft','local_gates_passed') else 1
    except (OSError,ValueError,KeyError,TypeError) as error:
        print(f'{type(error).__name__}: {error}',file=sys.stderr);return 1


if __name__=='__main__':sys.exit(main())
