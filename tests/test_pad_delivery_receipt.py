# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from pad_delivery_receipt import status
class Receipt(unittest.TestCase):
    p="pad-audit publish ticket=1 buttons=2000"
    d="pad-audit delivered ticket=1 virtual=2000 guest=2000 physical=0"
    marker="Starting video stream /app0/EXEC/SOUNDS/STREAMS_PS4/CINEMATICS/OPENINGCREDITS.XVAG"
    def test_host_pressed_does_not_mean_guest_seen(self):
        self.assertEqual(status([self.p],1,0x2000,self.marker),"unknown")
        self.assertEqual(status([self.d,self.p],1,0x2000,self.marker),"delivered-scene-unknown")
    def test_scene_or_contamination(self):
        self.assertEqual(status([self.p,self.d,self.marker],1,0x2000,self.marker),"delivered-transition-seen")
        self.assertEqual(status([self.marker,self.d,self.p],1,0x2000,self.marker),"delivered-scene-unknown")
        for d in (self.d.replace("guest=2000","guest=0"),self.d.replace("physical=0","physical=1")):
            self.assertEqual(status([self.p,d],1,0x2000,self.marker),"ambiguous")
if __name__=="__main__": unittest.main()
