"""Single-child CPU/RSS accounting and contest resource enforcement."""
import os
from pathlib import Path
import re
import signal
import subprocess
import time

POLICY = dict(memory_bytes=2_000_000_000, threads=1, wall_seconds=3600, cpu_seconds=3600)


def run(command, stdout, stderr, job, progress=lambda pid: None, limits=None):
    limits = dict(POLICY if limits is None else limits)
    job['resource_policy'] = limits
    proc = subprocess.Popen(command, stdout=stdout, stderr=stderr, start_new_session=True)
    start = time.monotonic()
    last_progress = 0
    usage = None
    failure = None
    ticks = os.sysconf('SC_CLK_TCK')
    try:
        while True:
            pid, status, result = os.wait4(proc.pid, os.WNOHANG)
            if pid:
                proc.returncode = os.waitstatus_to_exitcode(status)
                usage = result
                break
            now = time.monotonic()
            if now-start > limits['wall_seconds']:
                raise ValueError('估计器超过墙钟时限')
            try:
                status = Path(f'/proc/{proc.pid}/status').read_text()
                rss = re.search(r'^VmHWM:\s+(\d+) kB', status, re.M)
                threads = re.search(r'^Threads:\s+(\d+)', status, re.M)
                if rss:
                    peak = int(rss[1])*1024
                    job['sampled_peak_rss_bytes'] = max(job.get('sampled_peak_rss_bytes',0),peak)
                    if peak > limits['memory_bytes']:
                        raise ValueError('估计器超过 RSS 内存上限')
                if threads:
                    count = int(threads[1])
                    job['sampled_max_threads'] = max(job.get('sampled_max_threads',0),count)
                    if count > limits['threads']:
                        raise ValueError('估计器违反单线程限制')
                children = Path(f'/proc/{proc.pid}/task/{proc.pid}/children').read_text().strip()
                if children:
                    raise ValueError('估计器创建了子进程')
                fields = Path(f'/proc/{proc.pid}/stat').read_text().rsplit(')',1)[1].split()
                if (int(fields[11])+int(fields[12]))/ticks > limits['cpu_seconds']:
                    raise ValueError('估计器超过 CPU 时限')
            except (FileNotFoundError, ProcessLookupError):
                pass
            if now-last_progress >= .4:
                progress(proc.pid)
                last_progress = now
            time.sleep(.02)
        if proc.returncode:
            raise ValueError(f'运行估计器失败，退出码 {proc.returncode}，详见 run.log')
    except BaseException as error:
        failure = error
    finally:
        if proc.returncode is None:
            try: os.killpg(proc.pid,signal.SIGKILL)
            except ProcessLookupError: pass
            _, status, usage = os.wait4(proc.pid,0)
            proc.returncode = os.waitstatus_to_exitcode(status)
        job['wall'] = time.monotonic()-start
        if usage is not None:
            job['cpu'] = usage.ru_utime+usage.ru_stime
            job['process_peak_rss_bytes'] = usage.ru_maxrss*1024
            job['resource_accounting'] = 'wait4-single-process'
            if not failure and job['process_peak_rss_bytes'] > limits['memory_bytes']:
                failure = ValueError('估计器全生命周期峰值 RSS 超过内存上限')
            if not failure and job['cpu'] > limits['cpu_seconds']:
                failure = ValueError('估计器超过 CPU 时限')
        if not failure and job['wall'] > limits['wall_seconds']:
            failure = ValueError('估计器超过墙钟时限')
        job['resource_limits_passed'] = failure is None
    if failure:
        raise failure
