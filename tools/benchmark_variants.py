"""One measurement per registered binary/U100M input; inherit historical first runs.

This tool never repeats a variant, reuses a score for a new output, or deletes an
output. Historical and new measurements are not controlled paired experiments.
The frozen evaluator supplies real-output wait4 timing, RSS and strict scoring.
"""
import argparse
import copy
import datetime
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys
from types import SimpleNamespace

import evaluate as ev

ROOT = Path(__file__).resolve().parents[1]
EVALUATOR_SHA = 'b4ad2c656b492546a49dcf8110c9411a20f29d4f5263c87f30998c376566561f'
SCORER_SHA = '2c6adf28f41a52b58a5d0ea432a664450011e4a0a1f7c644c32c42f8b40c643b'
ROWS = 100_000_000
REQUEST = dict(path='build/samples/uniform-screen100m.request.csv', bytes=3_519_703_933,
               sha256='f43eda27d655796901a9108d39d6cba3d13880406825947c76b66794e643cf61')
GOLDEN = dict(path='build/samples/uniform-screen100m.csv', bytes=4_013_337_289,
              sha256='20377950745e955b46175387aece80f71afe7c10ac54ab8333856b72106e6d48')
DC_OUTPUT = dict(bytes=4_013_315_432, sha256='d51431da61f337174faf2695e3a7a7b2bb16f2cb567cda4b7f6ff7f6bc5e289b')
OUTPUT_CAP = 4_014_000_000
SPACE_RESERVE = 512 * 1024 * 1024
METRICS = ('cpu_s', 'user_s', 'system_s', 'wall_s', 'init_cpu_s', 'query_cpu_s',
           'query_user_s', 'query_system_s', 'query_cpu_ns_per_row')
UNEXPORTED = ('minor_faults', 'major_faults', 'voluntary_context_switches', 'involuntary_context_switches')


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def local(value):
    text = str(value).replace('\\', '/')
    if sys.platform == 'linux' and re.match(r'^[A-Za-z]:/', text):
        text = '/mnt/' + text[0].lower() + text[2:]
    elif sys.platform == 'win32' and re.match(r'^/mnt/[a-z]/', text):
        text = text[5].upper() + ':' + text[6:]
    path = Path(text)
    if not path.is_absolute():
        path = ROOT / path
    for p in (path, *path.parents):
        require(not p.is_symlink(), 'Symlink path refused: ' + str(p))
        if p == ROOT:
            break
    return ev.inside(path)


def digest_valid(value):
    return isinstance(value, str) and re.fullmatch('[0-9a-f]{64}', value) is not None


def validate_file_spec(spec, name):
    require(isinstance(spec, dict) and isinstance(spec.get('path'), str) and
            type(spec.get('bytes')) is int and spec['bytes'] > 0 and digest_valid(spec.get('sha256')),
            'Missing complete pre-registered identity: ' + name)


def same_content(a, b):
    return a['sha256'] == b['sha256'] and a['bytes'] == b['bytes']


def stable_identity(path):
    path = local(path)
    before = ev.output_stat(path)
    result = ev.file_identity(path)
    require(before == ev.output_stat(path), 'File changed while hashing: ' + str(path))
    return result, before


def register_file(expected, snapshots):
    validate_file_spec(expected, 'file')
    result, snapshot = stable_identity(expected['path'])
    require(same_content(result, expected), 'Pre-registered file identity differs: ' + result['path'])
    snapshots[Path(result['path'])] = dict(identity=result, stat=snapshot)
    return result


def check_stats(snapshots):
    for path, original in snapshots.items():
        require(ev.output_stat(path) == original['stat'], 'Bound file stat changed: ' + str(path))


def final_hashes(snapshots):
    check_stats(snapshots)
    for path, original in snapshots.items():
        result, snapshot = stable_identity(path)
        require(result == original['identity'] and snapshot == original['stat'], 'Bound file content changed: ' + str(path))


