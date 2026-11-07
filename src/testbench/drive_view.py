"""Use a larger WSL transfer size for the same Windows regular files."""
import os
import re
import subprocess
import tempfile
from contextlib import contextmanager
from pathlib import Path


@contextmanager
def estimator_paths(request, output, job):
    """A private mount lives only for this worker. Other jobs keep their mount."""
    original = (request, output)
    job["estimator_io"] = job.get("storage", "workspace")
    if job["estimator_io"] not in ("workspace", "workspace-compressed") or not hasattr(os, "unshare"):
        yield original
        return

    # Only remount an actual Windows drive root. An ext4 volume, a bind mount
    # of a subdirectory, or inputs and outputs on different drives stay as-is.
    def view(path):
        return subprocess.check_output(
            ["findmnt", "-T", str(path), "-nro", "TARGET,SOURCE,FSTYPE,FSROOT"],
            text=True).strip().split()

    try:
        mount = view(request)
        if mount != view(output.parent) or len(mount) != 4:
            yield_original = True
        else:
            target, source, kind, fsroot = mount
            yield_original = (kind != "9p" or fsroot != "/" or
                              not re.fullmatch(r"[A-Za-z]:(?:\\|\\x5c)?", source))
    except (OSError, subprocess.CalledProcessError):
        yield_original = True
    if yield_original:
        yield original
        return

    # Never recursively clean a directory used as a view of the host drive.
    alias = Path(tempfile.mkdtemp(prefix="rd-drive-view-"))
    try:
        mounted = False
        try:
            try:
                os.unshare(os.CLONE_NEWNS)
                subprocess.run(["mount", "--make-rprivate", "/"], check=True, capture_output=True)
                subprocess.run(["mount", "-t", "drvfs", source[:2], alias, "-o",
                                "msize=262144,cache=loose,noatime"], check=True, capture_output=True)
                mounted = True
                mapped = tuple(alias / path.relative_to(target) for path in original)
                if (request.stat().st_ino != mapped[0].stat().st_ino or
                        request.stat().st_size != mapped[0].stat().st_size):
                    raise ValueError("WSL 别名未指向同一请求文件")
                options = subprocess.check_output(["findmnt", "-no", "OPTIONS", "-T", alias],
                                                  text=True)
                job["estimator_io"] = "drvfs"
                job["estimator_msize"] = int(re.search(r"(?:^|,)msize=(\d+)", options)[1])
                job["estimator_cache"] = "loose"
            except (OSError, subprocess.CalledProcessError, ValueError) as exc:
                job["mount_fallback"] = str(exc)
                mapped = original
            yield mapped
        finally:
            if mounted:
                subprocess.run(["umount", alias], check=True)
    finally:
        if not alias.is_mount():
            alias.rmdir()
