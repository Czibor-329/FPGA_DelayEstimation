"""Verify a Linux-side prediction without copying it or the full gold file."""
import hashlib
import os
import subprocess
from pathlib import Path

import host_io


def scorer(home):
    import fcntl
    with (home / "bin" / ".score-linux-parallel.lock").open("a") as build_lock:
        fcntl.flock(build_lock, fcntl.LOCK_EX)
        source = home.parent / 'tools' / 'score_output.cpp'
        exe = home / 'bin' / 'score-linux-parallel'
        deps = (source, Path(__file__), *(source.with_name(n) for n in
                ('score_rows.hpp', 'score_sha256.hpp', 'score_compact.hpp')))
        if not exe.exists() or exe.stat().st_mtime_ns < max(p.stat().st_mtime_ns for p in deps):
            flags = ['-mpopcnt'] if 'popcnt' in Path('/proc/cpuinfo').read_text() else []
            tmp = exe.with_suffix('.new')
            subprocess.run(['g++', '-O3', '-std=c++17', '-pthread', '-DSCORE_ROW_VIEWS',
                            '-DSCORE_PARALLEL', '-DSCORE_LINUX_SHA256', *flags, source, '-o', tmp], check=True)
            tmp.replace(exe)
        return exe


def run(home, gold, prediction, folder, monitored, job):
    exe = scorer(home)
    with exe.open('rb') as binary:
        job['scorer_sha256'] = hashlib.file_digest(binary, 'sha256').hexdigest()
    log = folder / 'run.log'
    progress = prediction.parent / 'score.progress'

    def measure(input_file, compact=False):
        monitored([exe, *(['--compact'] if compact else []), input_file, prediction, '--progress', progress],
                  '评分', gold, log, folder / 'score.json', progress)

    if job.get('gold_mode') == 'compact':
        import compact_gold
        try:
            with compact_gold.index(home, gold, job) as cached:
                job['scorer_backend'] = 'linux-parallel-compact-gold'
                measure(cached, compact=True)
                return
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
            job['compact_fallback'] = str(exc)
    if not host_io.supported(gold):
        job['scorer_backend'] = 'linux-parallel'
        measure(gold)
        return
    job['scorer_backend'] = 'linux-parallel-windows-gold'
    cmd = ['py.exe', '-3', host_io.windows_path(Path(host_io.__file__).resolve()),
           '--stream', host_io.windows_path(gold)]
    with log.open('ab') as err, subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=err) as feed:
        try:
            measure(f'/proc/{os.getpid()}/fd/{feed.stdout.fileno()}')
        finally:
            feed.stdout.close()
        if feed.wait() != 0:
            raise ValueError('Windows 黄金文件读取失败，详见 run.log')