def validate_manifest(manifest):
    require(manifest.get('schema') == 2, 'Single-run registration requires schema=2; old repeated protocols are rejected')
    require(not any(k in manifest for k in ('phase', 'blocks', 'repeats', 'order')), 'Repeat/block declarations are not supported')
    variants = manifest.get('variants')
    require(isinstance(variants, list) and variants, 'Missing variant registrations')
    ids = [v.get('id') for v in variants]
    require(all(c in ('D', 'C', 'Q', 'L', 'P', 'R', 'FIT', 'L120-FIT') for c in ids) and len(set(ids)) == len(ids), 'Unique registered variant IDs required')
    binaries = []
    for v in variants:
        validate_file_spec(v.get('binary'), 'variant ' + v['id'] + ' binary')
        binaries.append(v['binary']['sha256'])
        assets = v.get('assets')
        require(isinstance(assets, dict) and isinstance(assets.get('path'), str) and
                digest_valid(assets.get('tree_sha256')), 'Missing asset tree identity: ' + v['id'])
        require(local(assets['path']) == local(v['binary']['path']).parent / 'assets', 'Registered release assets must be adjacent to binary')
        if v.get('package'):
            validate_file_spec(v['package'], 'variant package')
        expected = v.get('expected_output')
        if expected:
            require(type(expected.get('bytes')) is int and 0 < expected['bytes'] <= OUTPUT_CAP and
                    digest_valid(expected.get('sha256')), 'Incomplete expected output identity')
        if v['id'] in ('D', 'C'):
            require(expected is None or same_content(expected, DC_OUTPUT), 'D/C must use the registered exact U100M output')
        if v['id'] in ('P', 'R'):
            require(expected is not None and same_content(expected, DC_OUTPUT), 'P/R require explicit expected_output equal to frozen D/C U100M')
        require(v.get('mode') in ('historical', 'execute_once'), 'Explicit historical/execute_once mode required')
        if v['mode'] == 'historical':
            h = v.get('historical', {})
            for key in ('summary', 'run_record'):
                validate_file_spec(h.get(key), 'historical ' + key)
            require(digest_valid(h.get('evaluator_sha256')), 'Pin the historical evaluator identity')
        else:
            require(v['id'] != 'D', 'D/U100M already exists; register its historical first run instead of rerunning')
            require(v.get('unmeasured_confirmed') is True and 'historical' not in v,
                    'execute_once requires coordinator confirmation that this binary/input has not been measured')
    require(len(set(binaries)) == len(binaries), 'Same binary cannot be registered again under another ID')
    return tuple(ids)


def bind_variants(manifest, snapshots):
    result = {}
    for spec in manifest['variants']:
        code = spec['id']; binary = register_file(spec['binary'], snapshots)
        assets_path = local(spec['assets']['path'])
        require(assets_path.is_dir(), 'Missing adjacent assets')
        members = [p for p in sorted(assets_path.rglob('*')) if p.is_file()]
        require(len(members) == 22, 'Exactly 22 asset files are required')
        for path in members:
            info, before = stable_identity(path)
            snapshots[path] = dict(identity=info, stat=before)
        assets = ev.asset_identity(assets_path)
        require(assets['tree_sha256'] == spec['assets']['tree_sha256'], 'Asset tree differs: ' + code)
        require(all(snapshots[Path(f['path'])]['identity'] == f for f in assets['files'].values()), 'Assets changed while binding')
        context = dict(id=code, mode=spec['mode'], binary=binary, assets=assets,
                       expected_output=DC_OUTPUT if code in ('D', 'C') else spec.get('expected_output'))
        if spec.get('package'):
            package = register_file(spec['package'], snapshots)
            context['package'] = ev.package_identity(Path(package['path']), binary, assets)
        result[code] = context
    require(len({c['assets']['tree_sha256'] for c in result.values()}) == 1, 'All variants must use the same frozen 22 assets')
    return result


def variant_binding(context):
    return dict(id=context['id'], binary={k:context['binary'][k] for k in ('bytes', 'sha256')},
                assets_tree_sha256=context['assets']['tree_sha256'],
                package={k:context['package'][k] for k in ('bytes', 'sha256')} if context.get('package') else None)


def ensure_output(record, context, rows, require_native):
    require(not record.get('failure') and record.get('returncode') == 0, 'Estimator/scorer failed: ' + str(record.get('failure')))
    require(not require_native or record.get('native_invocation') is True, 'New runs must use native invocation')
    require(record['score']['rows'] == rows and record['score'].get('all_query_fields_match') is True,
            'Missing complete strict scoring')
    require(record['sampled_max_threads'] == 1 and record['sampled_max_direct_children'] == 0 and
            0 < record['peak_rss_bytes'] <= ev.RSS_LIMIT, 'Resource observations failed')
    require(record['output_identity']['bytes'] <= OUTPUT_CAP, 'Output exceeds reserved disk bound')
    if context.get('expected_output'):
        require(same_content(record['output_identity'], context['expected_output']), 'Pre-registered output SHA/bytes mismatch')
    require(record['scoring']['executed'] is True and record['scoring']['returncode'] == 0 and
            'score_reused_from' not in record, 'The selected single run requires its own complete strict score')
    require(record.get('repeat') == 1, 'Only the original first run is selectable; later/faster repetitions are forbidden')


