"""Record the authorized local 1B-equivalent selection policy from closed W metadata."""
import datetime
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
W_SHA = '539bef44635a246870a2f2abf0594d5f7ea30b4dfa4575203ae7427a8da71eb1'


def main():
    now = datetime.datetime.now(datetime.timezone.utc).isoformat()
    out = ROOT / 'build/campaign/local-1b-estimates-20261105'
    if out.exists():
        raise ValueError('Fresh output directory required')
    read_files = []

    def read(name):
        p = ROOT / name
        s = p.stat()
        if s.st_size > 5_000_000 or p.suffix not in ('.json', '.md'):
            raise ValueError('Only bounded metadata/source reads')
        raw = p.read_bytes()
        identity = dict(path=name, bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())
        read_files.append((p, (s.st_size, s.st_mtime_ns, s.st_ctime_ns)))
        return raw, identity

    rules, rules_id = read('docs/赛题描述.md')
    for text in ('acc_score × 80% + time_score × 15% + consistency_score × 5%',
                 'time_score = (1 - avg_time / 1,800,000 ms) × 100', '截图'):
        assert text in rules.decode('utf-8')
    estimates = []
    registered = [
        ('U100M', 100_000_000, 'c7c2392853af9dcd1c6d87d2f6131ed305aa6b60611e4301631a440891cdaeb0'),
        ('U500M', 500_000_000, '6d3289c36d5d1808311b40972e1107bb0a4758627a9f1f1ff03d7145717c21ad'),
    ]
    for label, n, digest in registered:
        raw, identity = read(f'build/eval/l120-fit-winner-{label}/summary.json')
        assert identity['sha256'] == digest
        summary = json.loads(raw)
        assert summary['status'] == 'passed_local_checks' and len(summary['runs']) == 1
        assert summary['package']['sha256'] == W_SHA
        r = summary['runs'][0]
        assert r['returncode'] == 0 and r['failure'] is None and r['score']['rows'] == n
        f = r['estimator_fields']
        init, query, complete = f['init_cpu_s'], f['query_cpu_s'], r['cpu_s']
        remainder = complete - init - query
        assert init >= 0 and query >= 0 and remainder >= 0
        equivalent = init + query * (1_000_000_000 / n) + remainder
        time_score = max(0.0, 100.0 - equivalent / 18.0)
        acc = r['score']['accuracy']
        base_composite = 0.8 * acc + 0.15 * time_score
        estimates.append(dict(dataset=label, source_summary=identity, source_rows=n,
                              actual_complete_process_cpu_s=complete, actual_init_cpu_s=init,
                              actual_query_cpu_s_including_real_IO=query, process_remainder_cpu_s=remainder,
                              query_cpu_s_per_row=query/n, measured_accuracy=acc,
                              predicted_local_1b_equivalent_cpu_s=equivalent,
                              local_estimated_1b_time_score=time_score,
                              conditional_estimated_composite_if_consistency_100=base_composite + 5,
                              conditional_estimated_composite_if_consistency_0=base_composite,
                              actual_local_1b_run_performed=False, full_five_repeat_consistency_verified=False,
                              platform_time_score=None, platform_composite_score=None))
    policy = dict(schema='local-1b-equivalent-selection-policy-v1', recorded_utc=now,
                  status='authorized_extrapolated_selection_estimates_not_platform_results',
                  user_instruction_original='平台最近不是很稳定，还是用本地的时间分数来做决策吧',
                  supersession='Prospectively permits explicitly extrapolated local estimates for selection; historical direct100M/500M-to1B score withdrawals remain valid and are not reversed.',
                  rule_source=rules_id,
                  rule_provenance_caution='Repository explicitly states the time function was inferred from platform CPU/score screenshot samples and matched them. Do not relabel it as a newly obtained official explicit formula.',
                  formula=dict(equivalent_cpu_s='init_cpu_s + query_cpu_s * (1e9 / source_rows) + (complete_cpu_s - init_cpu_s - query_cpu_s)',
                               estimated_time_score='max(0, 100 - equivalent_cpu_s / 18)',
                               conditional_composite='0.8 * measured_accuracy + 0.15 * estimated_time_score + 0.05 * assumed_consistency_score'),
                  assumptions=['One process startup; the measured query phase includes actual input/output work.',
                               'Query CPU per row remains constant through1B, an unverified extrapolation with no confidence interval.',
                               'The process remainder is kept once, rather than silently discarded.',
                               'Each underlying candidate/input ran once; there is no five-repeat consistency proof.',
                               'Measured accuracy belongs to each exposed development dataset, not a measured new unique uniform1B.',
                               'U100M is contained in U500M; these are two scales of evidence, not independent samples.',
                               'No local number is an observed platform score. Platform fields remain null.'],
                  package_sha256=W_SHA, estimates=estimates,
                  model_runs=0, scores_recomputed=0, large_payload_hashes=0,
                  tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    for p, before in read_files:
        s = p.stat()
        assert before == (s.st_size, s.st_mtime_ns, s.st_ctime_ns), 'Metadata changed'
    out.mkdir()
    with (out / 'policy-and-W-estimates.json').open('x', encoding='utf-8') as stream:
        json.dump(policy, stream, indent=2, ensure_ascii=False)
        stream.write('\n')
    print(json.dumps(dict(path=str(out / 'policy-and-W-estimates.json'), estimates=estimates)))


if __name__ == '__main__':
    main()
