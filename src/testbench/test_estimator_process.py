import os
import subprocess
import sys
import unittest
from estimator_process import run, POLICY

class ProcessLimits(unittest.TestCase):
    def execute(self, code, **limits):
        job={}
        with open(os.devnull,'wb') as sink:
            run([sys.executable,'-c',code],sink,sink,job,limits=dict(POLICY,**limits))
        return job
    def test_normal_and_final_peak(self):
        j=self.execute('x=bytearray(20_000_000);print(len(x))')
        self.assertGreater(j['process_peak_rss_bytes'],20_000_000)
        self.assertGreater(j['cpu'],0)
        self.assertTrue(j['resource_limits_passed'])
    def test_memory(self):
        with self.assertRaisesRegex(ValueError,'内存'):
            self.execute('import time;x=bytearray(20_000_000);time.sleep(.15)',memory_bytes=15_000_000)
    def test_transient_memory_peak(self):
        with self.assertRaisesRegex(ValueError,'内存'):
            self.execute('x=bytearray(20_000_000);del x',memory_bytes=15_000_000)
    def test_threads(self):
        with self.assertRaisesRegex(ValueError,'单线程'):
            self.execute('import threading,time;t=threading.Thread(target=lambda:time.sleep(.2));t.start();t.join()')
    def test_timeout(self):
        with self.assertRaisesRegex(ValueError,'时限'):
            self.execute('import time;time.sleep(10)',wall_seconds=.08)
    def test_cpu_timeout(self):
        with self.assertRaisesRegex(ValueError,'CPU 时限'):
            self.execute('while True: pass',cpu_seconds=.03)
    def test_child_process(self):
        with self.assertRaisesRegex(ValueError,'子进程'):
            self.execute('import subprocess,sys,time;p=subprocess.Popen([sys.executable,"-c","import time;time.sleep(10)"]);time.sleep(10)')
    def test_exit(self):
        with self.assertRaisesRegex(ValueError,'退出码 7'):
            self.execute('raise SystemExit(7)')

if __name__=='__main__':unittest.main()