def measured_times(record):
    fields = record.get('estimator_fields', {})
    result = {name: record.get(name) for name in METRICS[:4]}
    for name in ('init_cpu_s', 'query_cpu_s'):
        result[name] = fields.get(name)
    text = local(record['log']).read_text(errors='replace')
    for name in ('query_user_s', 'query_system_s'):
        matches = re.findall(r'(?:^|\s)' + name + r'(?:=|\s+)([0-9.eE+-]+)', text)
        result[name] = float(matches[-1]) if matches else None
    result['query_cpu_ns_per_row'] = result['query_cpu_s'] * 1e9 / record['score']['rows'] if result['query_cpu_s'] is not None else None
    require(all(result[name] is not None for name in METRICS[:4]) and result['cpu_s'] > 0 and result['wall_s'] > 0,
            'Missing complete wait4 CPU/user/system/wall timing')
    require(abs(result['cpu_s'] - result['user_s'] - result['system_s']) < 1e-8, 'CPU must equal wait4 user plus system')
    require(all(x is None or (math.isfinite(x) and x >= 0) for x in result.values()), 'Invalid timing values')
    return result


def validate_historical(summary, record, context, evaluator_sha, rows=ROWS):
    if summary.get('schema') == 2 and summary.get('status') == 'passed_local_single_measurement_checks':
        require(summary.get('artifacts_and_inputs_unchanged') is True, 'Historical single-run hash closure incomplete')
        original_context = summary['variants'][context['id']]
        measured = [r for r in summary['runs'] if r.get('variant_id') == context['id']]
        require(len(measured) == 1 and measured[0].get('evidence_origin') == 'new_single_run',
                'Inherit the original execution summary, not an import of an import')
        require(measured[0]['variant_binding'] == variant_binding(original_context), 'Historical single-run variant binding differs')
        platform = measured[0]['measurement_platform']
    else:
        require(summary.get('status') == 'passed_local_checks' and summary.get('artifacts_unchanged') is True and
                summary.get('inputs_unchanged') is True and summary.get('inputs_and_goldens_unchanged') is True,
                'Historical summary needs completed input/artifact hash closure')
        original_context = summary
        measured = summary['runs']
        platform = summary['platform']
    require(summary['evaluator']['sha256'] == evaluator_sha, 'Historical evaluator identity mismatch')
    require(same_content(original_context['binary'], context['binary']) and
            original_context['assets']['tree_sha256'] == context['assets']['tree_sha256'], 'Historical binary/assets differ')
    require(summary['scorer']['sha256'] == SCORER_SHA, 'Historical scorer differs')
    matches = [r for r in measured if same_content(r['input'], REQUEST) and same_content(r['input']['golden'], GOLDEN)]
    require(matches and matches[0] == record, 'Must inherit the complete original first matching run, not a later/fastest repetition')
    ensure_output(record, context, rows, False)
    identity = record['scoring_identity']
    for name, expected in (('input', REQUEST), ('golden', GOLDEN), ('output', record['output_identity'])):
        require(same_content(identity[name], expected), 'Historical scoring identity mismatch: ' + name)
    require(same_content(identity['scorer'], summary['scorer']) and 'reference_output' not in identity,
            'Historical scorer/reference mode differs')
    require(record.get('output_retained') is True and record.get('output_created_by_this_run') is True,
            'Historical first output must still be retained')
    cmd = record['command']; require(cmd[:3] == ['taskset', '-c', '2'], 'Historical CPU affinity must be 2')
    expected = [original_context['binary']['path']]
    if not record.get('native_invocation'):
        expected += ['--graph', original_context['assets']['path'], '--model', original_context['assets']['path']]
    expected += ['-in', record['input']['path'], '-out', record['output']]
    require(cmd[3:] == expected, 'Historical command does not match bound binary/assets and real input/output')
    require(record['scoring']['command'] == [summary['scorer']['path'], record['input']['golden']['path'], record['output']],
            'Historical strict score command mismatch')
    require('wait4' in platform['timing_source'], 'Historical CPU source must be complete wait4 lifetime')


def load_historical(spec, context, snapshots, stat_only):
    h = spec['historical']; bound = {}
    for name in ('summary', 'run_record'):
        bound[name] = register_file(h[name], snapshots)
    summary = json.loads(Path(bound['summary']['path']).read_text(encoding='utf-8-sig'))
    original = json.loads(Path(bound['run_record']['path']).read_text(encoding='utf-8-sig'))
    require(local(original['record_path']) == local(h['run_record']['path']), 'Historical record path mismatch')
    validate_historical(summary, original, context, h['evaluator_sha256'])
    output = local(original['output'])
    require(ev.output_stat(output) == original['output_stat_after_scoring'], 'Retained historical output stat changed; no rerun is authorized')
    stat_only[output] = original['output_stat_after_scoring']
    log, log_stat = stable_identity(original['log']); snapshots[Path(log['path'])] = dict(identity=log, stat=log_stat)
    result = copy.deepcopy(original)
    result.update(variant_id=spec['id'], variant_binding=variant_binding(context), evidence_origin='historical_first_run',
                  imported_utc=ev.stamp(), historical_sources=bound, historical_evaluator=summary['evaluator'],
                  measurement_platform=original.get('measurement_platform',summary['platform']), log_identity=log,
                  historical_original_run_count=len(summary['runs']), historical_repeats_used=1,
                  package_lineage='Current registered ZIP payload matches historical binary/assets; this does not change its historical invocation.',
                  output_validation='Original full SHA and completed summary closure; current retained-output stat unchanged. CSV not rehashed/rescored.')
    result['timing'] = measured_times(result)
    return result


