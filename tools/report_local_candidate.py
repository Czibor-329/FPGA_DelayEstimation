"""Metadata-only same-output candidate report; see --help for the pinned JSON plan.

Plan fields: candidate, expected_source_commit, expected_package_sha256,
local_estimation_policy:{path,bytes,sha256},
provenance:{path,bytes,sha256}, datasets:[{name,rows,family,
candidate_summary:{path,bytes,sha256}, baseline_summary:{path,bytes,sha256},
retention_receipt?:{path,bytes,sha256}}]. Baseline is canonical W, not initial package.
Optional full_suite_required defaults to [U500M,M100M,C1B].
comparison_basis defaults to scorer_reference; explicitly select
full_output_sha256_identity for no-reference candidate runs. A dataset may
override the plan-wide basis. Derived counters are never scorer measurements.
All inputs are metadata; CSV/ZIP/binary/asset payloads are never opened.
"""
import argparse
import datetime
import hashlib
import json
import math
import stat
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
W_PACKAGE = '539bef44635a246870a2f2abf0594d5f7ea30b4dfa4575203ae7427a8da71eb1'
W_BINARY = '5a5da970e7534246f84edf2d05387fbda116f6da0a3664b7673fec39859a7dfd'
SCORE_FIELDS = ('rows', 'accuracy', 'score_sum', 'exact', 'under', 'over', 'checksum')


def need(ok, message):
    if not ok:
        raise ValueError(message)


def local(value):
    value = str(value).replace('\\', '/')
    for prefix in ('/mnt/d/project/RD_EDA_minimal/', 'D:/project/RD_EDA_minimal/'):
        if value.startswith(prefix):
            value = value[len(prefix):]
    p = ROOT / value
    need(p.resolve().is_relative_to(ROOT), 'Path outside minimal workspace')
    return p


def snapshot(p):
    need(p.resolve() == p and not any(x.is_symlink() for x in [p, *p.parents] if x.is_relative_to(ROOT)),
         'Symlink or redirected path')
    s = p.lstat()
    need(stat.S_ISREG(s.st_mode), 'Expected regular file')
    return dict(dev=s.st_dev, ino=s.st_ino, size=s.st_size,
                mtime_ns=s.st_mtime_ns, ctime_ns=s.st_ctime_ns, nlink=s.st_nlink)


def content_id(value):
    need(isinstance(value, dict) and isinstance(value.get('bytes'), int)
         and value['bytes'] > 0 and isinstance(value.get('sha256'), str)
         and len(value['sha256']) == 64 and all(c in '0123456789abcdef' for c in value['sha256']),
         'Missing/invalid content identity')
    return value['bytes'], value['sha256']


def equal_id(a, b, message):
    need(content_id(a) == content_id(b), message)


