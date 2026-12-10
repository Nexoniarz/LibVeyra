#!/usr/bin/env python3
"""Extracts the static test_valid_value / test_invalid_value calls from WPT's css/*/parsing pages.

usage: wpt_extract.py <wpt checkout> <out.tsv>
Each output line: kind \t file \t property \t value \t expected-serialization (valid only, may be empty)
Calls whose arguments are not plain string literals are skipped (and counted)."""
import os, re, sys

CALL = re.compile(r'\b(test_valid_value|test_invalid_value|test_valid_selector|test_invalid_selector)\s*\(')

def read_string(s, i):
    q = s[i]
    if q not in '"\'`':
        return None, i
    out, i = [], i + 1
    while i < len(s) and s[i] != q:
        if s[i] == '\\' and i + 1 < len(s):
            n = s[i + 1]
            if n == 'n': out.append('\n')
            elif n == 'u' and re.match(r'[0-9a-fA-F]{4}', s[i + 2:i + 6]):
                out.append(chr(int(s[i + 2:i + 6], 16))); i += 4
            elif n == 'x' and re.match(r'[0-9a-fA-F]{2}', s[i + 2:i + 4]):
                out.append(chr(int(s[i + 2:i + 4], 16))); i += 2
            else: out.append(n)
            i += 2
        else:
            if q == '`' and s[i] == '$' and s[i + 1:i + 2] == '{': return None, i
            out.append(s[i]); i += 1
    return ''.join(out), i + 1

def args(s, i):
    res = []
    while True:
        while s[i].isspace(): i += 1
        v, j = read_string(s, i)
        if v is None: return None
        res.append(v)
        while s[j].isspace(): j += 1
        if s[j] == ',': i = j + 1; continue
        if s[j] == ')': return res
        return None

def main():
    root, out = sys.argv[1], sys.argv[2]
    skipped = total = 0
    with open(out, 'w') as f:
        walk = [w for top in ('css', 'scroll-animations') for w in os.walk(os.path.join(root, top))]
        for d, _, files in walk:
            # scroll-animations keeps some parsing pages beside other tests (css/animation-timeline-parsing.html)
            loose = '/scroll-animations/' in d + '/'
            if '/parsing' not in d + '/' and not d.endswith('/css/selectors') and not loose: continue
            for n in sorted(files):
                if not n.endswith(('.html', '.htm')): continue
                if loose and '/parsing' not in d + '/' and 'parsing' not in n: continue
                p = os.path.join(d, n)
                s = open(p, encoding='utf-8', errors='replace').read()
                for m in CALL.finditer(s):
                    total += 1
                    a = args(s, m.end())
                    if not a: skipped += 1; continue
                    sel = m.group(1).endswith('selector')
                    if sel: a = ['', a[0]] + a[1:]
                    if len(a) < 2: skipped += 1; continue
                    exp = a[2] if len(a) > 2 and m.group(1).startswith('test_valid') else ''
                    clean = lambda x: x.replace('\t', ' ').replace('\n', '\\n')
                    kind = ('sel-' if sel else '') + m.group(1)[5:].split('_')[0]
                    f.write('\t'.join([kind, os.path.relpath(p, root), clean(a[0]), clean(a[1]), clean(exp)]) + '\n')
    print('extracted %d calls, skipped %d (non-literal arguments)' % (total - skipped, skipped))

main()