def find_existing_measurements(binary_sha, input_sha, roots, exclude):
    """Read small evidence summaries only; never read estimator outputs here."""
    matches = []
    for root in roots:
        if not root.exists():
            continue
        for path in sorted(root.rglob('summary.json')):
            if path.is_relative_to(exclude):
                continue
            require(path.stat().st_size <= 64 * 1024 * 1024, 'Evidence summary too large for safe inventory: ' + str(path))
            try:
                data = json.loads(path.read_text(encoding='utf-8-sig'))
            except (ValueError, UnicodeError):
                raise ValueError('Unreadable evidence summary; resolve it before measuring: ' + str(path))
            for r in data.get('runs', []):
                bound = r.get('variant_binding', {}).get('binary', data.get('binary', {}))
                if bound.get('sha256') == binary_sha and r.get('input', {}).get('sha256') == input_sha:
                    matches.append(dict(summary=str(path), record=r.get('record_path'), status=data.get('status'),
                                        started_utc=r.get('started_utc'), failure=r.get('failure')))
    return matches


def summarize(runs, contexts, rows=ROWS):
    accepted = [r for r in runs if not r.get('failure') and 'timing' in r]
    require(len({r['variant_id'] for r in accepted}) == len(accepted), 'Duplicate measurements must not enter single-run statistics')
    variants = {}
    for code, context in contexts.items():
        r = next((x for x in accepted if x['variant_id'] == code), None)
        variants[code] = dict(planned_measurements=1, accepted_measurements=int(r is not None), mode=context['mode'],
            new_estimator_invocations=sum(x['variant_id'] == code and x['evidence_origin'] == 'new_single_run' for x in runs),
            rows_counted_once=rows if r else 0, accuracy=r['score']['accuracy'] if r else None,
            timing=r['timing'] if r else None, peak_rss_bytes=r['peak_rss_bytes'] if r else None,
            sampled_max_threads=r['sampled_max_threads'] if r else None,
            evidence_origin=r['evidence_origin'] if r else None, native_invocation=r['native_invocation'] if r else None,
            started_utc=r['started_utc'] if r else None, measurement_platform=r['measurement_platform'] if r else None,
            sample_variance=None, repeat_consistency_verified=False, consistency_score=None,
            platform_time_score=None, composite_score=None)
    comparisons = {}
    for i, a in enumerate(accepted):
        for b in accepted[i+1:]:
            comparisons[b['variant_id'] + '_versus_' + a['variant_id']] = dict(
                control=a['variant_id'], candidate=b['variant_id'], controlled_paired_comparison=False,
                start_time_gap_seconds=(datetime.datetime.fromisoformat(b['started_utc']) - datetime.datetime.fromisoformat(a['started_utc'])).total_seconds(),
                same_platform_identity=a['measurement_platform'] == b['measurement_platform'],
                same_invocation_mode=a['native_invocation'] == b['native_invocation'],
                cpu_difference_s=b['timing']['cpu_s']-a['timing']['cpu_s'],
                observed_cpu_ratio_control_over_candidate=a['timing']['cpu_s']/b['timing']['cpu_s'],
                limitation='One observation each, potentially different times/cache/load and invocation modes; no variance estimate or controlled causal speedup claim.')
    return dict(variants=variants,observed_comparisons=comparisons,input_rows_counted_once=rows if accepted else 0,
        new_execution_rows=sum(r['score']['rows'] for r in accepted if r['evidence_origin']=='new_single_run'),
        inherited_measurement_rows=sum(r['score']['rows'] for r in accepted if r['evidence_origin']=='historical_first_run'),
        unique_query_count_verified=False, repeated_consistency_verified=False, sample_variance=None,
        platform_time_score=None, composite_score=None,
        timing_scope='Actual local U100M single measurements; historical data are inherited without new inference. No time-score conversion or 1B extrapolation.',
        platform_100m_screening=dict(user_target_seconds_approx=12,observed_platform_seconds=None,target_pass=None,local_gate=False))


def space_check(directory, slots):
    free = shutil.disk_usage(directory).free; required = slots * OUTPUT_CAP + SPACE_RESERVE
    require(free >= required, f'Insufficient actual free disk: {free} bytes; need {required}')
    return dict(free_bytes=free,required_free_bytes=required,new_output_slots=slots,
                per_output_cap_bytes=OUTPUT_CAP,safety_reserve_bytes=SPACE_RESERVE)


