"""Read NTFS files on the Windows side of WSL; estimator execution stays in Linux."""
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from contextlib import ExitStack, contextmanager
from pathlib import Path


def ntfs_token(path, handle):
    # USN changes on file writes even if the size and mtime are restored.
    # A recreated journal, replaced file, or changed volume invalidates the stamp.
    import ctypes
    from ctypes import wintypes
    try:
        result = subprocess.run(['fsutil.exe', 'usn', 'queryjournal', path.drive], capture_output=True)
        journal = re.search(rb'^Usn [^:\r\n]*\bID[ \t]*:[ \t]*(0x[0-9a-f]+)', result.stdout, re.I | re.M)
        # FSCTL_READ_FILE_USN_DATA, with a USN_RECORD_V2 response.
        versions = struct.pack('<HH', 2, 2)
        record = ctypes.create_string_buffer(4096)
        size = wintypes.DWORD()
        ok = ctypes.windll.kernel32.DeviceIoControl(wintypes.HANDLE(handle), 0x900eb, versions,
                        len(versions), record, len(record), ctypes.byref(size), None)
        if result.returncode == 0 and journal and ok and size.value >= 32:
            _, major, _, ref, _, usn = struct.unpack_from('<IHHQQq', record)
            if major != 2 or usn <= 0:
                return None
            stat = path.stat()
            return [stat.st_dev, stat.st_size, journal[1].decode('ascii').lower(), ref, usn]
    except OSError:
        pass
    return None


def locked_reader(path):
    import ctypes
    import msvcrt
    from ctypes import wintypes
    win = ctypes.WinDLL('kernel32', use_last_error=True)
    open_file = win.CreateFileW
    open_file.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                          wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    open_file.restype = wintypes.HANDLE
    # Keep a reader open which denies concurrent writes and replacement until the job exits.
    handle = open_file(str(path), 0x80000000, 1, None, 3, 0x08000000, None)
    if handle == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    return os.fdopen(msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY), 'rb')


