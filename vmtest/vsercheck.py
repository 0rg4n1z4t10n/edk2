#!/usr/bin/env python3
"""Check saved console output of VserTest: vsercheck.py [--no-input] FILE..."""
import os, re, sys
args = sys.argv[1:]; noin = '--no-input' in args; rc = 0
for f in [a for a in args if a[0] != '-']:
    t = open(f, 'rb').read().decode('latin1'); bad = []; name = os.path.basename(f).replace('.console', '')
    ends = re.findall(r'VSER-END input (\d+) bytes, (\d+) lines in order, (\d+) bad', t); out = []
    for r in range(3):
        got = [int(k) for k, c in re.findall(rf'R{r}-(\d{{4}})-abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-([0-9a-fA-F]{{4}})', t) if int(c, 16) == (int(k) * 7919 + r) & 0xffff]
        e = ends[r] if r < len(ends) else None; g = got == list(range(300)); i = noin or (e and int(e[1]) >= int(os.environ.get('MIN', 21)) and int(e[2]) == 0)
        out.append(f'out {len(got)}/300{"" if g else "!"} in {e and e[1]}{"" if i else "!"}'); bad += [] if g and i else [r]
    print(f'{"PASS" if not bad else "FAIL"} {name:28} ' + ' | '.join(out)); rc |= bool(bad)
sys.exit(rc)