def active_workspace_work():
    blockers=[]
    names={'estimate','equivalence','fit-lut-support','fit_lut_support.py','evaluate.py','run_q64_full.py','strip_labels','build_pgo.py'}
    for path in Path('/proc').iterdir():
        if not path.name.isdigit() or int(path.name)==os.getpid():
            continue
        try:
            state = (path/'status').read_text()
            # The coordinator may SIGSTOP a complete verified fitting job for
            # this window. Stopped tasks consume no CPU/I/O; a running child is
            # checked separately and still blocks the measurement.
            if re.search(r'^State:\s+[Tt]\b', state, re.M):
                continue
            words=[x.decode(errors='replace') for x in (path/'cmdline').read_bytes().split(b'\0') if x]
            if any(str(ROOT) in x and Path(x).name in names for x in words):
                blockers.append(dict(pid=int(path.name),command=words))
        except (OSError,ProcessLookupError):
            pass
    return blockers


def write_readme(out,evidence):
    lines=['# U100M single measurements','', 'Status: '+evidence['status']+'.','',
        'Each binary/input contributes only its first measurement. Existing evidence is inherited without rerunning.',
        'There is no repeated-run consistency proof, variance estimate, controlled paired comparison, or platform time score.','',
        '| Variant | Origin | Native | Accuracy | CPU s | Wall s | RSS bytes |',
        '| --- | --- | --- | ---: | ---: | ---: | ---: |']
    for code,v in evidence.get('statistics',{}).get('variants',{}).items():
        if v['accepted_measurements']:
            lines.append(f"| {code} | {v['evidence_origin']} | {v['native_invocation']} | {v['accuracy']:.10f} | {v['timing']['cpu_s']:.6f} | {v['timing']['wall_s']:.6f} | {v['peak_rss_bytes']} |")
    lines += ['', 'The same 100M rows count once. Historical repeated runs beyond the original first are excluded; no fastest-run selection.',
              'New runs use the native CLI and real CSV output. Every output is retained; no deletion or score reuse is implemented.',
              'Cross-time ratios are observations only. Cache state, load and invocation differences prevent a controlled speedup claim.',
              'Platform time score is unknown. The user\'s approximate 12-second platform100M screening reference is not a local gate.',
              'No U100M-to-1B time-score conversion. Fault/context counters are unavailable from the frozen runner.']
    if evidence.get('error'):
        lines += ['', 'Error: '+evidence['error']]
    (out/'README.md').write_text('\n'.join(lines)+'\n',encoding='utf-8')