def verify_and_hold(filename, expected, record_name, job_id, gold_name=None):
    import msvcrt
    path, record = Path(filename), Path(record_name)
    with ExitStack() as held:
        source = held.enter_context(locked_reader(path))
        if gold_name:
            gold = held.enter_context(locked_reader(Path(gold_name)))
        token = ntfs_token(path, msvcrt.get_osfhandle(source.fileno()))
        try:
            previous = json.loads(record.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            previous = {}
        if (isinstance(previous, dict) and token and token == previous.get('token') and expected == previous.get('sha256')
                and previous.get('hashed_in')):
            info = dict(previous, method='ntfs-usn')
        else:
            actual = hashlib.file_digest(source, 'sha256').hexdigest()
            info = dict(token=token, sha256=actual, hashed_in=job_id, method='sha256')
            if token and actual == expected:
                tmp = record.with_suffix('.new')
                tmp.write_text(json.dumps(info, indent=2), encoding='utf-8')
                tmp.replace(record)
        if gold_name:
            info['gold_token'] = ntfs_token(Path(gold_name), msvcrt.get_osfhandle(gold.fileno()))
        print(json.dumps(info), flush=True)
        sys.stdin.readline()


def windows_path(path):
    return subprocess.check_output(['wslpath', '-w', str(path)], text=True).strip()


def supported(path):
    if not (shutil.which('py.exe') and shutil.which('wslpath')):
        return False
    try:
        if subprocess.check_output(['findmnt', '-T', str(path), '-no', 'FSTYPE'], text=True).strip() != '9p':
            return False
        probe = subprocess.run(['py.exe', '-3', '-c', 'import hashlib;assert hasattr(hashlib, "file_digest")'],
                               capture_output=True)
        return probe.returncode == 0
    except (OSError, subprocess.CalledProcessError):
        return False


def digest(path):
    return subprocess.check_output(['py.exe', '-3', windows_path(Path(__file__).resolve()),
                                    windows_path(path)], text=True).strip()


def count_rows(path):
    return int(subprocess.check_output(['py.exe', '-3', windows_path(Path(__file__).resolve()),
                                       '--count-rows', windows_path(path)], text=True).strip())


def output_summary(path):
    return json.loads(subprocess.check_output(['py.exe', '-3', windows_path(Path(__file__).resolve()),
                                              '--output-summary', windows_path(path)], text=True))


def request_output_verifier(home):
    import fcntl
    source = home.parent/'tools/verify_unlabeled_output.cpp'
    path = home/'bin/verify-unlabeled-ntfs.exe'
    dependencies = [source, Path(__file__), source.with_name('score_rows.hpp'), source.with_name('score_sha256.hpp')]
    with (home/'bin/.verify-unlabeled.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not path.exists() or path.stat().st_mtime_ns < max(p.stat().st_mtime_ns for p in dependencies):
            temporary = path.with_name('verify-unlabeled-ntfs.new.exe')
            result = subprocess.run(['py.exe','-3',windows_path(Path(__file__).resolve()),'--compile',
                                     windows_path(source),windows_path(temporary)])
            if result.returncode:
                return None
            temporary.replace(path)
    return path


@contextmanager
def hold(*arguments):
    args = ['py.exe', '-3', windows_path(Path(__file__).resolve()), *arguments]
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        try:
            message = proc.stdout.readline()
            if not message:
                raise ValueError('无法锁定或校验 NTFS 请求文件')
            yield json.loads(message)
        finally:
            proc.stdin.close()


def verified_request(path, manifest, record, job_id, gold=None):
    args = ['--verify', windows_path(path), manifest['sha256'], windows_path(record), job_id]
    if gold is not None:
        args.append(windows_path(gold))
    return hold(*args)


def scorer(home):
    import fcntl
    with (home / "bin" / ".score-ntfs.lock").open("a") as build_lock:
        fcntl.flock(build_lock, fcntl.LOCK_EX)
        source = home.parent / 'tools' / 'score_output.cpp'
        path = home / 'bin' / 'score-ntfs.exe'
        dependencies = (Path(__file__), source, *(source.with_name(n) for n in
                        ('score_rows.hpp', 'score_sha256.hpp', 'score_compact.hpp')))
        if not path.exists() or path.stat().st_mtime_ns < max(p.stat().st_mtime_ns for p in dependencies):
            tmp = path.with_name('score-ntfs.new.exe')
            # A launcher on PATH can be incomplete (e.g. missing CRT headers).
            # Try installed Windows compilers before falling back to Linux.
            flags = ['-mpopcnt'] if 'popcnt' in Path('/proc/cpuinfo').read_text() else []
            result = subprocess.run(['py.exe', '-3', windows_path(Path(__file__).resolve()), '--compile',
                                     windows_path(source), windows_path(tmp), *flags])
            if result.returncode:
                return None
            tmp.replace(path)
        return path


if __name__ == '__main__':
    if sys.argv[1] in ('--count-rows', '--output-summary'):
        with open(sys.argv[2], 'rb') as source:
            header = source.readline()
            output_hash = hashlib.sha256(header)
            if not header.endswith(b'\n') or header.count(b',') != 2:
                raise ValueError('expected three-column prediction header')
            rows = 0
            last = b'\n'
            while chunk := source.read(16 << 20):
                if sys.argv[1] == '--output-summary':
                    output_hash.update(chunk)
                rows += chunk.count(b'\n')
                last = chunk[-1:]
            if last != b'\n':
                raise ValueError('prediction has an incomplete final line')
            print(json.dumps(dict(rows=rows, sha256=output_hash.hexdigest()))
                  if sys.argv[1] == '--output-summary' else rows)
    elif sys.argv[1] == '--verify':
        verify_and_hold(*sys.argv[2:])
    elif sys.argv[1] == '--hold':
        import msvcrt
        path = Path(sys.argv[2])
        with locked_reader(path) as fp:
            print(json.dumps(ntfs_token(path, msvcrt.get_osfhandle(fp.fileno()))), flush=True)
            sys.stdin.readline()
    elif sys.argv[1] == '--stream':
        with open(sys.argv[2], 'rb') as source:
            shutil.copyfileobj(source, sys.stdout.buffer, length=2 << 20)
    elif sys.argv[1] == '--compile':
        source, target, *flags = sys.argv[2:]
        for directory in os.get_exec_path():
            compiler = Path(directory) / 'g++.exe'
            if compiler.is_file():
                result = subprocess.run([compiler, '-static', '-O3', '-std=c++17', '-DSCORE_ROW_VIEWS',
                                         '-DSCORE_WINDOWS_SHA256', '-DSCORE_PARALLEL', *flags,
                                         source, '-o', target, '-lbcrypt', '-Wl,--no-insert-timestamp'],
                                        capture_output=True)
                if result.returncode == 0:
                    sys.exit(0)
        sys.exit(1)
    else:
        with open(sys.argv[1], 'rb') as source:
            print(hashlib.file_digest(source, 'sha256').hexdigest())
