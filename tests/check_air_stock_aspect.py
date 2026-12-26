"""Compile the literal stock UI fit expressions, without launching the app."""
from pathlib import Path
import subprocess, tempfile, re
root=Path(__file__).resolve().parents[1]
def text(name): return (root/"packaging/ios"/name).read_text()
frame=re.search(r"CGFloat size = MIN\(bounds.*?_art.frame = CGRectMake\(.*?\);",text("App.m"),re.S)
uv=re.search(r"float aspect = \(\(float\)target.width.*?float crop\[\] = \{.*?\};",text("Screen.m"),re.S)
assert frame and uv and "(st - 0.5) * crop + 0.5" in text("Display.metal")
f=frame.group().replace("self.view.safeAreaInsets.top","topInset").replace("_art.frame =","return")
source="""#include <CoreGraphics/CoreGraphics.h>
#include <assert.h>
#include "PrePlayGraphics.h"
#ifndef MIN
#define MIN(a,b) ((a)<(b)?(a):(b))
#endif
static CGRect rect(CGRect bounds,CGFloat topInset){"""+f+"""}
static void test(unsigned w,unsigned h,unsigned size,unsigned bar){
 CGSize source={1280,720},target={size,g3PrePlayOutputHeight(size)};
 CGRect r=rect(CGRectMake(0,0,w,h),0);
 """+uv.group()+"""
 assert(r.origin.x==0 && r.origin.y==bar && r.size.width==w &&
        r.size.height==h-2*bar && crop[0]==1 && crop[1]==1);
}
int main(void){
 for (unsigned width=960;width<=1280;width+=320){
  test(1024,768,width,96);test(800,600,width,75);
 }
}
"""
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/"aspect.c"
 p.write_text(source)
 cmd=["xcrun","clang","-arch","arm64","-I",str(root/"packaging/ios"),str(p),"-framework","CoreGraphics","-o",str(p.with_suffix(""))]
 subprocess.run(cmd,check=True)
 subprocess.run([str(p.with_suffix(""))],check=True)
print("4:3 stock aspect fit: four native source-derived geometry/UV checks passed")
