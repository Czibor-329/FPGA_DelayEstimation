"""Optional verified label cache for full scoring with a Linux-side prediction."""
import fcntl
import hashlib
import json
import shutil
import subprocess
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

import host_io


def checksum(values):
    return hashlib.sha256(json.dumps(values, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


@contextmanager
def index(home, gold, job):
    cache = home / 'inputs' / job['dataset']
    if cache.resolve().parent != (home / 'inputs').resolve() or not host_io.supported(gold):
        raise ValueError('金标缓存需要已准备的 NTFS 数据集')
    request = cache / 'request.csv'
    manifest = json.loads((cache / 'manifest.json').read_text(encoding='utf-8'))
    if manifest['sha256'] != job['request_sha256'] or manifest['rows'] != job['rows']:
        raise ValueError('请求清单与本轮不一致')
    data = cache / 'gold-labels-v1.bin'
    meta = cache / 'gold-labels-v1.json'
    start = time.monotonic()
    with (cache / '.gold-labels.lock').open('a') as lock, host_io.verified_request(
            request, manifest, cache / 'request-verification.json', job['id'], gold) as check:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if check['sha256'] != manifest['sha256'] or not check['token'] or not check['gold_token']:
            raise ValueError('无法验证黄金或请求的 NTFS 身份')
        expected = dict(format=1, rows=manifest['rows'], request_sha256=check['sha256'],
                        input_token=check['token'], gold_token=check['gold_token'])
        try:
            prior = json.loads(meta.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            prior = {}
        signature = prior.pop('receipt_sha256', None) if isinstance(prior, dict) else None
        if (signature and checksum(prior) == signature and all(prior.get(k) == v for k, v in expected.items())
                and prior.get('gold_sha256') and prior.get('index_sha256') and data.is_file()):
            with host_io.hold('--hold', host_io.windows_path(data)) as token:
                if token and token == prior.get('index_token'):
                    job.update(compact_cache='verified', compact_index_sha256=prior['index_sha256'],
                               gold_sha256=prior['gold_sha256'], compact_prepare_seconds=time.monotonic()-start)
                    yield data
                    return
        packer = host_io.scorer(home)
        if not packer:
            raise ValueError('Windows 金标准备工具不可用')
        blocks = (manifest['rows'] + 262143) // 262144
        if shutil.disk_usage(cache).free < manifest['rows'] * 4 + blocks * 69 + (1 << 30):
            raise ValueError('精简金标缓存磁盘空间不足')
        with tempfile.TemporaryDirectory(dir=cache) as temp:
            partial = Path(temp) / data.name
            result = json.loads(subprocess.check_output([packer, '--pack-gold',
                                host_io.windows_path(gold), host_io.windows_path(partial)]))
            if result['request_sha256'] != expected['request_sha256'] or result['rows'] != expected['rows']:
                raise ValueError('金标生成的规范请求 SHA 或行数与原请求不符')
            partial.replace(data)
        with host_io.hold('--hold', host_io.windows_path(data)) as token:
            if not token:
                raise ValueError('无法验证精简金标的 NTFS 身份')
            cache_hash = host_io.digest(data)
            if cache_hash != result['index_sha256']:
                raise ValueError('重新读取的金标缓存 SHA 与写入字节不一致')
            receipt = dict(expected, gold_sha256=result['gold_sha256'], index_sha256=cache_hash,
                           index_token=token, index_bytes=data.stat().st_size, prepared_in=job['id'])
            receipt['receipt_sha256'] = checksum(receipt)
            tmp = meta.with_suffix('.new')
            tmp.write_text(json.dumps(receipt, indent=2), encoding='utf-8')
            tmp.replace(meta)
            job.update(compact_cache='prepared', compact_index_sha256=cache_hash,
                       gold_sha256=result['gold_sha256'], compact_prepare_seconds=time.monotonic()-start)
            yield data
