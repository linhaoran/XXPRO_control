import unittest
from xxsim import Bike

class TestBike(unittest.TestCase):
    def setUp(self):
        self.b=Bike()
        self.assertEqual(self.b.command(0,b'\0')[0],bytes([128,0,1]))
    def test_owner(self):
        for cmd in ('00','01','05b400','0801','07','11000000000000'):
            self.assertEqual(self.b.command(1,bytes.fromhex(cmd))[0][-1],5)
        self.assertEqual(self.b.watts,150)
    def test_target(self):
        self.assertEqual(self.b.command(0,bytes.fromhex('05b400'))[1],bytes.fromhex('08b400'))
        self.assertEqual(self.b.packet().hex(),'4400b80ba400b400')
    def test_invalid(self):
        for cmd in ('05','05ffff','05f501','0803','1100'):
            self.assertEqual(self.b.command(0,bytes.fromhex(cmd))[0][-1],3)
        self.assertEqual(self.b.watts,150)
    def test_grade(self):
        self.b.command(0,bytes.fromhex('11000006ff0033'))
        self.assertEqual(self.b.grade,-2.5)
    def test_stop_resume(self):
        self.b.command(0,b'\x08\x02')
        self.assertEqual(self.b.packet().hex(),'4400000000000000')
        self.b.command(0,b'\x07')
        self.assertTrue(self.b.running)
    def test_reset(self):
        self.b.command(0,b'\x01')
        self.assertIsNone(self.b.owner)
if __name__=='__main__':
    unittest.main()
