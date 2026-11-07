"""A per-job compressed Linux volume backed by one disposable NTFS sparse file."""
from contextlib import contextmanager
from pathlib import Path
import shutil
import subprocess
import tempfile

import host_io
import scratch_device


@contextmanager
def prediction(directory, alias, expected_bytes, job):
    mkfs = shutil.which("mkfs.btrfs") or Path(__file__).resolve().parents[2] / "testbench/bin/mkfs.btrfs"
    if not Path(mkfs).is_file():
        raise ValueError("压缩普通文件模式需要 WSL 的 mkfs.btrfs")
    if job.get("estimator_io") != "drvfs":
        raise ValueError("压缩普通文件模式需要 WSL 私有挂载与 NTFS 工作区")
    mount = Path(tempfile.mkdtemp(prefix="rd-output-"))
    try:
        # Only format a newly created regular file. mkfs checks that it is blank.
        backing = directory / "prediction.btrfs"
        image = alias / backing.name
        with backing.open("xb"):
            pass
        try:
            subprocess.run(["fsutil.exe", "sparse", "setflag", host_io.windows_path(backing)],
                           check=True, capture_output=True)
            with image.open("r+b") as sparse:
                size = max(512 << 20, expected_bytes + (expected_bytes >> 2) + (512 << 20))
                sparse.truncate((size + 4095) & ~4095)
            subprocess.run([mkfs, "--nodiscard", "-q", "-m", "single", image], check=True)
            with scratch_device.connect(backing) as device:
                subprocess.run(["mount", "-t", "btrfs", "-o",
                                "compress-force=zstd:1,noatime,nodev,noexec,nosuid", device, mount],
                               check=True)
                try:
                    job["prediction_storage"] = "btrfs-zstd:1-nbd"
                    yield mount / "prediction.csv"
                finally:
                    subprocess.run(["umount", mount], check=True)
            job["scratch_allocated_bytes"] = int(subprocess.check_output(
                ["py.exe", "-3", host_io.windows_path(Path(scratch_device.__file__).resolve()),
                 "--allocated", host_io.windows_path(backing)], text=True))
        finally:
            backing.unlink(missing_ok=True)
    finally:
        if not mount.is_mount():
            mount.rmdir()