def benchmark(args):
    require(args.exclusive_window_confirmed,'Coordinator must release the timing window before execution')
    require(sys.platform=='linux' and 2 in os.sched_getaffinity(0),'Linux/WSL CPU2 must be available')
    require(0<args.timeout<=86400 and .001<=args.sample_interval<=.1,'Invalid timeout/sample interval')
    registration=local(args.variants_manifest);reg_info,reg_stat=stable_identity(registration)
    manifest=json.loads(registration.read_text(encoding='utf-8-sig'))
    require(ev.output_stat(registration)==reg_stat,'Registration changed while reading')
    order=validate_manifest(manifest)
    out=local(args.out_dir);require(not out.exists() and out.is_relative_to(ROOT/'build'),'Fresh build evidence directory required')
    out.mkdir(parents=True)
    snapshots={registration:dict(identity=reg_info,stat=reg_stat)};stat_only={}
    evidence=dict(schema=2,status='preparing',started_utc=ev.stamp(),out_dir=str(out),order=order,
        registration=reg_info,cpu_affinity_new_runs=2,coordinator_exclusive_window_confirmed=True,
        runs=[],variants={},inputs=[],platform=ev.platform_identity(),retention='all outputs; deletion disabled',
        score_reuse=False,platform_time_score=None,composite_score=None,
        missing_metrics={k:dict(value=None,reason='Frozen wait4 runner does not export this counter') for k in UNEXPORTED},
        scope='One selected measurement per binary/U100M; historical first runs inherited; no repeated consistency or 1B/platform acceptance')
    summary_path=out/'summary.json';ev.save(summary_path,evidence)
    try:
        evaluator,stat=stable_identity(ev.__file__);require(evaluator['sha256']==EVALUATOR_SHA,'Frozen evaluator changed')
        snapshots[Path(evaluator['path'])]=dict(identity=evaluator,stat=stat);evidence['evaluator']=evaluator
        tool,stat=stable_identity(__file__);snapshots[Path(tool['path'])]=dict(identity=tool,stat=stat);evidence['tool']=tool
        scorer,stat=stable_identity(args.scorer);require(scorer['sha256']==SCORER_SHA,'Frozen strict scorer changed')
        snapshots[Path(scorer['path'])]=dict(identity=scorer,stat=stat);evidence['scorer']=scorer
        contexts=bind_variants(manifest,snapshots);evidence['variants']=contexts
        # Refuse an already attempted binary/input even when registered under a
        # new ZIP/path or the previous attempt failed. Resolve that evidence first.
        inventory_roots=[ROOT/'build/eval',ROOT/'build/benchmarks']
        for spec in manifest['variants']:
            if spec['mode']=='execute_once':
                prior=find_existing_measurements(spec['binary']['sha256'],REQUEST['sha256'],inventory_roots,out)
                require(not prior,'Existing binary/input measurement must be inherited, not rerun: '+json.dumps(prior))
        evidence['inventory_scope']=[str(x) for x in inventory_roots]
        new_count=sum(v['mode']=='execute_once' for v in manifest['variants'])
        evidence['disk_preflight']=space_check(out,new_count)
        input_args=SimpleNamespace(manifest=None,input=[dict(path=str(local(args.input)),rows=ROWS,
            sha256=REQUEST['sha256'],golden_sha256=GOLDEN['sha256'])],golden=local(args.golden))
        inputs,_=ev.load_inputs(input_args);require(len(inputs)==1,'Exactly one U100M input')
        info=inputs[0];require(same_content(info,REQUEST) and same_content(info['golden'],GOLDEN),'Input/golden differs from registered U100M')
        evidence['inputs']=inputs
        for entry in (info,info['golden']):
            snapshots[Path(entry['path'])]=dict(identity={k:entry[k] for k in ('path','bytes','sha256')},stat=entry['stat_snapshot'])
        for value in manifest.get('protected_reference_outputs',[]):
            path=local(value);stat_only[path]=ev.output_stat(path)
        evidence['protected_reference_outputs']=[dict(path=str(p),stat_snapshot=s) for p,s in stat_only.items()]
        evidence['status']='running';ev.save(summary_path,evidence)
        for position,spec in enumerate(manifest['variants'],1):
            code=spec['id'];context=contexts[code];check_stats(snapshots)
            if spec['mode']=='historical':
                record=load_historical(spec,context,snapshots,stat_only)
                record['import_record_path']=str(out/(code+'.historical.json'))
                ev.save(Path(record['import_record_path']),record)
            else:
                blockers=active_workspace_work();require(not blockers,'Another workspace task is active: '+json.dumps(blockers))
                disk=space_check(out,1);folder=out/'variants'/code;folder.mkdir(parents=True)
                run_args=SimpleNamespace(binary=Path(context['binary']['path']),assets=Path(context['assets']['path']),
                    scorer=Path(scorer['path']),out_dir=folder,native_invocation=True,cpu=2,timeout=args.timeout,
                    rss_limit=ev.RSS_LIMIT,sample_interval=args.sample_interval,reference_identity=None,
                    retain_outputs='all',reuse_identical_score=False)
                try:
                    record=ev.run_one(run_args,info,folder,0,0,None)
                except BaseException as error:
                    record_path=folder/'0001-r01.run.json'
                    try:record=json.loads(record_path.read_text())
                    except (OSError,ValueError):record=dict(record_path=str(record_path),output=str(folder/'0001-r01.csv'),input=info,repeat=1)
                    record.update(failure=record.get('failure') or 'frozen_runner_exception',runner_exception=f'{type(error).__name__}: {error}')
                record.update(variant_id=code,variant_binding=variant_binding(context),evidence_origin='new_single_run',
                              disk_before_run=disk,measurement_platform=evidence['platform'])
            record['sequence_position']=position;evidence['runs'].append(record)
            try:
                check_stats(snapshots)
                ensure_output(record,context,ROWS,spec['mode']=='execute_once')
                record['timing']=measured_times(record)
            except BaseException as error:
                record.update(failure=record.get('failure') or 'single_run_validation_failed',benchmark_error=f'{type(error).__name__}: {error}')
            ev.save(Path(record.get('import_record_path',record['record_path'])),record)
            evidence['statistics']=summarize(evidence['runs'],contexts);ev.save(summary_path,evidence)
            require(not record.get('failure'),record.get('benchmark_error') or record.get('failure'))
            print(json.dumps(dict(variant=code,origin=record['evidence_origin'],cpu_s=record['cpu_s'],accuracy=record['score']['accuracy'])),flush=True)
        final_hashes(snapshots)
        for path,original in stat_only.items():
            require(ev.output_stat(path)==original,'Historical/reference file changed: '+str(path))
        for record in evidence['runs']:
            require(ev.output_stat(local(record['output']))==record['output_stat_after_scoring'],'Retained output changed at final boundary')
        evidence.update(status='passed_local_single_measurement_checks',artifacts_and_inputs_unchanged=True,
                        outputs_retained=True,repeat_consistency_verified=False,variance_estimated=False)
    except BaseException as error:
        evidence.update(status='interrupted' if isinstance(error,KeyboardInterrupt) else 'failed',error=f'{type(error).__name__}: {error}')
    evidence['finished_utc']=ev.stamp();ev.save(summary_path,evidence);write_readme(out,evidence)
    print(json.dumps(dict(status=evidence['status'],summary=str(summary_path),error=evidence.get('error'))))
    return 0 if evidence['status']=='passed_local_single_measurement_checks' else 1


