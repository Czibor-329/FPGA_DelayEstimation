"""Build a separate strict scorer with fixed-row development group statistics."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
COMPARISON_COUNTERS = ('improved_absolute_error', 'harmed_absolute_error', 'equal_absolute_error',
    'official_score_improved', 'official_score_harmed', 'official_score_equal',
    'original_exact_harmed', 'new_overestimate', 'prediction_lowered', 'prediction_raised', 'prediction_unchanged')


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def reference_tests(out, scorer, old_scorer):
    gold = [100, 100, 0, 0, 50, 500, 1000, 1, 1, 100, 100, 100]
    pred = [100, 110, 0, 1, 45, 490, 1500, 1000, 2000, 90, 105, 80]
    reference = [110, 100, 1, 2, 55, 500, 1600, 2000, 1000, 110, 90, 100]
    def csv(values):
        return 'From,To,delay\n' + ''.join(f'from{i},to{i},{v}\n' for i, v in enumerate(values))
    paths = [out / ('reference-test-' + name + '.csv') for name in ('gold', 'pred', 'ref')]
    for path, values in zip(paths, (gold, pred, reference)):
        path.write_text(csv(values))
    result = json.loads(subprocess.check_output([str(scorer), *map(str, paths)], text=True))
    normal = json.loads(subprocess.check_output([str(scorer), *map(str, paths[:2])], text=True))
    frozen = json.loads(subprocess.check_output([str(old_scorer), *map(str, paths[:2])], text=True))
    assert {k: v for k, v in normal.items() if not k.startswith('fixed_')} == frozen
    assert {k: v for k, v in result.items() if k not in ('comparison', 'all_reference_query_fields_match', 'fixed_row_groups')} == {k: v for k, v in normal.items() if k != 'fixed_row_groups'}
    c = result['comparison']
    counts = dict.fromkeys(COMPARISON_COUNTERS, 0)
    points = lambda g, v: 1 - math.tanh(4 * abs(v - g) / g) if g else float(v == 0)
    for g, v, r in zip(gold, pred, reference):
        error, old_error = abs(v - g), abs(r - g)
        p, old_p = points(g, v), points(g, r)
        flags = (error < old_error, error > old_error, error == old_error,
                 p > old_p, p < old_p, p == old_p,
                 r == g and v != g, r <= g and v > g, v < r, v > r, v == r)
        for key, flag in zip(COMPARISON_COUNTERS, flags): counts[key] += flag
    assert all(c[key] == value for key, value in counts.items())
    assert c['improved_absolute_error'] > c['official_score_improved'], 'Need saturated unequal-error coverage'
    assert c['harmed_absolute_error'] > c['official_score_harmed']
    for key in ('rows', *COMPARISON_COUNTERS):
        assert sum(group['comparison'][key] for group in result['fixed_row_groups']) == c[key]
    for group, before in zip(result['fixed_row_groups'], normal['fixed_row_groups']):
        assert {k: v for k, v in group.items() if k != 'comparison'} == before
    expected_delta = math.fsum(points(g, v) - points(g, r) for g, v, r in zip(gold, pred, reference))
    assert math.isclose(c['score_delta_sum'], expected_delta, abs_tol=1e-12)
    assert math.isclose(math.fsum(g['comparison']['score_delta_sum'] for g in result['fixed_row_groups']), expected_delta, abs_tol=1e-12)
    baseline = json.loads(subprocess.check_output([str(old_scorer), str(paths[0]), str(paths[2])], text=True))
    assert c['reference'] == {key: baseline[key] for key in c['reference']}
    text = csv(reference)
    bad = dict(reordered=text.replace('from1,to1', 'from2,to2'), missing='\n'.join(text.splitlines()[:-1])+'\n',
               extra=text+'extra,to,3\n', header=text.replace('From,To,delay', 'From,To'),
               invalid_delay=text.replace('from0,to0,110', 'from0,to0,-1'))
    for name, content in bad.items():
        path = out / ('bad-reference-' + name + '.csv'); path.write_text(content)
        failure = subprocess.run([str(scorer), *map(str, paths[:2]), str(path)], capture_output=True, text=True)
        assert failure.returncode != 0, name
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rows', type=int, required=True)
    parser.add_argument('--buffer-bytes', type=int, default=1048576)
    parser.add_argument('--out-dir', type=Path, required=True)
    args = parser.parse_args()
    out = args.out_dir.resolve()
    if sys.platform != 'linux' or args.rows <= 0 or args.buffer_bytes <= 0 or out.exists() or not out.is_relative_to(ROOT / 'build'):
        parser.error('Use Linux, positive group rows and a new directory under build/')
    out.mkdir(parents=True)
    source = ROOT / 'tools/score_output.cpp'
    source_sha = sha(source)
    compiler = subprocess.check_output(['g++', '--version'], text=True).splitlines()[0]
    commands = []
    for name, width in [('score', args.rows), ('test-score', 2)]:
        command = ['g++', '-O3', '-std=c++17', '-DSCORE_GROUP_ROWS=' + str(width),
                   '-DSCORE_BUFFER_BYTES=' + str(args.buffer_bytes), str(source), '-o', str(out / name)]
        subprocess.run(command, check=True)
        commands.append(command)
    gold = [100, 100, 0, 0, 50, 500, 1000]
    pred = [100, 110, 0, 1, 45, 490, 1500]
    for name, values in [('golden.csv', gold), ('predicted.csv', pred)]:
        (out / name).write_text('From,To,delay\n' + ''.join(f'from{i},to{i},{v}\n' for i, v in enumerate(values)))
    command = [str(out / 'test-score'), str(out / 'golden.csv'), str(out / 'predicted.csv')]
    result = json.loads(subprocess.check_output(command, text=True))
    expected = [1 - math.tanh(4 * abs(p - g) / g) if g else float(p == 0) for g, p in zip(gold, pred)]
    assert result['fixed_group_rows'] == 2
    assert [g['rows'] for g in result['fixed_row_groups']] == [2, 2, 2, 1]
    for i, group in enumerate(result['fixed_row_groups']):
        assert math.isclose(group['score_sum'], math.fsum(expected[i * 2:i * 2 + 2]), abs_tol=1e-12)
    assert math.isclose(result['score_sum'], math.fsum(expected), abs_tol=1e-12)
    for key in ['rows', 'exact', 'under', 'over']:
        assert sum(g[key] for g in result['fixed_row_groups']) == result[key]
    old_scorer = ROOT / 'build/bin/score'
    old = json.loads(subprocess.check_output([str(old_scorer), *command[1:]], text=True))
    assert {k: v for k, v in result.items() if not k.startswith('fixed_')} == old
    for case, content in [('reordered', (out / 'predicted.csv').read_text().replace('from1,to1', 'from2,to2')),
                          ('missing', '\n'.join((out / 'predicted.csv').read_text().splitlines()[:-1]) + '\n')]:
        file = out / (case + '.csv')
        file.write_text(content)
        rejected = subprocess.run([command[0], command[1], str(file)], capture_output=True, text=True)
        assert rejected.returncode != 0, case
    reference_result = reference_tests(out, out / 'test-score', old_scorer)
    assert sha(source) == source_sha
    report = dict(status='passed', rows_per_group=args.rows, buffer_bytes=args.buffer_bytes, source_sha256=source_sha,
                  wrapper_sha256=sha(Path(__file__).resolve()), compiler=compiler, commands=commands,
                  binary=dict(path=str(out / 'score'), sha256=sha(out / 'score')),
                  original_scorer_sha256=sha(old_scorer), test=result,
                  reference_test=reference_result,
                  tests=['manual tanh including gold zero', 'group boundary and partial last group',
                         'all global fields identical to frozen strict scorer', 'query reorder rejected', 'missing row rejected',
                         'reference exact-error and official-score counts independently verified',
                         'tanh-saturated unequal errors and gold-zero covered', 'global/group comparison sums agree',
                         'reference bad header/order/missing/extra/negative delay rejected'],
                  scope='Fixed row groups require independent metadata alignment; no claim of independent samples')
    (out / 'manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({k: report[k] for k in ('status', 'rows_per_group', 'binary')}))


if __name__ == '__main__':
    main()
