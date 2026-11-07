"""Bind completed local release evidence; never infer full1B or platform success.

Reads small evidence files and hashes the selected ZIP. It does not rerun the
estimator, scorer, data hashes, asset hashes, or any benchmark. Missing, running,
inconsistent or failed evidence is rejected before creating an output directory.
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

ROOT = Path(__file__).resolve().parents[1]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def local(value):
    value = str(value).replace('\\', '/')
    for prefix in ('/mnt/d/project/RD_EDA_minimal/', 'D:/project/RD_EDA_minimal/'):
        if value.lower().startswith(prefix.lower()):
            value = value[len(prefix):]
            break
    path = Path(value)
    path = (path if path.is_absolute() else ROOT / path).resolve()
    require(path.is_relative_to(ROOT), 'Path escapes minimal workspace: ' + str(path))
    return path


def identity(path):
    path = local(path)
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    return dict(path=path.relative_to(ROOT).as_posix(), bytes=path.stat().st_size, sha256=digest)


def read(path):
    path = local(path)
    return json.loads(path.read_text(encoding='utf-8-sig'))


def valid_sha(value):
    require(isinstance(value, str) and re.fullmatch('[0-9a-f]{64}', value), 'Invalid SHA256')
    return value


def asset_map(summary):
    assets = summary['assets']
    result = {name: [value['bytes'], valid_sha(value['sha256'])] for name, value in assets['files'].items()}
    require(bool(result) and all(v[0] > 0 for v in result.values()), 'Empty/invalid assets')
    digest = hashlib.sha256(json.dumps(result, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    require(digest == assets['tree_sha256'], 'Asset tree SHA does not match its file identities')
    return result


def query_identity(info):
    return (str(local(info['path'])), info['bytes'], valid_sha(info['sha256']),
            str(local(info['golden']['path'])), info['golden']['bytes'], valid_sha(info['golden']['sha256']))


def validate_summary(summary, rows, repeats, native):
    require(summary.get('status') == 'passed_local_checks', 'Summary is missing, running or failed')
    require(summary.get('artifacts_unchanged') is True and summary.get('inputs_and_goldens_unchanged') is True,
            'Final artifact/input/golden identity checks are absent or failed')
    require(len(summary['inputs']) == 1 and len(summary['runs']) == repeats, 'Unexpected inputs/repetitions')
    require(summary['input_rows_per_repeat'] == rows, 'Per-repeat rows mismatch')
    require(summary['inputs'][0]['input_format'] == 'request_two_columns', 'Expected real two-column request')
    valid_sha(summary['binary']['sha256']); valid_sha(summary['scorer']['sha256']); asset_map(summary)
    request = query_identity(summary['inputs'][0])
    outputs = set()
    for index, run in enumerate(summary['runs']):
        require(run.get('failure') is None and run.get('returncode') == 0, 'Failed estimator run')
        require(run['repeat'] == index + 1 and query_identity(run['input']) == request, 'Repeat/input mismatch')
        require(0 < run['peak_rss_bytes'] <= 2_000_000_000 and 0 < run['rss_limit_bytes'] <= 2_000_000_000,
                'RSS gate failed or configured above 2GB')
        require(run['sampled_max_threads'] == 1 and run['sampled_max_direct_children'] == 0,
                'Thread/child-process gate failed')
        require(run['score']['rows'] == rows, 'Scored rows mismatch')
        total = run['score']['score_sum']; accuracy = run['score']['accuracy']
        require(math.isfinite(total) and 0 <= total <= rows and
                math.isfinite(accuracy) and abs(100 * total / rows - accuracy) < 1e-8, 'Invalid score sum/accuracy')
        require(math.isfinite(run['cpu_s']) and run['cpu_s'] > 0 and
                math.isfinite(run['wall_s']) and run['wall_s'] > 0, 'Missing complete process timing')
        outputs.add(valid_sha(run['output_identity']['sha256']))
        scored = run['scoring']
        if scored.get('executed') is True:
            require(scored['returncode'] == 0, 'Strict scorer failed')
        else:
            first = summary['runs'][0]
            require(index > 0 and scored.get('method') == 'identical_output_sha256_reuse' and
                    first['scoring'].get('executed') is True and first['scoring']['returncode'] == 0,
                    'Score reuse lacks a prior strict successful score')
            require(run['score_reused_from'] == first['record_path'] and run['score'] == first['score'] and
                    run['scoring_identity'] == first['scoring_identity'] and
                    run['score_reuse_basis']['identity'] == run['scoring_identity'], 'Unbound reused score')
            require(run['output_identity']['sha256'] == first['output_identity']['sha256'], 'Reused score output differs')
        if native:
            require(summary.get('native_invocation') is True and run.get('native_invocation') is True,
                    'Native invocation evidence required')
            command = run['command'][3:] if run['command'][:1] == ['taskset'] else run['command']
            require(command == [summary['binary']['path'], '-in', run['input']['path'], '-out', run['output']],
                    'Native estimator arguments are not exactly -in/-out')
            require(local(summary['assets']['path']) == local(summary['binary']['path']).parent / 'assets',
                    'Native assets are not adjacent to binary')
    require(len(outputs) == 1, 'Repeated output SHA mismatch')
    if repeats >= 5:
        require(summary.get('consistency_five_runs_verified') is True, 'Five-run consistency not verified')
    return dict(rows_counted_once=rows, repeats=repeats, output_sha256=next(iter(outputs)),
                score_sum_counted_once=summary['runs'][0]['score']['score_sum'],
                accuracy=summary['runs'][0]['score']['accuracy'],
                peak_rss_bytes=max(r['peak_rss_bytes'] for r in summary['runs']),
                sampled_max_threads=max(r['sampled_max_threads'] for r in summary['runs']),
                mean_cpu_s=math.fsum(r['cpu_s'] for r in summary['runs']) / repeats,
                mean_wall_s=math.fsum(r['wall_s'] for r in summary['runs']) / repeats,
                native_invocation=summary.get('native_invocation') is True,
                strict_scorer_executions=sum(r['scoring'].get('executed') is True for r in summary['runs']))


def bind_lineage(summary, concat, stripped, rows):
    info = summary['inputs'][0]; golden = info['golden']
    require(concat['rows'] == stripped['rows'] == rows and
            concat['sha256'] == stripped['golden_sha256'] == golden['sha256'] and
            concat['bytes'] == stripped['golden_bytes'] == golden['bytes'] and
            local(concat['path']) == local(stripped['golden']) == local(golden['path']), 'Golden/concat identity mismatch')
    require(stripped['request_sha256'] == info['sha256'] and stripped['request_bytes'] == info['bytes'] and
            local(stripped['request']) == local(info['path']), 'Request stripping identity mismatch')
    require(stripped.get('query_fields_and_order_preserved') is True and
            stripped.get('independent_new_dataset') is False, 'Unverified label-stripping lineage')
    sources = concat['inputs']
    require(sum(x['rows'] for x in sources) == rows and all(x['rows'] > 0 for x in sources), 'Concat source row mismatch')
    paths = {str(local(x['path'])) for x in sources}; hashes = {valid_sha(x['sha256']) for x in sources}
    require(len(paths) == len(hashes) == len(sources), 'Repeated source shard in concat manifest')
    return paths, hashes


def bind_package(summary, package, reference, require_direct):
    require(summary['binary']['sha256'] == reference['binary']['sha256'] and
            summary['binary']['bytes'] == reference['binary']['bytes'], 'Binary differs across evidence')
    require(asset_map(summary) == asset_map(reference), 'Assets differ across evidence')
    require(summary['scorer']['sha256'] == reference['scorer']['sha256'], 'Scorer differs across evidence')
    recorded = summary.get('package')
    require(not require_direct or recorded is not None, 'Native summary lacks direct package binding')
    if recorded:
        require(recorded['sha256'] == package['sha256'] and recorded['bytes'] == package['bytes'] and
                recorded.get('all_payload_hashes_match_selected_binary_and_assets') is True and
                recorded.get('zip_limit_pass') is True, 'Direct package binding failed')
    return dict(package_sha256=package['sha256'], package_in_original_summary=recorded is not None,
                binding='direct_package_payload_verification' if recorded else 'same_binary_and_asset_hashes_as_native_package_verified_run')


def create_report(args):
    out = local(args.out_dir)
    require(not out.exists(), 'Output directory exists; refusing to overwrite evidence')
    # Read completed summaries before hashing even the ZIP; never poll for completion.
    paths = {'five100m': args.five_summary, 'native1m': args.native_summary, 'confirm200m': args.confirm_summary}
    summaries = {name: read(path) for name, path in paths.items()}
    checks = {name: validate_summary(summaries[name], rows, repeats, native)
              for name, rows, repeats, native in [('five100m', 100_000_000, 5, False),
                  ('native1m', 1_000_000, 1, True), ('confirm200m', 200_000_000, 1, True)]}
    for name, summary in summaries.items():
        for run in summary['runs']:
            require(read(run['record_path']) == run, 'Run JSON differs from summary: ' + name)
            if 'score_reused_from' in run:
                require(identity(run['score_reused_from'])['sha256'] ==
                        run['score_reuse_basis']['first_full_score_record']['sha256'], 'First strict score record hash changed')
    package = identity(args.package)
    require(package['bytes'] <= 104_857_600, 'ZIP exceeds 100 MiB (104,857,600 bytes)')
    reference = summaries['native1m']
    bindings = {name: bind_package(summary, package, reference, name != 'five100m') for name, summary in summaries.items()}
    with zipfile.ZipFile(local(args.package)) as archive:
        names = archive.namelist(); expected = {'bin/estimate'} | {'bin/assets/' + n for n in asset_map(reference)}
        require(len(names) == len(set(names)) and set(names) == expected, 'ZIP payload structure mismatch')
        require(archive.getinfo('bin/estimate').external_attr >> 16 & 0o111, 'ZIP estimator is not executable')
    extracted = read(args.extraction_evidence)
    require(extracted['zip_sha256'] == package['sha256'] and extracted['zip_bytes'] == package['bytes'] and
            extracted.get('safe_paths_verified') is True and extracted.get('crc_checked_during_extraction') is True and
            extracted.get('zip_permission_bits_verified') is True and
            extracted.get('all_payload_hashes_match_selected_binary_and_runtime_assets') is True,
            'Safe extraction/CRC/payload evidence does not bind this ZIP')
    provenance = read(args.source_provenance)
    require(provenance['binary']['sha256'] == reference['binary']['sha256'] and
            provenance.get('all_dependency_content_recoverable_from_matched_commit') is True and
            not provenance['matched_commit']['unmatched'], 'Source provenance does not bind this binary')
    require(all(p['matches_manifest'] for p in provenance['profiles']) and provenance['profile_names_match_manifest'],
            'PGO profile identity failed')
    lineage = {}
    source_sets = []
    for name, concat_path, stripped_path, rows in [('five100m', args.five_lineage, args.five_request_metadata, 100_000_000),
            ('confirm200m', args.confirm_lineage, args.confirm_request_metadata, 200_000_000)]:
        concat, stripped = read(concat_path), read(stripped_path)
        source_sets.append(bind_lineage(summaries[name], concat, stripped, rows))
        lineage[name] = dict(concat=identity(concat_path), request_transform=identity(stripped_path),
                             sources=concat['inputs'], role=concat.get('role'))
    require(not source_sets[0][0] & source_sets[1][0] and not source_sets[0][1] & source_sets[1][1],
            '100M and 200M source shards overlap')
    state_path = local(args.campaign_state); state_bytes = state_path.read_bytes(); state = json.loads(state_bytes)
    registration = state['confirmation_registration']
    require(registration['binary_sha256'] == reference['binary']['sha256'] and registration['rows_expected'] == 200_000_000,
            'Confirmation registration does not bind frozen binary/rows')
    registered = datetime.datetime.fromisoformat(registration['registered_at_beijing'])
    started = datetime.datetime.fromisoformat(summaries['confirm200m']['started_utc'])
    require(registered.tzinfo is not None and started.tzinfo is not None and registered <= started,
            'Confirmation registration was not before this estimator evaluation')
    rows = checks['five100m']['rows_counted_once'] + checks['confirm200m']['rows_counted_once']
    total = math.fsum(checks[n]['score_sum_counted_once'] for n in ('five100m', 'confirm200m'))
    accuracy = 100 * total / rows
    report = dict(schema=1,created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
        status='local_gates_passed' if accuracy > args.accuracy_min else 'local_accuracy_gate_failed',
        package=package,upload_path_windows='D:/project/RD_EDA_minimal/' + package['path'],
        binary=reference['binary'],assets_tree_sha256=reference['assets']['tree_sha256'],
        package_bindings=bindings,source_provenance=identity(args.source_provenance),
        source_commit=provenance['matched_commit']['commit'],
        summaries={name: dict(evidence=identity(paths[name]), **checks[name]) for name in paths},
        observed_rows=dict(input_rows_counted_once=rows,score_sum=total,accuracy=accuracy,
            screen_rows=100_000_000,confirmation_rows=200_000_000,
            five_screen_executions_count_as=100_000_000,smoke_rows_added_to_coverage=0,
            source_shard_partitions_disjoint=True,query_uniqueness_verified=False,historical_generation_independence_verified=False),
        gates=dict(zip_bytes=package['bytes'],zip_limit_bytes=104_857_600,
            peak_rss_bytes=max(v['peak_rss_bytes'] for v in checks.values()),rss_limit_bytes=2_000_000_000,
            sampled_max_threads=max(v['sampled_max_threads'] for v in checks.values()),threads_limit=1,
            five_identical_100m_outputs=True,observed_accuracy_strictly_greater_than=args.accuracy_min,
            observed_accuracy_pass=accuracy > args.accuracy_min),
        data_lineage=lineage,confirmation_registration=registration,
        campaign_state_snapshot=dict(path='campaign-state.snapshot.json',bytes=len(state_bytes),sha256=hashlib.sha256(state_bytes).hexdigest()),
        extraction_evidence=identity(args.extraction_evidence),reporter=identity(Path(__file__)),
        full_1b_acceptance_verified=False,platform_result_evidence_provided=False,platform_time_score=None,
        limitations=[
            '300M counts different source input rows once; it is not a proof of unique queries or historically independent generation.',
            'Five 100M executions establish repeated-output consistency for that 100M input, not 500M new samples or full1B consistency.',
            'The 1M native smoke is excluded from coverage; repeated scores are not repeatedly weighted.',
            'No estimator/scorer is rerun and no multi-GB data/assets/outputs are rehashed by this report; it binds completed evaluator evidence.',
            'Confirmation preregistration is bound to this campaign record; it does not establish historical unseen status.',
            'Local CPU times remain separate observations; they are not added/extrapolated into a full1B time or platform score.',
            'No full1B or platform accuracy/time target is declared achieved.'])
    readme = f'''# DIRECT 本地证据汇总

上传包：`{report['upload_path_windows']}`

- ZIP：{package['bytes']:,} 字节；SHA256 `{package['sha256']}`。
- 源码提交：`{report['source_commit']}`；三组证据的程序与资产身份一致。
- 100M：五次输出 SHA 一致，准确度 {checks['five100m']['accuracy']:.10f}，只计 100M 行。
- 200M：原生调用确认准确度 {checks['confirm200m']['accuracy']:.10f}，计 200M 行。
- 1M：原生调用 smoke 通过，不额外计入样本覆盖。
- 合计 300M 不重复计算的输入行，准确度 {accuracy:.10f}；未证明 query 唯一或历史独立生成。
- 峰值 RSS：{report['gates']['peak_rss_bytes']:,} 字节；采样最大线程数：1；ZIP/RSS/线程门槛通过。
- 100M 五次完整本地 CPU 平均 {checks['five100m']['mean_cpu_s']:.6f} 秒，仅供本机诊断。

当前状态：`{report['status']}`。详细身份、源分片、注册记录及限制见 `acceptance.json`。

这份报告不代表完整 1B 验收，也不代表平台准确度或时间成绩达标。100M 五次不是 500M 新数据；100M 与 200M 的耗时不能拼成一次完整输入的耗时。
'''
    out.mkdir(parents=True, exist_ok=False)
    (out/'campaign-state.snapshot.json').write_bytes(state_bytes)
    (out/'acceptance.json').write_text(json.dumps(report,ensure_ascii=False,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    (out/'README.md').write_text(readme,encoding='utf-8')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    defaults = dict(five_summary='build/eval/lut-direct-request100m-five/summary.json',
        native_summary='build/eval/direct-native-u01-1m/summary.json',
        confirm_summary='build/eval/direct-native-confirm200m/summary.json',
        package='dist/candidates/ring-direct-20261104.zip',
        source_provenance='build/release-provenance/direct/provenance.json',
        extraction_evidence='build/release-smoke/direct/extraction.json',
        five_lineage='build/samples/uniform-screen100m.concat.json',
        five_request_metadata='build/samples/uniform-screen100m.request.csv.json',
        confirm_lineage='build/samples/uniform-confirm200m.concat.json',
        confirm_request_metadata='build/samples/uniform-confirm200m.request.csv.json',
        campaign_state='build/campaign/state.json',out_dir='build/release/direct-20261104')
    for name, value in defaults.items():
        parser.add_argument('--'+name.replace('_','-'),type=Path,default=Path(value))
    parser.add_argument('--accuracy-min',type=float,default=99.3)
    args = parser.parse_args()
    try:
        require(math.isfinite(args.accuracy_min) and 0 <= args.accuracy_min <= 100, 'Invalid accuracy threshold')
        report = create_report(args)
    except (ValueError,KeyError,TypeError,OSError,zipfile.BadZipFile) as error:
        print(json.dumps(dict(status='rejected',error=f'{type(error).__name__}: {error}')),file=sys.stderr)
        return 2
    print(json.dumps(dict(status=report['status'],output=str(local(args.out_dir)/'acceptance.json'),
                         rows=report['observed_rows']['input_rows_counted_once'],accuracy=report['observed_rows']['accuracy'])))
    return 0 if report['status']=='local_gates_passed' else 1


if __name__=='__main__':
    sys.exit(main())