def self_test(args):
    """Small mock evidence only; does not run any estimator or read a corpus."""
    require(args.exclusive_window_confirmed,'Self-test waits for coordinator permission to do small tool tests')
    out=local(args.out_dir);require(not out.exists() and out.is_relative_to(ROOT/'build'),'Fresh fixture directory required');out.mkdir(parents=True)
    checks=[]
    def rejected(name,function):
        try:function()
        except (ValueError,KeyError):checks.append(name)
        else:raise AssertionError('Unexpectedly accepted: '+name)
    fake='0'*64
    history=dict(summary=dict(path=str(out/'prior/summary.json'),bytes=1,sha256=fake),
                 run_record=dict(path=str(out/'prior/first.run.json'),bytes=1,sha256=fake),evaluator_sha256=fake)
    specs=[dict(id=c,mode='historical' if c=='D' else 'execute_once',binary=dict(path=str(out/c/'estimate'),bytes=1,sha256=str(i)*64),
                assets=dict(path=str(out/c/'assets'),tree_sha256=fake)) for i,c in enumerate(('D','C'))]
    specs[0]['historical']=history;specs[1]['unmeasured_confirmed']=True
    manifest=dict(schema=2,variants=specs);require(validate_manifest(manifest)==('D','C'),'Single-run order')
    bad=copy.deepcopy(manifest);del bad['variants'][0]['binary']['sha256'];rejected('missing identity',lambda:validate_manifest(bad))
    bad=copy.deepcopy(manifest);bad['blocks']=2;rejected('old repeat protocol refused',lambda:validate_manifest(bad))
    bad=copy.deepcopy(manifest);bad['variants'][0]['mode']='execute_once';rejected('D rerun refused',lambda:validate_manifest(bad))
    bad=copy.deepcopy(manifest);bad['variants'][1]['binary']['sha256']=fake;rejected('renamed duplicate binary refused',lambda:validate_manifest(bad))
    for code in ('P','R'):
        candidate=copy.deepcopy(specs[1]);candidate['id']=code
        registration=dict(schema=2,variants=[candidate])
        rejected(code+' requires explicit frozen output identity',lambda:validate_manifest(registration))
        candidate['expected_output']=DC_OUTPUT;require(validate_manifest(registration)==(code,),code+' single registration')
    checks.append('P/R accepted once only with explicit DC output identity')
    contexts={v['id']:dict(v,expected_output=None) for v in specs}
    log=out/'first.log';log.write_text('init_cpu_s=0.5 query_cpu_s=1.5 query_user_s 1.1 query_system_s 0.4\n')
    output=out/'first.csv';output.write_text('From,To,delay\na,b,1\n');identity=ev.file_identity(output)
    record=dict(repeat=1,failure=None,returncode=0,native_invocation=False,score=dict(rows=4,accuracy=100,all_query_fields_match=True),
        sampled_max_threads=1,sampled_max_direct_children=0,peak_rss_bytes=100,output_identity=identity,
        scoring=dict(executed=True,returncode=0),output=str(output),output_retained=True,output_created_by_this_run=True,
        output_stat_after_scoring=ev.output_stat(output),log=str(log),cpu_s=2.,user_s=1.5,system_s=.5,wall_s=3.,
        estimator_fields=dict(init_cpu_s=.5,query_cpu_s=1.5),input=dict(REQUEST,golden=GOLDEN),
        started_utc='2026-11-04T01:00:00+00:00',record_path=str(out/'first.run.json'))
    scorer=dict(path=str(out/'score'),bytes=1,sha256=SCORER_SHA)
    record['scoring_identity']=dict(input=REQUEST,golden=GOLDEN,output=identity,scorer=scorer)
    record['command']=['taskset','-c','2',specs[0]['binary']['path'],'--graph',specs[0]['assets']['path'],'--model',specs[0]['assets']['path'],
                       '-in',REQUEST['path'],'-out',record['output']]
    record['scoring']['command']=[scorer['path'],GOLDEN['path'],record['output']]
    prior=dict(status='passed_local_checks',artifacts_unchanged=True,inputs_unchanged=True,inputs_and_goldens_unchanged=True,
        evaluator=dict(sha256=fake),binary=specs[0]['binary'],assets=specs[0]['assets'],scorer=scorer,
        platform=dict(timing_source='os.wait4 complete child lifetime'),runs=[record])
    validate_historical(prior,record,contexts['D'],fake,4);checks.append('historical explicit-assets first run inherited without native claim')
    bad=copy.deepcopy(record);bad['repeat']=2;rejected('later fastest run rejected',lambda:validate_historical(prior,bad,contexts['D'],fake,4))
    bad=copy.deepcopy(prior);bad['assets']['tree_sha256']='f'*64;rejected('historical assets mismatch',lambda:validate_historical(bad,record,contexts['D'],fake,4))
    bad=copy.deepcopy(record);bad['scoring']['executed']=False;rejected('score reuse rejected',lambda:ensure_output(bad,contexts['D'],4,False))
    changed=copy.deepcopy(record);changed['output_identity']['sha256']='f'*64
    strict=dict(contexts['D'],expected_output=identity);rejected('changed expected output retained',lambda:ensure_output(changed,strict,4,False))
    require(output.exists(),'No output deletion permitted')
    bad=copy.deepcopy(record);bad['cpu_s']=9;rejected('invalid wait4 CPU decomposition',lambda:measured_times(bad))
    record.update(variant_id='D',variant_binding=variant_binding(contexts['D']),evidence_origin='historical_first_run',measurement_platform=prior['platform'])
    record['timing']=measured_times(record)
    new=copy.deepcopy(record);new.update(variant_id='C',evidence_origin='new_single_run',native_invocation=True,started_utc='2026-11-04T02:00:00+00:00')
    new['variant_binding']=variant_binding(contexts['C'])
    new['command']=['taskset','-c','2',contexts['C']['binary']['path'],'-in',REQUEST['path'],'-out',new['output']]
    single_summary=dict(schema=2,status='passed_local_single_measurement_checks',artifacts_and_inputs_unchanged=True,
        variants=contexts,runs=[record,new],evaluator=dict(sha256=fake),scorer=scorer,platform=prior['platform'])
    validate_historical(single_summary,new,contexts['C'],fake,4)
    checks.append('C inherited from original single-run wrapper, without selecting preceding D or rerunning')
    bad=copy.deepcopy(single_summary);bad['runs'][1]['evidence_origin']='historical_first_run'
    rejected('import-of-import refused',lambda:validate_historical(bad,new,contexts['C'],fake,4))
    new['timing']['cpu_s']=1.;report=summarize([record,new],contexts,4)
    require(report['input_rows_counted_once']==4 and report['new_execution_rows']==4 and report['inherited_measurement_rows']==4,'Row counts duplicate data')
    compare=report['observed_comparisons']['C_versus_D']
    require(compare['observed_cpu_ratio_control_over_candidate']==2 and compare['start_time_gap_seconds']==3600 and
            not compare['controlled_paired_comparison'] and not compare['same_invocation_mode'],'Historical comparison scope wrong')
    require(report['sample_variance'] is None and report['platform_time_score'] is None and report['composite_score'] is None and
            not report['platform_100m_screening']['local_gate'] and not report['repeated_consistency_verified'],'Single run overclaim')
    rejected('duplicate measurements rejected',lambda:summarize([record,record],contexts,4))
    prior_dir=out/'prior';prior_dir.mkdir();ev.save(prior_dir/'summary.json',prior)
    require(len(find_existing_measurements(fake,REQUEST['sha256'],[prior_dir],out/'other'))==1,'Existing binary/input not detected')
    checks += ['single input counted once; historical/new rows separate','no variance/paired/consistency/time score claim',
               'existing binary/input attempt blocks new execution','every output retained; no deletion path']
    ev.save(out/'selftest.json',dict(status='passed',checks=checks,scope='Small mock identities/records only; no estimator/corpus'))
    print(json.dumps(dict(status='passed',checks=len(checks),selftest=str(out/'selftest.json'))));return 0


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--variants-manifest',type=Path);p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--input',type=Path,default=ROOT/REQUEST['path']);p.add_argument('--golden',type=Path,default=ROOT/GOLDEN['path'])
    p.add_argument('--scorer',type=Path,default=ROOT/'build/bin/score');p.add_argument('--timeout',type=float,default=3600)
    p.add_argument('--sample-interval',type=float,default=.01)
    p.add_argument('--exclusive-window-confirmed',action='store_true',help='Coordinator permits this single-run window or small self-test')
    p.add_argument('--self-test',action='store_true');args=p.parse_args()
    if not args.self_test and args.variants_manifest is None:p.error('--variants-manifest is required')
    try:return self_test(args) if args.self_test else benchmark(args)
    except Exception as error:print(f'{type(error).__name__}: {error}',file=sys.stderr);return 1


if __name__=='__main__':sys.exit(main())
