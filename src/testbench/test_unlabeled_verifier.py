import hashlib
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]

class OutputVerifier(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.area=tempfile.TemporaryDirectory()
        cls.folder=Path(cls.area.name);cls.exe=cls.folder/'verify'
        subprocess.run(['g++','-O2','-std=c++17','-DSCORE_LINUX_SHA256',str(ROOT/'tools/verify_unlabeled_output.cpp'),'-o',str(cls.exe)],check=True)
    @classmethod
    def tearDownClass(cls):cls.area.cleanup()
    def verify(self,request,output):
        (self.folder/'request').write_bytes(request);(self.folder/'output').write_bytes(output)
        return subprocess.run([self.exe,self.folder/'request',self.folder/'output'],capture_output=True,text=True)
    def test_valid_format(self):
        q=b'From,To\r\nSRB_9_125/ZSEA[0], SRB_10_125/ISEA[0]\r\n'
        p=b'From,To,delay\nSRB_9_125/ZSEA[0], SRB_10_125/ISEA[0],78\n'
        r=self.verify(q,p);self.assertEqual(r.returncode,0,r.stderr)
        self.assertIn(hashlib.sha256(p).hexdigest(),r.stdout)
    def test_reject_corruption(self):
        q=b'From,To\na,b\nc,d\n'
        for rows in [b'c,d,1\na,b,2\n',b'a,b,1\n',b'a,b,1\nc,d,2\ne,f,3\n',b'a,b,-1\nc,d,2\n',b'a,b,1x\nc,d,2\n',b'a,b,2147483648\nc,d,2\n',b'a,b,1\nc,d,2']:
            with self.subTest(rows=rows):self.assertNotEqual(self.verify(q,b'From,To,delay\n'+rows).returncode,0)

if __name__=='__main__':unittest.main()
