import unittest, tempfile, zipfile, json, io, contextlib
from pathlib import Path
from unittest.mock import patch
import verify

LIVE=b'Live: Think XX01-1004015\r\nApp links 1 peer 3 controller link 3\n'
DATA=b"ERG watts 134\nTRAINER REPLY b'800501'\n209 26.26 km/h 68.0 rpm 131 W 1 links\n"
class Port:
    def __init__(self,data):
        self.serial=self
        self.data=data
        self.closed=False
    @property
    def in_waiting(self):return len(self.data)
    def read(self,n):
        data,self.data=self.data[:n],self.data[n:]
        return data
    def write(self,b):assert b==b'\x03'
    def close(self):self.closed=True
    def exit_raw_repl(self):pass

class Verify(unittest.TestCase):
    def setUp(self):
        d=tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.r=verify.Report(Path(d.name)/'test')
    def drive(self,data,keys):
        p=Port(data)
        with patch('verify.start',return_value=p),patch('msvcrt.kbhit',return_value=True),patch('msvcrt.getwch',side_effect=list(keys)),patch('verify.time.sleep'),contextlib.redirect_stdout(io.StringIO()):
            try:return verify.session(self.r)
            finally:self.assertTrue(p.closed)
    def test_all(self):
        self.assertEqual(self.drive(LIVE+DATA,'yynsssss'),'q')
        with zipfile.ZipFile(self.r.save()) as z:
            self.assertIsNone(z.testzip())
            self.assertEqual(len(z.namelist()),4)
            self.assertEqual(json.loads(z.read('result.json'))['阶段']['暂停恢复'],'异常')
            self.assertIn(b'209,26.26,68.0,131,1,134',z.read('samples.csv'))
    def test_restart(self):
        self.assertEqual(self.drive(LIVE+DATA,'yr'),'r')
        self.drive(LIVE+DATA,'q')
        self.assertEqual((self.r.run,self.r.count,self.r.idx),(2,2,1))
    def test_crash(self):
        with self.assertRaisesRegex(RuntimeError,'Overlapping'):
            self.drive(LIVE+DATA+b'\x04Traceback\nRuntimeError: Overlapping control requests\r\n\x04>','')
        with zipfile.ZipFile(self.r.save()) as z:self.assertIn(b'Overlapping',z.read('serial.log'))
    def test_limits(self):
        for s in ["ERG watts 214","TRAINER REPLY b'800501'","LOCAL REJECT 05f501 code 3","REPLY 3 b'800503'"]:self.r.line(s)
        self.assertEqual(self.r.target,214)
        self.r.line("TRAINER REPLY b'801101'")
        self.assertIsNone(self.r.target)
    def test_no_device(self):
        with patch('serial.tools.list_ports.comports',return_value=[]),self.assertRaises(RuntimeError):verify.start()
if __name__=='__main__': unittest.main()
