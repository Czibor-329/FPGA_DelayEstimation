"""Verified, reusable regular-file cache on the WSL native filesystem."""
import hashlib
import shutil
import subprocess
import time
from pathlib import Path


def prepare(root, cache, request, gold, manifest, job, stage, read, save, identity):
    local = Path('/var/tmp/rd-eda-testbench') / hashlib.sha256(str(root).encode()).hexdigest()[:16]
    local.mkdir(parents=True, exist_ok=True)
    if subprocess.check_output(['findmnt', '-T', str(local), '-no', 'FSTYPE'], text=True).strip() != 'ext4':
        raise ValueError('WSL 本地缓存必须位于 ext4')
    data = local / 'inputs' / job['dataset']
    data.mkdir(parents=True, exist_ok=True)
    record = cache / 'local-files.json'
    sources = [identity(request), identity(gold)]
    paths = [data / 'request.csv', data / 'gold.csv']
    try:
        previous = read(record)
        valid = (previous['sources'] == sources and previous['files'] == [identity(p) for p in paths]
                 and previous['request_sha256'] == manifest['sha256'])
    except (OSError, ValueError, KeyError):
        valid = False
    # Include temporary prediction, extracted package, and a 3 GiB host reserve.
    reserve = gold.stat().st_size + (3 << 30)
    needed = reserve + (0 if valid else sum(p.stat().st_size for p in (request, gold)))
    free = min(shutil.disk_usage(local).free, shutil.disk_usage('/mnt/c').free)
    if free < needed:
        raise ValueError(f'WSL 本地缓存空间不足，需要 {needed / 2**30:.1f} GiB，可用 {free / 2**30:.1f} GiB')
    start = time.monotonic()
    if not valid:
        hashes = []
        for source, target in zip((request, gold), paths):
            before = identity(source)
            partial = target.with_suffix('.partial')
            h = hashlib.sha256()
            try:
                with source.open('rb') as inp, partial.open('wb') as out:
                    while chunk := inp.read(8 << 20):
                        out.write(chunk)
                        h.update(chunk)
                        stage('准备本地缓存', inp.tell() / before[0])
                if identity(source) != before:
                    raise ValueError('复制期间源数据发生变化')
                hashes.append(h.hexdigest())
                if source == request and hashes[-1] != manifest['sha256']:
                    raise ValueError('本地请求缓存哈希不一致')
                partial.replace(target)
            finally:
                partial.unlink(missing_ok=True)
        save(record, dict(sources=sources, files=[identity(p) for p in paths],
                          request_sha256=hashes[0], gold_sha256=hashes[1], paths=list(map(str, paths))))
    job.update(local_cache_generated=not valid, local_cache_seconds=time.monotonic()-start,
               input_verification='verified-copy-and-unchanged-file-identities', local_cache=str(record.relative_to(root)))
    runs = local / 'runs'
    runs.mkdir(exist_ok=True)
    return paths[0], paths[1], runs
