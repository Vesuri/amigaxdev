"""Synthetic accounting, stop-boundary and malformed-tree controls."""
import sys
from pathlib import Path
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'share/pylib'))
from amigaxdev.aprof import parse_profile, call_tree, require_return_pairing, LINE_CLOCKS

BASE='''APROF 1
units 1024
cycleunit 128
CYCLE_UNIT 512
gap 128
high 0
overflow 0
unmatched_rts 0
unmatched_rte 0
P 100 768 3 0 0
N 0 0 0 0 128 0
N 1 0 100 0 768 1
'''
class Checks(unittest.TestCase):
    def test_tail(self):
        for tail in (0,128,256,384,512):
            h,pcs,nodes=parse_profile(BASE.replace('units 1024',f'units {896+tail}'))
            self.assertEqual(h['tail'],tail)
            self.assertEqual(call_tree(nodes)[2][0],896)
            self.assertEqual(sum(p[0] for p in pcs.values())+h['gap']+tail,h['units'])
        for units in (895,897,1409,896+LINE_CLOCKS*512+128):
            with self.assertRaises(ValueError):parse_profile(BASE.replace('units 1024',f'units {units}'))
    def test_mid_instruction_tail(self):
        # A stop inside a 68020 instruction: 6.5 colour clocks, then a whole line.
        for tail in (3328,LINE_CLOCKS*512):
            h,_,nodes=parse_profile(BASE.replace('units 1024',f'units {896+tail}'))
            self.assertEqual(h['tail'],tail)
            self.assertEqual(call_tree(nodes)[2][0],896)
        with self.assertRaises(ValueError):
            parse_profile(BASE.replace('units 1024','units 1024'),max_tail_clocks=0)
        h,_,_=parse_profile(BASE.replace('units 1024','units 4224'),max_tail_clocks=7)
        self.assertEqual(h['tail'],3328)
        with self.assertRaises(ValueError):
            parse_profile(BASE.replace('units 1024','units 4224'),max_tail_clocks=6)
    def test_fractional_cpu_clock_tail(self):
        # 512 - 12*36 = 80: rounding CPU execution to a Chip-clock boundary.
        base=BASE.replace('cycleunit 128','cycleunit 36')
        for tail in range(0,513,4):
            h,pcs,nodes=parse_profile(base.replace('units 1024',f'units {896+tail}'))
            self.assertEqual(h['tail'],tail)
            self.assertEqual(sum(p[0] for p in pcs.values())+h['gap']+tail,h['units'])
        for tail in (-4,1,79,81,LINE_CLOCKS*512+4):
            with self.assertRaises(ValueError):
                parse_profile(base.replace('units 1024',f'units {896+tail}'))
        for unit in (0,-36):
            with self.assertRaises(ValueError):
                parse_profile(base.replace('cycleunit 36',f'cycleunit {unit}'))
    def test_accounting(self):
        for before,after in [('768 3','769 3'),('gap 128','gap 0'),('overflow 0','overflow 1'),('APROF 1','APROF 2')]:
            with self.assertRaises(ValueError):parse_profile(BASE.replace(before,after))
    def test_tree(self):
        _,_,nodes=parse_profile(BASE)
        for bad in ({1:nodes[1]}, {**nodes,1:(2,256,0,768,1)},
                    {**nodes,1:(1,256,0,768,1)}):
            with self.assertRaises(ValueError):call_tree(bad)
    def test_pairing_gate(self):
        header,_,_=parse_profile(BASE)
        require_return_pairing(header)
        for key in ('overflow','unmatched_rts','unmatched_rte'):
            for bad in (None,1,-1):
                with self.assertRaises(ValueError):require_return_pairing({**header,key:bad})
    def test_unmatched_is_not_hidden(self):
        h,_,_=parse_profile(BASE.replace('unmatched_rts 0','unmatched_rts 7'))
        self.assertEqual(h['unmatched_rts'],7)

if __name__=='__main__':unittest.main()
