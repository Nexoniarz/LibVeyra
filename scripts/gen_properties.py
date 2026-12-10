#!/usr/bin/env python3
"""Build LibVeyra's property table from Blink's css_properties.json5.

Input : reference/blink at the pinned revision (a Blink checkout, git-ignored).
Output: engine/css/src/properties/properties.json

Rule (reverse-engineered 2026-12-09; reproduces the counts recorded in
docs/css-engine.md exactly: 605 properties, 120 shorthands, 119 aliases):
  keep an entry if it is a real property (is_property is not false),
  its name does not start with "-internal", and its runtime_flag is absent
  or names a feature whose status is "stable" in runtime_enabled_features.json5.

Usage: gen_properties.py [--blink DIR] [--out FILE]
"""
import argparse
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import json5  # noqa: E402

EXPECT = {'properties': 605, 'shorthands': 120, 'aliases': 119}
PIN = '281b1cd8e528ca574a4449695d0c1068a71a98cc'


def read_flags(blink):
    path = os.path.join(blink, 'third_party/blink/renderer/platform/runtime_enabled_features.json5')
    if os.path.exists(path):
        text = open(path, encoding='utf-8').read()
    else:  # the sparse checkout does not include platform/; take just this file from git
        text = subprocess.check_output(
            ['git', '-C', blink, 'show', f'{PIN}:third_party/blink/renderer/platform/runtime_enabled_features.json5'],
            text=True)
    return {x['name']: x for x in json5.loads(text)['data']}


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    ap = argparse.ArgumentParser()
    ap.add_argument('--blink', default=os.path.join(root, 'reference/blink'))
    ap.add_argument('--out', default=os.path.join(root, 'engine/css/src/properties/properties.json'))
    a = ap.parse_args()

    flags = read_flags(a.blink)
    data = json5.load(os.path.join(a.blink, 'third_party/blink/renderer/core/css/css_properties.json5'))['data']

    def stable(x):
        f = x.get('runtime_flag')
        if not f:
            return True
        e = flags.get(f)
        return bool(e) and e.get('status') == 'stable'

    rows = []
    for x in data:
        if x.get('is_property', True) is False or x['name'].startswith('-internal') or not stable(x):
            continue
        if 'alias_for' in x:
            kind = 'alias'
        elif x.get('longhands'):
            kind = 'shorthand'
        else:
            kind = 'longhand'
        row = {'name': x['name'], 'kind': kind, 'inherited': bool(x.get('inherited', False))}
        if kind == 'alias':
            row['alias_for'] = x['alias_for']
        if kind == 'shorthand':
            row['longhands'] = x['longhands']
        if x.get('runtime_flag'):
            row['runtime_flag'] = x['runtime_flag']
        if x.get('keywords'):
            row['keywords'] = x['keywords']
        rows.append(row)

    got = {
        'properties': sum(1 for r in rows if r['kind'] != 'alias'),
        'shorthands': sum(1 for r in rows if r['kind'] == 'shorthand'),
        'aliases': sum(1 for r in rows if r['kind'] == 'alias'),
    }
    print('got   ', got)
    print('expect', EXPECT)
    if got != EXPECT:
        print('MISMATCH with the recorded counts', file=sys.stderr)
        return 1
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, 'w') as f:
        json.dump({'blink_revision': PIN, 'counts': got, 'properties': rows}, f, indent=1)
        f.write('\n')
    print('wrote', os.path.relpath(a.out, root), len(rows), 'entries')
    return 0


if __name__ == '__main__':
    sys.exit(main())
