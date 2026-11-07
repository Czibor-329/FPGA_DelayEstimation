"""Join completed fixed-row strict scores to the development dataset plan."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path

from diagnose_development_sets import metadata, GROUP_FIELDS
from evaluate import aggregate_comparisons, COMPARISON_COUNTERS

ROOT = Path(__file__).resolve().parents[1]


def identity(path):
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    return dict(path=str(path), bytes=path.stat().st_size, sha256=digest)


def aggregate(items, total_rows):
    n = sum(x['rows'] for x in items)
    score = math.fsum(x['score_sum'] for x in items)
    result = dict(rows=n, score_sum=score, accuracy=100 * score / n,
                loss_contribution=100 * (n - score) / total_rows,
                mae=math.fsum(x['mae'] * x['rows'] for x in items) / n,
                mean_signed_error=math.fsum(x['mean_signed_error'] * x['rows'] for x in items) / n,
                **{key: sum(x[key] for x in items) for key in ('exact', 'under', 'over')})
    if any('comparison' in item for item in items):
        if not all('comparison' in item for item in items):
            raise ValueError('Mixed reference and non-reference groups')
        result['comparison'] = aggregate_comparisons([item['comparison'] for item in items])
    return result


def flat_group(group, value, total_rows):
    result = dict(**{key: group[key] for key in GROUP_FIELDS},
                  **{key: item for key, item in value.items() if key not in ('rows', 'comparison')},
                  loss_contribution=100 * (value['rows'] - value['score_sum']) / total_rows)
    if 'comparison' in value:
        comparison = value['comparison']
        result.update({'reference_' + key: item for key, item in comparison['reference'].items()})
        result.update({key: comparison[key] for key in (*COMPARISON_COUNTERS, 'score_delta_sum', 'accuracy_delta')})
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dataset', choices=['coordinate', 'mechanism'], required=True)
    parser.add_argument('--summary', type=Path, required=True)
    parser.add_argument('--concat', type=Path, required=True)
    parser.add_argument('--out-dir', type=Path, required=True)
    args = parser.parse_args()
    out = args.out_dir.resolve()
    if out.exists() or not out.is_relative_to(ROOT / 'build'):
        parser.error('Output must be a new directory under build/')
    evidence = json.loads(args.summary.read_text())
    lineage = json.loads(args.concat.read_text())
    if evidence['status'] != 'passed_local_checks' or len(evidence['runs']) != 1 or len(evidence['inputs']) != 1:
        raise ValueError('Need a completed, single-run strict evaluation')
    if not evidence['inputs_and_goldens_unchanged'] or not evidence['artifacts_unchanged']:
        raise ValueError('Evaluation final identity checks failed')
    run = evidence['runs'][0]
    if run['failure'] is not None or not run['scoring']['executed'] or run['scoring']['returncode'] != 0:
        raise ValueError('Need a directly executed successful strict score')
    golden = evidence['inputs'][0]['golden']
    if golden['sha256'] != lineage['sha256'] or golden['bytes'] != lineage['bytes']:
        raise ValueError('Concat is not the evaluated golden')
    directory, plan, sampling, _, groups = metadata(args.dataset)
    width = 40000 if args.dataset == 'coordinate' else 25000
    score = run['score']
    values = score['fixed_row_groups']
    if len(values) != len(groups) or score['fixed_group_rows'] != width:
        raise ValueError('Group count/width differs from the dataset plan')
    if score['rows'] != plan['rows'] or score['rows'] != lineage['rows']:
        raise ValueError('This is not the complete development dataset')
    expected_shards = 100 if args.dataset == 'coordinate' else 500
    if [Path(x['path']).name for x in lineage['inputs']] != [f'data_{i:02d}.csv' for i in range(1, expected_shards + 1)]:
        raise ValueError('Concatenation shard order does not match the fixed-row plan')
    recorded_shards = [(Path(x['path']).name, x['rows'], x['sha256']) for x in lineage['inputs']]
    planned_shards = [(x['name'], x['rows'], x['sha256']) for x in plan['files']]
    if recorded_shards != planned_shards:
        raise ValueError('Concatenated shard content identities differ from the metadata plan')
    for i, (group, value) in enumerate(zip(groups, values)):
        if group['group_id'] != i or group['first_data_row'] != i * width + 1 or group['rows'] != width or value['rows'] != width:
            raise ValueError(f'Group alignment mismatch: {i}')
    overall = aggregate(values, score['rows'])
    if abs(overall['accuracy'] - score['accuracy']) > 1e-9:
        raise ValueError('Grouped score does not reproduce complete strict score')
    for key in ('rows', 'exact', 'under', 'over'):
        if overall[key] != score[key]:
            raise ValueError('Grouped counters do not reproduce complete strict score')
    if 'comparison' in score:
        if not evidence.get('reference_output_unchanged') or not evidence.get('reference_output'):
            raise ValueError('Reference identity was not verified by evaluation')
        if 'comparison' not in overall:
            raise ValueError('Missing grouped reference comparisons')
        a, b = overall['comparison'], score['comparison']
        if any(a[key] != b[key] for key in ('rows', *COMPARISON_COUNTERS)):
            raise ValueError('Grouped reference counters differ from global comparison')
        if any(a['reference'][key] != b['reference'][key] for key in ('rows', 'exact', 'under', 'over')):
            raise ValueError('Grouped reference counters differ from reference global stats')
        if abs(a['accuracy_delta'] - b['accuracy_delta']) > 1e-9 or abs(a['reference']['accuracy'] - b['reference']['accuracy']) > 1e-9:
            raise ValueError('Grouped reference scores differ from global comparison')
    elif 'comparison' in overall:
        raise ValueError('Grouped reference comparisons lack a global comparison')
    dimensions = {
        'kind': lambda g: g['kind'], 'split': lambda g: g['split'],
        'raw_distance_band': lambda g: 0 if max(abs(g['dx']), abs(g['dy'])) <= 32 else 1 if max(abs(g['dx']), abs(g['dy'])) <= 128 else 2,
        'pure_axis': lambda g: int(g['dx'] == 0 or g['dy'] == 0),
        'source_id': lambda g: g['source_id'], 'family_id': lambda g: g['family_id'],
        'source_stratum': lambda g: g['source_stratum'], 'target_stratum': lambda g: g['target_stratum'],
    }
    grouped = {}
    for dimension, key in dimensions.items():
        buckets = {}
        for group, value in zip(groups, values):
            buckets.setdefault(key(group), []).append(value)
        grouped[dimension] = sorted((dict(key=k, **aggregate(v, score['rows'])) for k, v in buckets.items()),
                                    key=lambda x: x['loss_contribution'], reverse=True)
    compact = [flat_group(group, value, score['rows']) for group, value in zip(groups, values)]
    report = dict(status='complete', dataset=args.dataset, overall=overall, group_count=len(groups),
                  groups=grouped, worst_coordinate_groups=sorted(compact, key=lambda x: x['accuracy'])[:100],
                  evaluation=identity(args.summary), concat=identity(args.concat),
                  metadata=[identity(directory / name) for name in ['summary.json', 'sampling.json', 'groups.csv',
                      'sources.csv' if args.dataset == 'coordinate' else 'families.csv', 'ports.csv']],
                  plan_sha256=plan['plan_sha256'], tool=identity(Path(__file__).resolve()),
                  aggregation_helper=identity(ROOT / 'tools/evaluate.py'),
                  scope='Complete existing development population; raw geometry groups, not normalized execution regions; no independent hidden/uniform1B or platform claim')
    if 'comparison' in overall:
        report['reference_output'] = evidence['reference_output']
        report['comparison_semantics'] = dict(
            improved_harmed_equal='Absolute prediction error compared with reference; independent of tanh saturation',
            official_score='Computed double tanh points compared with reference; saturated equal scores can have unequal errors',
            new_overestimate='reference <= gold and prediction > gold',
            original_exact_harmed='reference == gold and prediction != gold',
            prediction_lowered='prediction < reference; not automatically an accuracy improvement')
    out.mkdir(parents=True)
    with (out / 'group_scores.csv').open('x', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(compact[0]))
        writer.writeheader()
        writer.writerows(compact)
    (out / 'summary.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps(dict(status='complete', dataset=args.dataset, groups=len(groups), overall=overall)))


if __name__ == '__main__':
    main()
