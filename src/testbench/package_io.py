"""Extract NTFS submission ZIPs on Windows while keeping Linux as a fallback."""
from pathlib import Path, PurePosixPath
import stat
import subprocess
import sys
import zipfile


def checked_entries(archive, destination):
    """Validate every member before writing any of them on either platform."""
    root = Path(destination).resolve()
    for entry in archive.infolist():
        name = entry.filename.replace("\\", "/")
        parts = PurePosixPath(name).parts
        if (not parts or name.startswith("/") or ":" in name or ".." in parts
                or stat.S_ISLNK(entry.external_attr >> 16)
                or any(p.rstrip(" .") != p for p in parts)
                or not (root / name).resolve().is_relative_to(root)):
            raise ValueError("提交包路径无效: " + entry.filename)


def extract_direct(package, destination):
    with zipfile.ZipFile(package) as archive:
        checked_entries(archive, destination)
        # ZipExtFile checks CRC at EOF; extractall reads every member completely.
        archive.extractall(destination)


def extract(package, destination, windows_native=False):
    if windows_native:
        import host_io
        try:
            command = ["py.exe", "-3", host_io.windows_path(Path(__file__).resolve()),
                       "--extract", host_io.windows_path(package), host_io.windows_path(destination)]
            result = subprocess.run(command, capture_output=True, text=True, errors="replace")
        except (OSError, subprocess.CalledProcessError):
            # No helper process started, so the original Linux path remains safe.
            pass
        else:
            if result.returncode:
                raise ValueError("Windows 提交包提取失败: " + (result.stderr or result.stdout).strip())
            return "windows-native"
    extract_direct(package, destination)
    return "linux"


def self_test():
    import tempfile
    import struct
    from types import SimpleNamespace
    import unittest
    from unittest.mock import patch

    class ExtractionTests(unittest.TestCase):
        def setUp(self):
            self.temporary = tempfile.TemporaryDirectory()
            self.addCleanup(self.temporary.cleanup)
            self.root = Path(self.temporary.name)
            self.package = self.root / "sample.zip"
            self.output = self.root / "output"
            self.output.mkdir()

        def test_normal(self):
            with zipfile.ZipFile(self.package, "w") as archive:
                archive.writestr("bin/", b"")
                archive.writestr("bin/estimate", b"executable")
            extract_direct(self.package, self.output)
            self.assertEqual((self.output / "bin/estimate").read_bytes(), b"executable")

        def test_invalid_paths(self):
            for name in ("../outside", "/absolute", "C:/absolute", "C:relative",
                         "bin\\..\\outside", "\\\\server\\share", "bin/file:stream",
                         "bin/../outside", "bin./file"):
                with self.subTest(name=name):
                    with zipfile.ZipFile(self.package, "w") as archive:
                        archive.writestr("valid", b"must not be written")
                        archive.writestr(name, b"invalid")
                    with self.assertRaises(ValueError):
                        extract_direct(self.package, self.output)
                    self.assertFalse((self.output / "valid").exists())

        def test_symlink(self):
            entry = zipfile.ZipInfo("bin/link")
            entry.create_system = 3
            entry.external_attr = (stat.S_IFLNK | 0o777) << 16
            with zipfile.ZipFile(self.package, "w") as archive:
                archive.writestr(entry, b"../../outside")
            with self.assertRaises(ValueError):
                extract_direct(self.package, self.output)

        def test_crc(self):
            with zipfile.ZipFile(self.package, "w", compression=zipfile.ZIP_STORED) as archive:
                archive.writestr("bin/estimate", b"0123456789")
            data = bytearray(self.package.read_bytes())
            filename_size, extra_size = struct.unpack_from("<HH", data, 26)
            data[30 + filename_size + extra_size] ^= 1
            self.package.write_bytes(data)
            with self.assertRaises(zipfile.BadZipFile):
                extract_direct(self.package, self.output)

        def test_unavailable_native_falls_back(self):
            with zipfile.ZipFile(self.package, "w") as archive:
                archive.writestr("bin/estimate", b"executable")
            with patch.dict(sys.modules, {"host_io": SimpleNamespace(windows_path=str)}):
                with patch.object(subprocess, "run", side_effect=OSError("unavailable")):
                    self.assertEqual(extract(self.package, self.output, True), "linux")
            self.assertEqual((self.output / "bin/estimate").read_bytes(), b"executable")

        def test_native_rejection_does_not_fall_back(self):
            with zipfile.ZipFile(self.package, "w") as archive:
                archive.writestr("bin/estimate", b"must not be written")
            failure = subprocess.CompletedProcess([], 2, stdout="", stderr="CRC rejected")
            with patch.dict(sys.modules, {"host_io": SimpleNamespace(windows_path=str)}):
                with patch.object(subprocess, "run", return_value=failure):
                    with self.assertRaisesRegex(ValueError, "CRC rejected"):
                        extract(self.package, self.output, True)
            self.assertFalse((self.output / "bin/estimate").exists())

    result = unittest.TextTestRunner().run(unittest.defaultTestLoader.loadTestsFromTestCase(ExtractionTests))
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        raise SystemExit(self_test())
    if len(sys.argv) != 4 or sys.argv[1] != "--extract":
        raise SystemExit("Expected --extract PACKAGE DESTINATION or --self-test")
    try:
        extract_direct(Path(sys.argv[2]), Path(sys.argv[3]))
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(2)
