import unittest
import check_discovery as d

class DiscoveryTest(unittest.TestCase):
    def test_air(self):
        a,r=d.payload(d.NAME,3)
        original=bytes.fromhex('020106070326181618181813095468696e6b20585830312d31303034303134')
        self.assertEqual(a,original[:-1]+b'5')
        self.assertEqual(r.hex(),'11079ecadc240ee5a9e093f3a3b5c1fe406e06162618012000')

    def test_matrix(self):
        import ast
        rows=[]
        for i in range(4):
            a,r=d.payload(d.NAME,i)
            self.assertEqual((len(a),len(r)),(31 if i&1 else 27,25 if i&2 else 7))
            for data in (a,r):
                while data:
                    self.assertTrue(0<data[0]<len(data))
                    data=data[data[0]+1:]
            src=d.source(d.NAME,i)
            compile(src,'test','exec')
            self.assertEqual([ast.literal_eval(n.value) for n in ast.parse(src).body[:3]],[d.NAME,a,r])
            rows.append((a,r))
        self.assertEqual(len(set(rows)),4)
        self.assertEqual(rows[0][0],rows[2][0])
        self.assertEqual(rows[0][1],rows[1][1])
        self.assertEqual(rows[3],(rows[1][0],rows[2][1]))
if __name__=='__main__': unittest.main()
