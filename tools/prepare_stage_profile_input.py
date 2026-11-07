"""Prepare the registered U10M stage-profile request and frozen-W expected prefix.

Reads gold once and only the W100M output prefix plus one lookahead row. Never
rehashes the whole W output and never executes an estimator or scorer.
"""
import argparse
import datetime
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import stat
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
ROWS = 10_000_000
GOLD = 'data/uniform_1b/data_01.csv'
GOLD_BYTES = 401_340_476
GOLD_SHA = '23cb88c5048decf683a0514cb5010e6ff8c720560c501c183d4fb72fbb3e4f81'
W_SUMMARY = 'build/eval/l120-fit-winner-U100M/summary.json'
W_SHA = '4dd6c5da115345113075d188e4081a128fb548387b7b450ad5f670f306f278c7'
W_BYTES = 4_013_314_288
W_BINARY = '5a5da970e7534246f84edf2d05387fbda116f6da0a3664b7673fec39859a7dfd'
W_PACKAGE = '539bef44635a246870a2f2abf0594d5f7ea30b4dfa4575203ae7427a8da71eb1'
CONCAT = 'build/samples/uniform-screen100m.concat.json'
STRIP = 'build/samples/uniform-screen100m.request.csv.json'
HEADER = b'From,To,delay\n'
REQUEST_HEADER = b'From,To\n'
QUERY = re.compile(rb'SRB_[0-9]+_[0-9]+/[A-Za-z0-9_\[\]]+,SRB_[0-9]+_[0-9]+/[A-Za-z0-9_\[\]]+')


def need(condition, message):
    if not condition:
        raise ValueError(message)


def inside(value):
    name = str(value).replace('\\', '/')
    for prefix in ('/mnt/d/project/RD_EDA_minimal/', 'D:/project/RD_EDA_minimal/'):
        if name.startswith(prefix):
            name = name[len(prefix):]
    path = (ROOT / name).resolve()
    need(path.is_relative_to(ROOT), 'Path outside minimal workspace')
    return path


def snapshot(path):
    value = path.lstat()
    need(stat.S_ISREG(value.st_mode) and not path.is_symlink(), 'Nonregular source/output')
    return dict(dev=value.st_dev, ino=value.st_ino, size=value.st_size,
                mtime_ns=value.st_mtime_ns, ctime_ns=value.st_ctime_ns, nlink=value.st_nlink)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def save(path, result):
    temporary = path.with_suffix('.tmp')
    with temporary.open('x', encoding='utf-8') as out:
        json.dump(result, out, indent=2, allow_nan=False)
        out.write('\n')
    os.replace(temporary, path)


def parse_line(raw, row):
    need(raw.endswith(b'\n') and not raw.endswith(b'\r\n'), f'Expected complete LF row {row}')
    query, separator, delay = raw[:-1].rpartition(b',')
    need(separator and QUERY.fullmatch(query) is not None and delay.isdigit() and
         1 <= len(delay) <= 10 and int(delay) <= 2147483647, f'Invalid strict CSV row {row}')
    return query


def transform(gold, source, request, expected, rows, progress=None):
    gh, wh, rh = hashlib.sha256(), hashlib.sha256(), hashlib.sha256()
    ghead, whead = gold.readline(257), source.readline(257)
    need(ghead == whead == HEADER, 'Header differs from exact registered CSV header')
    gh.update(ghead); wh.update(whead); rh.update(REQUEST_HEADER)
    request.write(REQUEST_HEADER); expected.write(whead)
    gb, wb, rb = len(ghead), len(whead), len(REQUEST_HEADER)
    for row in range(1, rows + 1):
        gl, wl = gold.readline(257), source.readline(257)
        gq, wq = parse_line(gl, row), parse_line(wl, row)
        need(gq == wq, f'From/To mismatch at row {row}')
        request_line = gq + b'\n'
        gh.update(gl); wh.update(wl); rh.update(request_line)
        request.write(request_line)
        expected.write(wl)  # Preserve the original full prediction row bytes.
        gb += len(gl); wb += len(wl); rb += len(request_line)
        if progress and row % 1_000_000 == 0:
            progress(row)
    need(gold.read(1) == b'', 'Gold contains extra rows/bytes')
    lookahead = source.readline(257)
    parse_line(lookahead, rows + 1)
    return dict(rows=rows, golden_bytes=gb, golden_sha256=gh.hexdigest(),
                expected_bytes=wb, expected_sha256=wh.hexdigest(), request_bytes=rb,
                request_sha256=rh.hexdigest(), source_has_remaining_rows=True,
                source_lookahead_bytes=len(lookahead), source_lookahead_sha256=digest(lookahead),
                source_logical_bytes_read=wb+len(lookahead), all_query_fields_match=True,
                expected_prediction_rows_copied_verbatim=True, golden_exact_EOF=True)


