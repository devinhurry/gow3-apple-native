# SPDX-License-Identifier: GPL-2.0-or-later
"""Distinguish host submission, guest delivery and independently seen transition."""
import re
PUB=re.compile(r"^pad-audit publish ticket=(\d+) buttons=([0-9a-f]+)$")
DEL=re.compile(r"^pad-audit delivered ticket=(\d+) virtual=([0-9a-f]+) guest=([0-9a-f]+) physical=([01])$")
def status(lines,ticket,expected,transition=None):
    pub=[]; delivered=[]; transitions=[]
    for i,l in enumerate(lines):
        s=l.strip(); m=PUB.fullmatch(s)
        if m and int(m[1])==ticket:pub.append(int(m[2],16))
        m=DEL.fullmatch(s)
        if m and int(m[1])==ticket:delivered.append((i,int(m[2],16),int(m[3],16),m[4]))
        if transition and s.startswith(transition): transitions.append(i)
    if pub!=[expected] or len(delivered)!=1:
        return "unknown"
    i,v,g,physical=delivered[0]
    if v!=expected or g!=expected or physical!="0":
        return "ambiguous"
    return "delivered-transition-seen" if any(j>i for j in transitions) else "delivered-scene-unknown"
