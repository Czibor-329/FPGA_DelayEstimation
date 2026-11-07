"""Run with wsl --exec python3 -m unittest discover -s src/testbench -p test_fast_verification.py."""
import hashlib
import json
import math
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

import host_io
import linux_score
import repeat_score
from bench import HOME, helper


@unittest.skipUnless(host_io.supported(HOME), 'requires Python on a Windows drive shared with WSL')
class FastVerificationTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(dir=HOME / 'bin')
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def test_unchanged_and_modified_request(self):
        path = self.root / 'request.csv'
        record = self.root / 'verification.json'
        path.write_bytes(b'A,B\n')
        stamp = path.stat()
        manifest = {'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
        for run, method in enumerate(('sha256', 'ntfs-usn')):
            with host_io.verified_request(path, manifest, record, str(run)) as info:
                if not info['token']:
                    self.skipTest('volume has no accessible NTFS change journal')
                self.assertEqual(info['method'], method)
                self.assertEqual(info['sha256'], manifest['sha256'])
                self.assertEqual(path.read_bytes(), b'A,B\n')
                with self.assertRaises(OSError):
                    path.write_bytes(b'B,A\n')
        path.write_bytes(b'B,A\n')
        os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        with host_io.verified_request(path, manifest, record, 'changed') as info:
            self.assertEqual(info['method'], 'sha256')
            self.assertNotEqual(info['sha256'], manifest['sha256'])

    def test_full_scorer_and_corrupt_predictions(self):
        fast = host_io.scorer(HOME)
        if not fast:
            self.skipTest('Windows C++ compiler unavailable')
        legacy = helper('score-buffered', 'score_output.cpp', ['-DSCORE_BUFFER_BYTES=8388608'])
        gold, actual = self.root / 'gold.csv', self.root / 'actual.csv'
        # Cross a read-buffer boundary within a row, and at least one worker
        # boundary between rows. CRLF and the unterminated last row are valid.
        prefix = b'From,To,delay\r\n' + b'A' * ((2 << 20) - 24) + b',B,'
        gold.write_bytes(prefix + b'0007\n' + b'x,y,0\r\n' * 300000 + b'c,d,1234')
        actual.write_bytes(prefix + b'8\r\n' + b'x,y,2\n' * 300000 + b'c,d,1199')
        cmd = [fast, host_io.windows_path(gold), host_io.windows_path(actual)]
        reference = json.loads(subprocess.check_output([legacy, gold, actual]))
        score = json.loads(subprocess.check_output(cmd))
        self.assertEqual(score.pop('output_sha256'), hashlib.sha256(actual.read_bytes()).hexdigest())

        def compare(left, right):
            if isinstance(left, dict):
                self.assertEqual(left.keys(), right.keys())
                for key in left:
                    compare(left[key], right[key])
            elif isinstance(left, float):
                self.assertTrue(math.isclose(left, right, rel_tol=2e-15, abs_tol=2e-13))
            else:
                self.assertEqual(left, right)

        compare(reference, score)
        with tempfile.TemporaryDirectory(dir='/tmp') as native:
            folder = Path(native)
            prediction = folder / 'prediction.csv'
            prediction.write_bytes(actual.read_bytes())

            def monitored(cmd, phase, watched, log, output, progress):
                with output.open('wb') as out:
                    subprocess.run(cmd, stdout=out, check=True)

            linux_score.run(HOME, gold, prediction, folder, monitored, {})
            linux = json.loads((folder / 'score.json').read_text())
            self.assertEqual(linux.pop('output_sha256'), hashlib.sha256(actual.read_bytes()).hexdigest())
            compare(reference, linux)
        good = actual.read_bytes()
        for bad in (good + b'\nextra,row,3', good[:-1] + b'x', good.replace(b'c,d,', b'd,c,'),
                    good.rsplit(b'\n', 1)[0], good + b'\x1a', good.replace(b'From,To', b'X,Y', 1)):
            actual.write_bytes(bad)
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)

    def test_compact_source_identity_order_and_corruption(self):
        with tempfile.TemporaryDirectory(dir=HOME/'inputs') as dataset, tempfile.TemporaryDirectory(dir='/tmp') as tmp:
            source, folder = Path(dataset), Path(tmp)
            gold, request = source/'gold.csv', source/'request.csv'
            pred = folder/'prediction.csv'
            request.write_bytes(b'From,To\n' + b'A,B\n' * 262144 + b'C,D\n')
            gold.write_bytes(b'From,To,delay\r\n' + b'A,B,12\r\n' * 262144 + b'C,D,100002')
            pred.write_bytes(b'From,To,delay\n' + b'A,B,13\n' * 262144 + b'C,D,100000')
            sha = hashlib.sha256(request.read_bytes()).hexdigest()
            (source/'manifest.json').write_text(json.dumps(dict(rows=262145, sha256=sha)))
            metadata = dict(id='verifier-test', dataset=source.name, rows=262145, request_sha256=sha)

            def monitor(cmd, phase, watched, log, output, progress):
                with output.open('wb') as out, log.open('ab') as err:
                    subprocess.run(cmd, stdout=out, stderr=err, check=True)
            linux_score.run(HOME, gold, pred, folder, monitor, metadata.copy())
            baseline = json.loads((folder/'score.json').read_text())
            for expected in ('prepared', 'verified', 'prepared'):
                job = dict(metadata, gold_mode='compact')
                linux_score.run(HOME, gold, pred, folder, monitor, job)
                self.assertEqual(job.get('compact_cache'), expected, job)
                result = json.loads((folder/'score.json').read_text())
                self.assertEqual(result.pop('query_verification'), 'ordered-block-sha256')
                self.assertEqual(result, baseline)
                if expected == 'verified':
                    cached = source/'gold-labels-v1.bin'
                    stamp = cached.stat()
                    with cached.open('r+b') as fp:
                        fp.seek(-1, 2)
                        fp.write(b'\xff')
                    os.utime(cached, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
            pred.write_bytes(pred.read_bytes().replace(b'C,D,100000', b'D,C,100000'))
            job = dict(metadata, gold_mode='compact')
            with self.assertRaises(subprocess.CalledProcessError):
                linux_score.run(HOME, gold, pred, folder, monitor, job)
            self.assertIn('compact_fallback', job)

    def test_ordered_reduction_and_failure_broadcast(self):
        # More than a full ring tests slot recycling and preserves every
        # floating-point accumulation across several varying delay buckets.
        fast = linux_score.scorer(HOME)
        legacy = helper('score-buffered', 'score_output.cpp', ['-DSCORE_BUFFER_BYTES=8388608'])
        with tempfile.TemporaryDirectory(dir='/tmp') as tmp:
            folder = Path(tmp)
            gold, pred, index = folder/'gold.csv', folder/'pred.csv', folder/'gold.bin'
            rows = 5 * 262144 + 17
            labels = (0, 12, 997, 1200, 3999, 6000, 65537)
            def content(delta):
                pattern = b''.join(f'A,B,{value + delta:06d}\n'.encode() for value in labels)
                return b'From,To,delay\n' + (pattern * (rows // len(labels) + 1))[:rows * 11]
            gold.write_bytes(content(0))
            good = content(1)
            pred.write_bytes(good)
            expected = json.loads(subprocess.check_output([legacy, gold, pred], timeout=10))
            subprocess.run([fast, '--pack-gold', gold, index], stdout=subprocess.DEVNULL,
                           check=True, timeout=10)
            commands = ([fast, gold, pred], [fast, '--compact', index, pred])
            for command in commands:
                actual = json.loads(subprocess.check_output(command, timeout=10))
                self.assertEqual(actual.pop('output_sha256'), hashlib.sha256(good).hexdigest())
                actual.pop('query_verification', None)
                self.assertEqual(actual, expected)
                # Early and late worker failures must wake later ordered
                # reducers; each command is bounded to expose deadlocks.
                for block in (0, 1, 3, 5):
                    bad = bytearray(good)
                    bad[len(b'From,To,delay\n') + block * 262144 * 11 + 9] = ord('x')
                    pred.write_bytes(bad)
                    result = subprocess.run(command, capture_output=True, timeout=10)
                    self.assertNotEqual(result.returncode, 0)
                pred.write_bytes(good)
            # A main-reader exception also broadcasts before future teardown.
            index.write_bytes(index.read_bytes()[:-1])
            result = subprocess.run(commands[1], capture_output=True, timeout=10)
            self.assertNotEqual(result.returncode, 0)

    def test_repeat_requires_same_output_and_verified_first_score(self):
        source = self.root/'first'
        target = self.root/'second'
        source.mkdir()
        target.mkdir()
        gold = self.root/'gold.csv'
        pred = self.root/'pred.csv'
        gold.write_bytes(b'From,To,delay\nX,Y,10\n')
        pred.write_bytes(gold.read_bytes())
        def sha(path):
            return hashlib.sha256(path.read_bytes()).hexdigest()
        with host_io.hold('--hold', host_io.windows_path(gold)) as token:
            if not token:
                self.skipTest('volume has no accessible NTFS change journal')
            common = dict(dataset='U1M', rows=1, package_sha256='a'*64, request_sha256='b'*64,
                          gold_ntfs=token, scorer_sha256='c'*64)
            reference = source/'score.json'
            reference.write_text(json.dumps(dict(rows=1, all_query_fields_match=True,
                                      accuracy=100, output_sha256=sha(pred))))
            record = dict(common, kind='test', state='done', accuracy=100, output_bytes=pred.stat().st_size,
                          output_sha256=sha(pred), score_sha256=sha(reference), scorer_backend='windows-native')
            (source/'status.json').write_text(json.dumps(record))
        def try_repeat(**changes):
            job = dict(common, repeat_of='first', id='second', scoring_executed=True)
            job.update(changes)
            ok = repeat_score.reuse(job, self.root, target, self.root, gold, pred, sha)
            self.assertEqual(ok, not job['scoring_executed'])
            return ok, job
        ok, job = try_repeat()
        self.assertTrue(ok)
        self.assertEqual(job['gold_sha256'], sha(gold))
        self.assertEqual((target/'score.json').read_bytes(), reference.read_bytes())
        self.assertFalse(try_repeat(scorer_sha256='d'*64)[0])
        self.assertFalse(try_repeat(package_sha256='e'*64)[0])
        pred.write_bytes(pred.read_bytes().replace(b'10', b'11'))
        self.assertFalse(try_repeat()[0])
        pred.write_bytes(gold.read_bytes())
        reference.write_text(reference.read_text()+' ')
        self.assertFalse(try_repeat()[0])