def self_test():
    g = HEADER + b'SRB_1_2/A[0],SRB_3_4/B,9\nSRB_4_5/C,SRB_6_7/D,0\n'
    w = HEADER + b'SRB_1_2/A[0],SRB_3_4/B,7\nSRB_4_5/C,SRB_6_7/D,0\nSRB_8_9/E,SRB_1_1/F,5\n'
    req, exp = io.BytesIO(), io.BytesIO()
    got = transform(io.BytesIO(g), io.BytesIO(w), req, exp, 2)
    need(exp.getvalue() == w[:got['expected_bytes']] and digest(exp.getvalue()) == got['expected_sha256'], 'Prefix bytes/hash')
    need(req.getvalue() == b'From,To\nSRB_1_2/A[0],SRB_3_4/B\nSRB_4_5/C,SRB_6_7/D\n', 'Label stripping')
    rejected = 0
    for badg, badw in ((g+b'extra', w), (g, w[:got['expected_bytes']]),
                       (g, w.replace(b'SRB_1_2', b'SRB_1_3', 1)),
                       (g.replace(b',9\n', b',-9\n'), w), (g.replace(b'delay', b'Delay'), w)):
        try:
            transform(io.BytesIO(badg), io.BytesIO(badw), io.BytesIO(), io.BytesIO(), 2)
        except ValueError:
            rejected += 1
        else:
            raise AssertionError('Malformed fixture accepted')
    print(json.dumps(dict(status='passed', valid_fixture=1, rejection_fixtures=rejected,
                         scope='In-memory toy rows only; no registered input/output opened')))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out-dir', default='build/experiments/stage-profile-input-U10M-v1')
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    need(sys.platform == 'linux', 'Use WSL/Linux for recorded stat identity and CPU affinity')
    os.sched_setaffinity(0, {6})
    os.nice(10)
    out = inside(args.out_dir)
    need(out.is_relative_to(ROOT/'build') and not out.exists(), 'Fresh build output directory required')
    metadata = []
    def small(path):
        p = inside(path); before = snapshot(p)
        need(before['size'] <= 5_000_000, 'Unexpectedly large metadata')
        raw = p.read_bytes(); need(snapshot(p) == before, 'Metadata changed while reading')
        info = dict(path=p.relative_to(ROOT).as_posix(), bytes=len(raw), sha256=digest(raw))
        metadata.append((p, before, info))
        return json.loads(raw), info
    summary, si = small(W_SUMMARY)
    concat, ci = small(CONCAT)
    strip, ti = small(STRIP)
    tool_raw = Path(__file__).read_bytes(); tool_sha = digest(tool_raw)
    need(summary['status'] == 'passed_local_checks' and summary['artifacts_unchanged'] and
         summary['inputs_and_goldens_unchanged'] and summary['native_invocation'], 'W evaluation not closed/passed')
    need(len(summary['runs']) == len(summary['inputs']) == 1 and summary['input_rows_per_repeat'] == 100_000_000,
         'W evidence is not the registered single U100M run')
    run = summary['runs'][0]
    need(run['repeat'] == 1 and run['returncode'] == 0 and run['failure'] is None and
         run['scoring']['returncode'] == 0 and run['scoring']['executed'] and
         run['score']['rows'] == 100_000_000 and run['score']['all_query_fields_match'], 'W strict full score incomplete')
    need(summary['binary']['sha256'] == W_BINARY and summary['package']['sha256'] == W_PACKAGE,
         'Unexpected W binary/package')
    need(run['output_identity']['sha256'] == W_SHA and run['output_identity']['bytes'] == W_BYTES,
         'Unexpected full W output identity')
    source = inside(run['output_identity']['path']); gold = inside(GOLD)
    source_before, gold_before = snapshot(source), snapshot(gold)
    need(source_before == run['output_stat_after_scoring'], 'Full W output stat changed since accepted scoring')
    need(gold_before['size'] == GOLD_BYTES and source_before['size'] == W_BYTES, 'Input sizes differ')
    first = concat['inputs'][0]; inp = summary['inputs'][0]
    need(inside(first['path']) == gold and first['sha256'] == GOLD_SHA and first['bytes'] == GOLD_BYTES and first['rows'] == ROWS,
         'Gold is not the registered first U100M concat shard')
    need(concat['rows'] == 100_000_000 and len(concat['inputs']) == 10 and
         concat['sha256'] == inp['golden']['sha256'] and concat['bytes'] == inp['golden']['bytes'], 'Concat/golden binding differs')
    need(strip['request_sha256'] == inp['sha256'] and strip['request_bytes'] == inp['bytes'] and
         strip['golden_sha256'] == concat['sha256'] and strip['query_fields_and_order_preserved'] is True,
         'W two-column query ordering provenance differs')
    need(shutil.disk_usage(out.parent).free >= 1_500_000_000, 'Insufficient output and safety margin')
    out.mkdir()
    result = dict(schema='stage-profile-input-U10M-v1', status='preparing', started_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                  rows=ROWS, cpu_affinity=6, nice=os.getpriority(os.PRIO_PROCESS, 0),
                  tool=dict(path=Path(__file__).relative_to(ROOT).as_posix(), bytes=len(tool_raw), sha256=tool_sha),
                  source_W_summary=si, source_concat=ci, source_request_transform=ti,
                  source_W_full_identity=run['output_identity'], source_W_stat_before=source_before,
                  source_W_full_sha256_recomputed=False, full_source_identity_method='Inherited from closed strict U100M evaluation; exact saved dev/ino/size/mtime/ctime/nlink checked before and after prefix read.',
                  source_W_binary=summary['binary'], source_W_package=summary['package'],
                  scope='One preparation of exposed U01 diagnostic data. Not new/independent data, native accuracy acceptance or performance ranking.')
    save(out/'manifest.json', result)
    started = time.monotonic()
    request = out/'request.csv.partial'; expected = out/'expected.csv.partial'
    try:
        with gold.open('rb', buffering=1<<20) as g, source.open('rb', buffering=1<<20) as w, \
                request.open('xb', buffering=1<<20) as req, expected.open('xb', buffering=1<<20) as exp:
            info = transform(g, w, req, exp, ROWS,
                             lambda n: print(json.dumps(dict(status='preparing', rows_completed=n)), flush=True))
            req.flush(); exp.flush(); os.fsync(req.fileno()); os.fsync(exp.fileno())
        need(info['golden_bytes'] == GOLD_BYTES and info['golden_sha256'] == GOLD_SHA, 'Full gold hash differs from registration')
        need(snapshot(gold) == gold_before and snapshot(source) == source_before, 'Source changed during preparation')
        for p, before, ident in metadata:
            need(snapshot(p) == before and digest(p.read_bytes()) == ident['sha256'], 'Evidence changed before closure')
        need(digest(Path(__file__).read_bytes()) == tool_sha, 'Preparation tool changed')
        need(request.stat().st_size == info['request_bytes'] and expected.stat().st_size == info['expected_bytes'], 'Written output length differs')
        request.rename(out/'request.csv'); expected.rename(out/'expected.csv')
        result.update(status='passed', finished_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                      preparation_wall_s=time.monotonic()-started, validation=info,
                      golden=dict(path=str(gold), bytes=GOLD_BYTES, sha256=GOLD_SHA, stat_snapshot=gold_before),
                      request=dict(path=str(out/'request.csv'), bytes=info['request_bytes'], sha256=info['request_sha256'], stat_snapshot=snapshot(out/'request.csv')),
                      expected=dict(path=str(out/'expected.csv'), bytes=info['expected_bytes'], sha256=info['expected_sha256'], stat_snapshot=snapshot(out/'expected.csv')),
                      source_W_stat_after=snapshot(source), source_W_stat_unchanged=True, golden_stat_unchanged=True,
                      metadata_and_tool_unchanged=True, output_hash_method='SHA256 of all bytes emitted during this one bounded-memory transformation, including headers; flushed/fsynced and lengths checked.',
                      output_source='Existing W prediction rows copied byte-for-byte, no prediction recomputation',
                      estimator_executions=0, scorer_executions=0, independent_new_dataset=False)
        save(out/'manifest.json', result)
        print(json.dumps(dict(status='passed', manifest=str(out/'manifest.json'), request=result['request'], expected=result['expected'])))
    except BaseException as error:
        result.update(status='failed', error=type(error).__name__+': '+str(error), partial_outputs_retained=True,
                      finished_utc=datetime.datetime.now(datetime.timezone.utc).isoformat())
        save(out/'manifest.json', result)
        raise


if __name__ == '__main__':
    main()
