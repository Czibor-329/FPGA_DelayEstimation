"""Register uniform shard bytes without parsing requests or golden values."""
import argparse
import ctypes
import datetime as dt
import hashlib
import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BEIJING = dt.timezone(dt.timedelta(hours=8))


def now():
    return dt.datetime.now(BEIJING).isoformat()


def file_sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def stat_record(path):
    s = path.stat()
    return dict(bytes=s.st_size, mtime_ns=s.st_mtime_ns,
                mtime_beijing=dt.datetime.fromtimestamp(s.st_mtime, BEIJING).isoformat(),
                ctime_ns=s.st_ctime_ns, inode=s.st_ino, device=s.st_dev,
                birthtime_ns=getattr(s, 'st_birthtime_ns', None))


def signature(s):
    return tuple(s[k] for k in ['bytes', 'mtime_ns', 'ctime_ns', 'inode', 'device', 'birthtime_ns'])


def inventory(directory):
    return sorted([dict(name=p.name, is_file=p.is_file(), is_dir=p.is_dir()) for p in directory.iterdir()], key=lambda r:r['name'])


def lower_priority():
    if os.name == 'nt':
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.GetCurrentProcess.restype = ctypes.c_void_p
        kernel.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        kernel.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        process = kernel.GetCurrentProcess()
        priority_ok = bool(kernel.SetPriorityClass(process, 0x00004000))  # BELOW_NORMAL
        affinity_ok = bool(kernel.SetProcessAffinityMask(process, 1))    # logical CPU0
        return dict(platform='Windows', below_normal=priority_ok, cpu0_affinity=affinity_ok)
    os.nice(15)
    if hasattr(os, 'sched_setaffinity'):
        os.sched_setaffinity(0, {0})
    return dict(platform=os.name, nice=15, cpu0_affinity=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(ROOT) or output.exists():
        raise ValueError('Output must be a new path inside minimal workspace')
    scheduling = lower_priority()
    directory = ROOT / 'data/uniform_1b'
    reference_paths = [ROOT/'build/samples/uniform-screen100m.concat.json',
                       ROOT/'build/samples/uniform-confirm200m.concat.json']
    references, expected = [], {}
    for path in reference_paths:
        value = json.loads(path.read_text())
        references.append(dict(path=str(path), sha256=file_sha(path), input_count=len(value['inputs'])))
        for record in value['inputs']:
            name = Path(record['path']).name
            if name in expected:
                raise ValueError('Duplicate reference shard')
            expected[name] = record
    if set(expected) != {f'data_{i:02d}.csv' for i in range(1, 31)}:
        raise ValueError('Expected identity references for exactly 01..30')
    paths = [directory / f'data_{i:02d}.csv' for i in range(1, 51)]
    for path in paths:
        if not path.resolve().is_relative_to(ROOT) or not path.is_file():
            raise ValueError('Missing or outside-workspace shard: ' + str(path))
    started = now()
    first_inventory = inventory(directory)
    first_stats = {p.name:stat_record(p) for p in paths}
    result = dict(schema=1, status='running', started_beijing=started,
                  scope='Identity-only audit of minimal/data/uniform_1b/data_01..50.csv',
                  labels_parsed=False, gold_statistics_computed=False, predictions_run=False,
                  scheduling=scheduling, script_sha256=file_sha(Path(__file__)),
                  references=references, inventory_before=first_inventory, files=[])
    for number, path in enumerate(paths, 1):
        before = stat_record(path)
        digest = hashlib.sha256()
        lines = 0
        read_bytes = 0
        last = b''
        with path.open('rb') as f:
            header = f.readline(1024)
            digest.update(header)
            read_bytes += len(header)
            lines += header.count(b'\n')
            last = header[-1:]
            while block := f.read(16 << 20):
                digest.update(block)
                read_bytes += len(block)
                lines += block.count(b'\n')
                last = block[-1:]
        after = stat_record(path)
        total_lines = lines + int(bool(read_bytes) and last != b'\n')
        rows = max(0, total_lines - 1)
        record = dict(shard=number, path=str(path), bytes=read_bytes,
                      sha256=digest.hexdigest(), header_line=header.decode('ascii', errors='backslashreplace'),
                      header_valid=header.rstrip(b'\r\n') == b'From,To,delay',
                      rows=rows, line_count_method='binary LF count with optional final unterminated line; no fields parsed',
                      ends_with_lf=last == b'\n', stat_before=before, stat_after=after,
                      stable_during_read=signature(before) == signature(after),
                      stable_since_audit_start=signature(before) == signature(first_stats[path.name]),
                      byte_count_matches_stat=read_bytes == before['bytes'] == after['bytes'],
                      usage='prior development/screening or frozen baseline confirmation' if number<=30 else 'reserved unused arrival; no prediction, fitting, selection, or golden statistics')
        if number <= 30:
            old = expected[path.name]
            record['previous_identity'] = {k:old[k] for k in ['bytes', 'sha256', 'rows']}
            record['matches_previous_identity'] = all(record[k] == old[k] for k in ['bytes', 'sha256', 'rows'])
        result['files'].append(record)
        print(json.dumps(dict(shard=number, bytes=read_bytes, rows=rows,
                              previous_match=record.get('matches_previous_identity'),
                              stable=record['stable_during_read']), separators=(',', ':')), flush=True)
    final_inventory = inventory(directory)
    failures = []
    for record, path in zip(result['files'], paths):
        final = stat_record(path)
        record['stat_at_audit_end'] = final
        record['stable_through_audit_end'] = signature(record['stat_after']) == signature(final)
        conditions = ['header_valid', 'stable_during_read', 'stable_since_audit_start',
                      'byte_count_matches_stat', 'stable_through_audit_end']
        if record['shard'] <= 30:
            conditions.append('matches_previous_identity')
        bad = [key for key in conditions if not record[key]]
        if record['rows'] != 10000000:
            bad.append('not_10000000_data_rows')
        if bad:
            failures.append(dict(shard=record['shard'], failures=bad))
    for reference in references:
        reference['stable_identity_through_audit'] = file_sha(Path(reference['path'])) == reference['sha256']
        if not reference['stable_identity_through_audit']:
            failures.append(dict(reference=reference['path'], failures=['reference_changed']))
    old = result['files'][:30]
    new = result['files'][30:]
    result.update(status='passed' if not failures else 'failed', completed_beijing=now(),
                  inventory_after=final_inventory, inventory_unchanged=first_inventory == final_inventory,
                  directory_metadata_files=[r['name'] for r in final_inventory if not r['name'].lower().endswith('.csv')],
                  totals=dict(shards=50, bytes=sum(r['bytes'] for r in result['files']),
                              rows=sum(r['rows'] for r in result['files']),
                              prior_shards=30, prior_all_identities_match=all(r['matches_previous_identity'] for r in old),
                              newly_registered_shards=20, newly_registered_rows=sum(r['rows'] for r in new),
                              newly_registered_bytes=sum(r['bytes'] for r in new),
                              new_shards_usage='31..50 remain unused; await remaining promised data and metadata for final same-package acceptance'),
                  failures=failures,
                  limitations='Hash/header/row-count/stability registration establishes file identity only; it does not certify uniformity, generator seed, architecture provenance, label correctness, or independence.')
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open('x', encoding='utf-8') as f:
        json.dump(result, f, ensure_ascii=False, indent=2)
        f.write('\n')
    print(json.dumps(dict(status=result['status'], output=str(output), sha256=file_sha(output), totals=result['totals'])), flush=True)
    if failures:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
