"""Serve a fresh NTFS scratch image as a WSL block device over local loopback.

The filesystem is formatted before connecting. The helper has one already
selected backing file, supplies no paths over the socket and never accepts
network connections on Windows.
"""
import errno
import os
import queue
import secrets
import socket
import struct
import subprocess
import sys
import threading
import time
from contextlib import contextmanager
from pathlib import Path

HEADER = struct.Struct("!II8sQI")
REPLY = struct.Struct("!II8s")


def serve(image, port):
    token = os.read(sys.stdin.fileno(), 32)
    if len(token) != 32:
        raise ValueError("scratch handshake missing")
    with open(image, "r+b", buffering=0) as disk, socket.create_connection(("127.0.0.1", port), timeout=15) as conn:
        length = os.fstat(disk.fileno()).st_size
        # A quiet mounted volume is valid during computation or cached scoring.
        # Parent-pipe EOF cancels the helper, while NBD limits in-flight requests.
        conn.settimeout(None)
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        conn.sendall(token)
        pending = queue.Queue()
        def cancel_on_parent_exit():
            os.read(sys.stdin.fileno(), 1)
            try:
                conn.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            # Windows can leave another thread blocked after socket shutdown.
            # EOF arrives after clean unmount/disconnect, or after parent loss.
            # Both cases must release every native handle immediately.
            os._exit(0)
        threading.Thread(target=cancel_on_parent_exit, daemon=True).start()
        def receive():
            try:
                with conn.makefile("rb", buffering=256 << 10) as inp:
                    while header := inp.read(HEADER.size):
                        magic, op, cookie, offset, size = HEADER.unpack(header)
                        if magic != 0x25609513 or offset + size > length or size > 16 << 20:
                            raise ValueError("invalid scratch block request")
                        if op == 2:
                            break
                        payload = inp.read(size) if op == 1 else None
                        if payload is not None and len(payload) != size:
                            raise EOFError("short disk write request")
                        pending.put((op, cookie, offset, size, payload))
            except Exception as exc:
                pending.put(exc)
            finally:
                pending.put(None)
        threading.Thread(target=receive, daemon=True).start()
        while request := pending.get():
            if isinstance(request, Exception):
                raise request
            op, cookie, offset, size, payload = request
            data = b""
            error = 0
            try:
                if op == 0:  # NBD_CMD_READ
                    disk.seek(offset)
                    data = disk.read(size)
                    if len(data) != size:
                        raise OSError(errno.EIO, "short disk read")
                elif op == 1:  # NBD_CMD_WRITE
                    disk.seek(offset)
                    if disk.write(payload) != size:
                        raise OSError(errno.EIO, "short disk write")
                elif op == 3:  # NBD_CMD_FLUSH
                    os.fsync(disk.fileno())
                else:
                    error = errno.EOPNOTSUPP
            except OSError as exc:
                error = exc.errno or errno.EIO
            conn.sendall(REPLY.pack(0x67446698, error, cookie) + (data if not error else b""))


@contextmanager
def connect(image):
    import fcntl
    import host_io

    subprocess.run(["modprobe", "nbd"], check=True)
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(15)
        token = secrets.token_bytes(32)
        helper = subprocess.Popen(["py.exe", "-3", host_io.windows_path(Path(__file__).resolve()),
            host_io.windows_path(image), str(listener.getsockname()[1])], stdin=subprocess.PIPE)
        try:
            helper.stdin.write(token)
            helper.stdin.flush()
            conn, _ = listener.accept()
            with conn:
                conn.settimeout(10)
                if conn.recv(32, socket.MSG_WAITALL) != token:
                    raise ValueError("scratch peer mismatch")
                conn.settimeout(None)
                conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                with attached_device(conn, image.stat().st_size, fcntl.ioctl) as dev:
                    yield dev
        finally:
            helper.stdin.close()
            try:
                helper.wait(timeout=5)
            except subprocess.TimeoutExpired:
                helper.kill()
                helper.wait()
        if helper.returncode:
            raise RuntimeError("scratch file I/O helper exited unsuccessfully")


@contextmanager
def attached_device(conn, size, ioctl):
    # NBD_SET_SOCK claims an unused device atomically. Never format the device
    # or clear another user's connection. Disconnect only our successful claim.
    for node in sorted(Path("/sys/block").glob("nbd[0-9]*")):
        if (node / "pid").exists() or (node / "size").read_text().strip() != "0":
            continue
        dev = Path("/dev") / node.name
        fd = os.open(dev, os.O_RDWR)
        try:
            ioctl(fd, 0xab00, conn.fileno())
            break
        except OSError as exc:
            os.close(fd)
            if exc.errno not in (errno.EBUSY, errno.EINVAL):
                raise
    else:
        raise RuntimeError("no free WSL scratch block device")
    thread = None
    failed = []
    def run():
        try:
            ioctl(fd, 0xab03)  # NBD_DO_IT
        except OSError as exc:
            if exc.errno not in (errno.EPIPE, errno.ENOTCONN):
                failed.append(exc)
    try:
        ioctl(fd, 0xab01, 4096)  # NBD_SET_BLKSIZE
        ioctl(fd, 0xab07, size // 4096)
        ioctl(fd, 0xab0a, 1 | 4)  # HAS_FLAGS | SEND_FLUSH
        ioctl(fd, 0xab09, 60)
        thread = threading.Thread(target=run, daemon=True)
        thread.start()
        for _ in range(100):
            if (node / "pid").exists() and int((node / "size").read_text()) * 512 == size:
                break
            if not thread.is_alive():
                raise RuntimeError("scratch device failed to start")
            time.sleep(.01)
        else:
            raise RuntimeError("scratch device startup timeout")
        yield dev
    finally:
        try:
            if thread is not None and thread.is_alive():
                ioctl(fd, 0xab08)  # NBD_DISCONNECT
                thread.join(10)
        finally:
            try:
                ioctl(fd, 0xab04)  # NBD_CLEAR_SOCK
            finally:
                os.close(fd)
    if failed:
        raise failed[0]


if __name__ == "__main__":
    if sys.argv[1] == "--allocated":
        import ctypes
        from ctypes import wintypes
        high = wintypes.DWORD()
        allocated = ctypes.WinDLL("kernel32", use_last_error=True).GetCompressedFileSizeW
        allocated.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(wintypes.DWORD)]
        allocated.restype = wintypes.DWORD
        low = allocated(sys.argv[2], ctypes.byref(high))
        if low == 0xffffffff and ctypes.get_last_error():
            raise ctypes.WinError(ctypes.get_last_error())
        print((high.value << 32) | low)
    else:
        serve(sys.argv[1], int(sys.argv[2]))
