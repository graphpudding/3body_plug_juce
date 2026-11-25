#!/usr/bin/env python3
"""Сверка C++-порта с эталоном веб-версии.
   core_tests dump | python3 compare.py reference.json"""
import json
import sys

ref = json.load(open(sys.argv[1]))
cpp = json.load(sys.stdin)
worst_init = worst_after = 0.0
ok = True

for r, c in zip(ref, cpp, strict=True):
    tag = f"{r['name']}{' (rand)' if r['randomize'] else ''}"
    if len(r['initial']) != len(c['initial']):
        print(f"FAIL {tag}: body count {len(r['initial'])} vs {len(c['initial'])}")
        ok = False
        continue
    for key, worst_name in (('initial', 'init'), ('after', 'after')):
        err = 0.0
        for rb, cb in zip(r[key], c[key]):
            scale = max(1.0, *(abs(x) for x in rb['p'] + rb['v']))
            err = max(err, abs(rb['m'] - cb['m']) / max(1.0, abs(rb['m'])))
            for a, b in zip(rb['p'] + rb['v'], cb['p'] + cb['v']):
                err = max(err, abs(a - b) / scale)
        tol = 1e-12 if key == 'initial' else 1e-6
        if err > tol:
            print(f"FAIL {tag} {key}: rel err {err:.3e} > {tol:g}")
            ok = False
        if key == 'initial':
            worst_init = max(worst_init, err)
        else:
            worst_after = max(worst_after, err)
    de = abs(r['e1'] - c['e1']) / abs(r['e1'])
    if de > 1e-9:
        print(f"FAIL {tag}: energy {r['e1']} vs {c['e1']}")
        ok = False

print(f"initial max rel err {worst_init:.2e}, after 1000 steps {worst_after:.2e}")
print("MATCH" if ok else "MISMATCH")
sys.exit(0 if ok else 1)
