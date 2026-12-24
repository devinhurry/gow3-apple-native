# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib
import subprocess
import tempfile
import unittest

IOS = pathlib.Path(__file__).resolve().parents[1] / "packaging/ios"


class PrePlay(unittest.TestCase):
    def test_output_and_presentation_policy(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = pathlib.Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", str(IOS), "-x", "c", "-", "-o", str(out)], input=r'''
#include <assert.h>
#include "PrePlayGraphics.h"
int main(void) {
    assert(g3PrePlayOutput(960)==960 && g3PrePlayOutputHeight(960)==540);
    assert(g3PrePlayOutput(1280)==1280 && g3PrePlayOutputHeight(1280)==720);
    assert(g3PrePlayOutput(1920)==0 && g3PrePlayOutputHeight(0)==0);
    assert(g3PrePlayPresentDelay(1,2,0)==0 && g3PrePlayPresentDelay(1,2,60)==0);
    assert(g3PrePlayPresentDelay(0,1,30)==0 && g3PrePlayPresentDelay(2,1,30)==0);
    assert(g3PrePlayPresentDelay(1,33333334,30)==1);
    assert(g3PrePlayPresentDelay(1,33333335,30)==0);
}
''', text=True, check=True)
            subprocess.run([out], check=True)

    def test_actual_launcher_and_drawable_wiring(self):
        app=(IOS/"App.m").read_text()
        screen=(IOS/"Screen.m").read_text()
        self.assertIn("_playButton && !_playRequested",app)
        self.assertIn("if(![_pins[@\"preview\"] boolValue])",app)
        self.assertIn("!defined(G3_IOS_FIRST_BATTLE)",app)
        self.assertIn("_screen.mobilePresentationFPSCap=cap",app)
        self.assertIn("_art.drawableSize=CGSizeMake(_playOutputWidth,g3PrePlayOutputHeight(_playOutputWidth))",app)
        self.assertIn("_art.autoResizeDrawable = !_screen.showVideo || !_playOutputWidth",app)
        draw=screen.split("- (void)drawInMTKView:",1)[1]
        self.assertLess(draw.index("g3PrePlayPresentDelay"),draw.index("view.currentDrawable"))
        self.assertIn("scene.generation",draw)
        self.assertIn(".width=1280,.height=720",screen)