class Metadata:
    def __init__(self):
        self.cache = {}
        self.stat_checks = {}

    def read(self, identity):
        p = local(identity['path'])
        expected = content_id(identity)
        need(p.suffix == '.json' and expected[0] <= 64_000_000, 'Only bounded JSON metadata allowed')
        if p not in self.cache:
            before = snapshot(p)
            raw = p.read_bytes()
            actual = dict(path=p.relative_to(ROOT).as_posix(), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
            need(snapshot(p) == before, 'Metadata changed while reading')
            self.cache[p] = (json.loads(raw), actual, before)
        value, actual, _ = self.cache[p]
        equal_id(actual, identity, 'Metadata digest differs: ' + str(p))
        return value

    def check_stat(self, identity, expected):
        content_id(identity)
        need(isinstance(expected, dict), 'Historical stat missing')
        p = local(identity['path'])
        actual = snapshot(p)
        need(actual == expected and actual['size'] == identity['bytes'], 'Closed stat changed: ' + str(p))
        self.stat_checks[p] = actual
        return actual

    def close(self):
        for p, (_, _, before) in self.cache.items():
            need(snapshot(p) == before, 'Metadata changed during reporting')
        for p, before in self.stat_checks.items():
            need(snapshot(p) == before, 'Payload stat changed during reporting')


def single_run(summary, rows):
    need(summary.get('status') == 'passed_local_checks', 'Summary not fully passed')
    need(len(summary.get('runs', [])) == 1, 'Exactly one measured run required')
    need(len(summary.get('inputs', [])) == 1, 'One actual full input required')
    for flag in ('artifacts_unchanged', 'inputs_and_goldens_unchanged', 'reference_output_unchanged'):
        need(summary.get(flag) is True, 'Missing final identity closure: ' + flag)
    r = summary['runs'][0]
    need(r.get('returncode') == 0 and r.get('failure') is None, 'Estimator failed')
    need(r.get('native_invocation') is True and summary.get('native_invocation') is True, 'Native invocation required')
    need(r.get('scoring', {}).get('returncode') == 0 and r.get('score_reused_from') is None, 'Full strict score required')
    score = r.get('score', {})
    need(score.get('rows') == rows and score.get('all_query_fields_match') is True, 'Strict rows/query match missing')
    need(sum(score[k] for k in ('exact', 'under', 'over')) == rows, 'Score counts inconsistent')
    need(0 <= score['accuracy'] <= 100 and math.isclose(score['accuracy'], 100*score['score_sum']/rows, abs_tol=1e-10),
         'Score accuracy/sum inconsistent')
    need(0 < r['peak_rss_bytes'] <= 2_000_000_000 and r['sampled_max_threads'] == 1,
         'Resource gate failed')
    need(r.get('sampled_max_direct_children', 0) == 0, 'Unexpected estimator child process')
    need(summary['package'].get('all_payload_hashes_match_selected_binary_and_assets') is True,
         'Package payload binding missing')
    need(summary['package'].get('zip_limit_pass') is True and summary['package']['bytes'] <= 104_857_600,
         'ZIP gate failed')
    equal_id(r['output_identity'], r['scoring_identity']['output'], 'Run output/scoring digest differs')
    equal_id(summary['scorer'], r['scoring_identity']['scorer'], 'Scorer identity differs')
    cmd = r['command']
    binary = summary['binary']['path']
    need(cmd.count(binary) == 1, 'Native command binary is ambiguous')
    at = cmd.index(binary)
    need(cmd[:at] == ['taskset', '-c', cmd[2]] and at == 3,
         'Unexpected native command prefix')
    need(cmd[at:] == [binary, '-in', r['scoring_identity']['input']['path'], '-out', r['output_identity']['path']],
         'Native command is not binary -in INPUT -out OUTPUT')
    return r


def exact_comparison(candidate, baseline, rows):
    equal_id(candidate['output_identity'], baseline['output_identity'], 'Outputs are not byte-identical')
    si = candidate['scoring_identity']
    equal_id(si.get('reference_output'), baseline['output_identity'], 'Scored reference is not canonical W')
    for key in ('input', 'golden'):
        equal_id(si[key], baseline['scoring_identity'][key], 'Input/golden differ across versions')
    c = candidate['score'].get('comparison')
    need(isinstance(c, dict) and c.get('rows') == rows, 'Strict reference comparison missing')
    for key in ('improved_absolute_error', 'harmed_absolute_error', 'official_score_improved',
                'official_score_harmed', 'original_exact_harmed', 'new_overestimate',
                'prediction_lowered', 'prediction_raised'):
        need(c.get(key) == 0, 'Nonzero or missing comparison count: ' + key)
    for key in ('equal_absolute_error', 'official_score_equal', 'prediction_unchanged'):
        need(c.get(key) == rows, 'Comparison equality count incomplete: ' + key)
    need(c.get('score_delta_sum') == 0 and c.get('accuracy_delta') == 0, 'Score delta is not zero')
    for key in SCORE_FIELDS:
        need(candidate['score'][key] == baseline['score'][key], 'Same-output global score differs: ' + key)
    for key in ('rows', 'score_sum', 'accuracy', 'exact', 'under', 'over'):
        need(c['reference'][key] == baseline['score'][key], 'Reference score differs: ' + key)
    return c


def derived_equal_comparison(candidate_summary, baseline_summary, rows):
    """A same-file-content proof, not a fabricated invocation of reference scoring."""
    c, b = candidate_summary['runs'][0], baseline_summary['runs'][0]
    need(isinstance(candidate_summary.get('argv'), list)
         and '--reference-output' not in candidate_summary['argv'], 'SHA-only protocol argv absent or passed reference-output')
    need(candidate_summary.get('reference_output') is None and c['scoring_identity'].get('reference_output') is None
         and c['score'].get('comparison') is None, 'SHA-only protocol must not disguise executed reference comparison')
    need(c['scoring']['command'] == [candidate_summary['scorer']['path'],
                                   c['scoring_identity']['golden']['path'], c['output_identity']['path']],
         'SHA-only scoring command contains an unexpected reference or differs from bound scorer/golden/output')
    need(c['score']['rows'] == b['score']['rows'] == rows, 'Derived row count differs')
    equal_id(c['output_identity'], b['output_identity'], 'Outputs are not byte-identical; no-loss gate failed')
    equal_id(candidate_summary['scorer'], baseline_summary['scorer'], 'SHA identity proof requires the same strict scorer')
    for key in ('input', 'golden', 'scorer'):
        equal_id(c['scoring_identity'][key], b['scoring_identity'][key], 'SHA identity proof identity differs: ' + key)
    need(candidate_summary['inputs'][0]['input_format'] == baseline_summary['inputs'][0]['input_format'],
         'Input format differs from canonical W')
    for key in SCORE_FIELDS:
        need(c['score'][key] == b['score'][key], 'Identical-output strict global scores differ: ' + key)
    return dict(basis='full_output_sha256_identity', scorer_reference_comparison_executed=False,
                derivation='Same full CSV SHA256 and byte length plus identical input/golden/scorer identities and complete strict gold scoring imply the same predictions in every row. These counts are mathematically derived, not reported by a reference scorer invocation.',
                rows=rows, derived_counts=dict(improved_absolute_error=0, harmed_absolute_error=0,
                    equal_absolute_error=rows, original_exact_harmed=0, new_overestimate=0,
                    prediction_lowered=0, prediction_raised=0, prediction_unchanged=rows,
                    official_score_improved=0, official_score_harmed=0, official_score_equal=rows),
                derived_score_delta_sum=0, derived_accuracy_delta=0,
                full_output_identity=dict(bytes=c['output_identity']['bytes'], sha256=c['output_identity']['sha256']))


def estimate(r):
    f, rows = r['estimator_fields'], r['score']['rows']
    complete, init, query = r['cpu_s'], f['init_cpu_s'], f['query_cpu_s']
    need(all(math.isfinite(x) and x >= 0 for x in (complete, init, query)), 'Invalid CPU phases')
    remainder = complete-init-query
    need(remainder >= 0, 'Negative process remainder; investigate phase scopes')
    seconds = init + query*(1_000_000_000/rows) + remainder
    time_score = max(0.0, 100-seconds/18)
    subtotal = 0.8*r['score']['accuracy'] + 0.15*time_score
    return dict(actual_complete_cpu_s=complete, actual_user_s=r['user_s'], actual_system_s=r['system_s'],
                actual_wall_s=r['wall_s'], actual_init_cpu_s=init, actual_query_cpu_s=query,
                process_remainder_cpu_s=remainder, local_1b_equivalent_cpu_s=seconds,
                local_estimated_1b_time_score=time_score,
                conditional_estimated_composite_C100=subtotal+5,
                conditional_estimated_composite_C0=subtotal,
                estimated_not_observed_platform=True, five_run_consistency_verified=False)


def asset_ids(summary):
    return {name: content_id(value) for name, value in summary['assets']['files'].items()}


def retained_output(meta, spec, candidate, baseline):
    out, ref = candidate['output_identity'], baseline['output_identity']
    base_stat = meta.check_stat(ref, baseline['output_stat_after_scoring'])
    p = local(out['path'])
    if p.exists():
        need('retention_receipt' not in spec, 'Receipt says deleted but candidate output exists')
        meta.check_stat(out, candidate['output_stat_after_scoring'])
        return dict(candidate_path_retained=True, canonical_path=ref['path'], canonical_retained=True,
                    candidate_output=out, current_output_stat_matches_closed=True)
    receipt_id = spec.get('retention_receipt')
    need(receipt_id is not None, 'Candidate output absent without completed canonical retention receipt')
    receipt = meta.read(receipt_id)
    need(receipt.get('schema') == 'canonical-output-retention-v1' and receipt.get('status') == 'completed',
         'Canonical retention receipt not completed')
    equal_id(receipt['candidate_summary'], spec['candidate_summary'], 'Retention summary identity differs')
    equal_id(receipt['removed_output'], out, 'Removed output identity differs')
    equal_id(receipt['canonical_output'], ref, 'Canonical output identity differs')
    need(local(receipt['removed_output']['path']) == p and local(receipt['canonical_output']['path']) == local(ref['path']),
         'Receipt output path differs')
    need(receipt['removed_output']['stat_before'] == candidate['output_stat_after_scoring'], 'Removed historical stat differs')
    need(receipt['canonical_output']['stat'] == base_stat, 'Canonical stat differs')
    need(receipt.get('new_output_retained') is False and receipt.get('canonical_raw_retained') is True
         and receipt.get('full_sha_equal') is True and receipt.get('complete_scoring_succeeded') is True,
         'Canonical receipt proof incomplete')
    return dict(candidate_path_retained=False, canonical_path=ref['path'], canonical_retained=True,
                candidate_output=out, retention_receipt=receipt_id,
                historical_candidate_summary_unchanged=True)


def report(plan, meta):
    need(isinstance(plan.get('candidate'), str), 'Candidate label required')
    source = plan['expected_source_commit']
    need(len(source) == 40, 'Full source commit required')
    policy = meta.read(plan['local_estimation_policy'])
    need(policy.get('schema') == 'local-1b-equivalent-selection-policy-v1', 'Unknown local estimation policy')
    p = meta.read(plan['provenance'])
    need(p['status'] == 'packaging_and_compiled_source_provenance_verified', 'Package provenance not complete')
    need(p['source_commit'] == source and p['all_manifest_compiled_dependencies_exactly_match_commit'] is True
         and p['pgo_builder_matches_commit'] is True and p['plan_tools_manifest_and_binary_unchanged'] is True,
         'Source/PGO provenance incomplete')
    need(p['dependencies_count'] == len(p['dependencies']) > 0, 'Dependency count differs')
    need(p['package']['sha256'] == plan['expected_package_sha256'], 'Unexpected candidate package')
    need(p['package']['bytes'] <= 104_857_600, 'ZIP too large')
    build = meta.read(p['manifest'])
    need(build['status'] == 'complete' and build.get('pgo') is True, 'PGO build not complete')
    equal_id(dict(bytes=build['binary_bytes'], sha256=build['binary_sha256']), p['binary'], 'PGO binary differs')
    need(len({x['path'] for x in p['dependencies']}) == len(p['dependencies']), 'Duplicate source dependency')
    need({x['path']: x['manifest_sha256'] for x in p['dependencies']} == build['dependencies'],
         'PGO/source dependency lists differ')
    need(all(x['exact'] is True and x['manifest_sha256'] == x['commit_sha256'] for x in p['dependencies']),
         'Source snapshot dependency mismatch')
    extraction = meta.read(p['extraction_evidence'])
    need(extraction['status'] == 'passed' and extraction['binary_sha256'] == p['binary']['sha256'], 'Extraction/binary differs')
    equal_id(extraction['zip'], p['package'], 'Extracted package differs')
    for flag in ('safe_paths_verified', 'symlinks_absent', 'crc_verified', 'zip_limit_pass',
                 'executable_permission_verified', 'selected_payloads_match_pgo_manifest'):
        need(extraction.get(flag) is True, 'Extraction gate missing: ' + flag)
    need(extraction['zip_binary_mode'] == '0755', 'ZIP executable mode differs')
    bins = [x for x in extraction['files'] if x['name'] == 'bin/estimate']
    need(len(bins) == 1, 'Extracted executable list ambiguous')
    equal_id(bins[0], p['binary'], 'Extracted executable size/hash differs')
    expected_assets = {x['name'].removeprefix('bin/assets/'): content_id(x) for x in extraction['files']
                       if x['name'].startswith('bin/assets/')}
    need(expected_assets, 'No assets registered')
    results, errors, labels = [], [], set()
    for spec in plan['datasets']:
        name = spec['name']
        need(name not in labels, 'Dataset specified twice')
        labels.add(name)
        try:
            rows = spec['rows']
            need(isinstance(rows, int) and rows > 0 and spec['family'] in ('U', 'C', 'M'), 'Dataset contract invalid')
            fixed = {'U100M': (100_000_000, 'U'), 'U500M': (500_000_000, 'U'),
                     'M100M': (100_000_000, 'M'), 'C1B': (1_000_000_000, 'C')}
            if name in fixed:
                need((rows, spec['family']) == fixed[name], 'Named full dataset rows/family differs')
            candidate = meta.read(spec['candidate_summary'])
            baseline = meta.read(spec['baseline_summary'])
            cr, br = single_run(candidate, rows), single_run(baseline, rows)
            need(baseline['package']['sha256'] == W_PACKAGE and baseline['binary']['sha256'] == W_BINARY,
                 'Baseline must be frozen canonical W; not the initial package')
            equal_id(candidate['package'], p['package'], 'Dataset belongs to another ZIP')
            equal_id(candidate['binary'], p['binary'], 'Dataset belongs to another binary')
            need(asset_ids(candidate) == expected_assets == asset_ids(baseline), 'Asset identity differs')
            need(candidate['assets']['tree_sha256'] == baseline['assets']['tree_sha256'], 'Asset tree differs')
            basis = spec.get('comparison_basis', plan.get('comparison_basis', 'scorer_reference'))
            need(basis in ('scorer_reference', 'full_output_sha256_identity'), 'Unknown comparison basis')
            if basis == 'scorer_reference':
                comparison = exact_comparison(cr, br, rows)
                equal_id(candidate['reference_output'], cr['scoring_identity']['reference_output'],
                         'Summary/scorer reference identities differ')
            else:
                comparison = derived_equal_comparison(candidate, baseline, rows)
            need(candidate.get('reuse_identical_score') is False, 'Reference score reuse is forbidden')
            for key in ('input', 'golden') + (('reference_output',) if basis == 'scorer_reference' else ()):
                ident = cr['scoring_identity'][key]
                meta.check_stat(ident, ident['stat'])
            retention = retained_output(meta, spec, cr, br)
            if spec['family'] == 'U':
                need(cr['score']['accuracy'] > 99.3, 'Uniform accuracy does not strictly exceed99.3')
                need(candidate['inputs'][0]['input_format'] == 'request_two_columns', 'Uniform native input must be two-column request')
            a, b = estimate(cr), estimate(br)
            results.append(dict(name=name, family=spec['family'], input_rows_counted_once=rows,
                                executions=1, candidate_summary=spec['candidate_summary'], baseline_summary=spec['baseline_summary'],
                                accuracy=cr['score']['accuracy'], same_full_output_sha256=cr['output_identity']['sha256'],
                                comparison_basis=basis, scorer_reference_comparison_executed=basis == 'scorer_reference',
                                strict_reference_comparison=comparison if basis == 'scorer_reference' else None,
                                derived_comparison=comparison if basis == 'full_output_sha256_identity' else None,
                                retention=retention,
                                candidate_local=a, canonical_W_local=b,
                                observed_cpu_difference_s=a['actual_complete_cpu_s']-b['actual_complete_cpu_s'],
                                observed_cpu_ratio_vs_W=a['actual_complete_cpu_s']/b['actual_complete_cpu_s'],
                                peak_rss_bytes=cr['peak_rss_bytes'], sampled_threads=cr['sampled_max_threads'],
                                started_utc=cr['started_utc'], baseline_started_utc=br['started_utc'],
                                input_format=candidate['inputs'][0]['input_format'], platform_identity=candidate['platform'],
                                timing_caution='Historical different-time single observations; not controlled paired speedup or repeated stability. C/M distributions and three-column timing do not represent uniform request performance.'))
        except (ValueError, KeyError, FileNotFoundError, TypeError) as error:
            errors.append(dict(dataset=name, error=str(error)))
    required = {'U500M', 'M100M', 'C1B'}
    need(set(plan.get('full_suite_required', required)) == required, 'Cannot weaken complete-suite requirements')
    passed = {x['name'] for x in results}
    complete = required <= passed and not errors
    status = 'local_full_suite_gates_passed' if complete else ('draft' if errors else 'local_screen_passed_full_suite_incomplete')
    uniform = [x for x in results if x['family'] == 'U']
    selection = ('not_assessed' if not uniform or errors else
                 ('observed_uniform_CPU_lower_candidate_for_further_review'
                  if all(x['observed_cpu_difference_s'] < 0 for x in uniform)
                  else 'not_promoted_by_observed_uniform_CPU'))
    return dict(schema='local-same-output-candidate-report-v1', created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                status=status, candidate=plan['candidate'], same_package_full_suite_complete=complete,
                observed_local_selection=selection, selection_is_single_observation_not_causal_speed_proof=True,
                candidate_decision=('rejected_performance' if selection == 'not_promoted_by_observed_uniform_CPU'
                                    else 'pending_full_suite_or_promotion_review'),
                required_full_suite=sorted(required), missing_full_suite=sorted(required-passed), errors=errors,
                provenance=plan['provenance'], source_commit=source, package=p['package'], binary=p['binary'],
                pgo_manifest=p['manifest'], extraction=p['extraction_evidence'], assets_count=len(expected_assets),
                asset_identities={k: dict(bytes=v[0], sha256=v[1]) for k, v in expected_assets.items()},
                datasets=results, comparison_baseline='Canonical W immediate predecessor; initial ring-corner12stream baseline is a separate analysis.',
                local_estimation_policy_evidence=plan['local_estimation_policy'],
                local_estimation_policy='init+query*1e9/N+(complete-init-query); time=max(0,100-T/18). Conditional composite assumes C=100; C=0 endpoint is also shown. Single-run exposed datasets, not measured new uniform1B or platform scores.',
                row_counting='Each dataset counted once. U100M overlaps U500M and is not added to it; C/M are separate distributions, not independent uniform validation.',
                platform_time_score=None, platform_composite_score=None, platform_target_96_verified=False,
                overall_original_goal_complete=False, payload_hashes_recomputed=False,
                evidence_boundary='Metadata digests and surviving payload stats checked. Full CSV/ZIP/binary/assets hashes are inherited from closed evaluator/package proofs; no model, scoring, or rebuild execution.')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--plan', required=True)
    ap.add_argument('--out-dir', required=True)
    ap.add_argument('--draft', action='store_true', help='Allow incomplete/error dataset evidence; never marks it accepted')
    args = ap.parse_args()
    pp, out = local(args.plan), local(args.out_dir)
    need(not out.exists() and out.is_relative_to(ROOT/'build'), 'Fresh build output directory required')
    need(pp.suffix == '.json' and pp.stat().st_size < 1_000_000, 'Small JSON plan required')
    raw = pp.read_bytes()
    identity = dict(path=pp.relative_to(ROOT).as_posix(), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
    meta = Metadata()
    plan = meta.read(identity)
    result = report(plan, meta)
    need(args.draft or not result['errors'], 'Evidence errors; use --draft only to document incomplete evidence')
    result['plan'] = identity
    result['tool_sha256'] = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    meta.close()
    lines = [f"# {result['candidate']}: {result['status']}", '',
             'Comparison is against canonical W, not the original submitted baseline. All runs are single observations.', '',
             '| Dataset | Rows | Accuracy | Actual CPU s | Local1B-equivalent s | Estimated time | Conditional total C=100 | RSS B |',
             '|---|---:|---:|---:|---:|---:|---:|---:|']
    for d in result['datasets']:
        t = d['candidate_local']
        lines.append(f"| {d['name']} | {d['input_rows_counted_once']} | {d['accuracy']:.10f} | {t['actual_complete_cpu_s']:.6f} | {t['local_1b_equivalent_cpu_s']:.6f} | {t['local_estimated_1b_time_score']:.6f} | {t['conditional_estimated_composite_C100']:.6f} | {d['peak_rss_bytes']} |")
    lines += ['', result['local_estimation_policy'], '', result['row_counting'], '',
              'All accepted entries have complete strict gold scoring and full output SHA parity with W. Comparison counts are either separately executed reference-scoring results or explicitly labeled mathematical consequences of identical full CSVs and input/gold/scorer identities. See comparison_basis in JSON; derived counters are never claimed as scorer-executed. Deleted candidate duplicates use a separately bound retained canonical W file.', '',
              'Platform time/composite remain unverified. Local estimates are extrapolations, not actual platform scores. The original goal is not declared complete.', '',
              f"ZIP: {result['package']['path']} ({result['package']['bytes']} bytes); SHA256 {result['package']['sha256']}",
              f"Source: {result['source_commit']}", f"Missing full suite: {', '.join(result['missing_full_suite']) or 'none'}"]
    if result['errors']:
        lines += ['', 'Evidence errors:', *[f"- {x['dataset']}: {x['error']}" for x in result['errors']]]
    out.mkdir(parents=True)
    (out/'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False)+'\n', encoding='utf-8')
    (out/'README.md').write_text('\n'.join(lines)+'\n', encoding='utf-8')
    print(json.dumps(dict(status=result['status'], out_dir=str(out), errors=result['errors'])))


if __name__ == '__main__':
    main()
