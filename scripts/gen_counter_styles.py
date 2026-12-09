#!/usr/bin/env python3
"""Extracts the predefined @counter-style rules from css-counter-styles-3
(its Bikeshed source, Overview.bs) into engine/css/src/box/counter_styles.css,
embedded and parsed at startup as the counter styles' UA sheet.

The spec is under the W3C Software and Document License: the notice is kept
at the top of the generated sheet, and the licence text is in
engine/css/LICENSE.w3c.

Run: python3 -I scripts/gen_counter_styles.py path/to/css-counter-styles-3/Overview.bs [revision]
"""
import html
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "engine/css/src/box/counter_styles.css")


def main():
    src = open(sys.argv[1], encoding="utf-8").read()
    rev = sys.argv[2] if len(sys.argv) > 2 else "main"
    start = src.index("<h2 id='predefined-counters'>")
    end = src.index("<h2 id='additional-predefined'>")
    part = src[start:end]
    blocks = re.findall(r"<pre class='stylesheet'>(.*?)</pre>", part, re.S)
    rules = []
    for b in blocks:
        b = re.sub(r"</?bdo[^>]*>", "", b)
        b = html.unescape(b)
        lines = [ln[1:] if ln.startswith("\t") else ln for ln in b.strip("\n").split("\n")]
        rules.append("\n".join(lines).strip())
    names = re.findall(r"@counter-style\s+([\w-]+)", "\n".join(rules))
    with open(OUT, "w", encoding="utf-8") as o:
        o.write("/* The predefined counter styles of CSS Counter Styles Level 3\n"
                " * (https://drafts.csswg.org/css-counter-styles-3/, sections 6 and 7), extracted by\n"
                " * scripts/gen_counter_styles.py from w3c/csswg-drafts at %s.\n"
                " * Copyright (c) World Wide Web Consortium. W3C Software and Document License:\n"
                " * https://www.w3.org/copyright/software-license-2023/ (engine/css/LICENSE.w3c).\n"
                " * Styles the spec defines by algorithm (the longhand CJK ones, ethiopic-numeric)\n"
                " * are written here with the fallback system the spec gives, and computed in code. */\n\n" % rev)
        o.write("\n\n".join(rules) + "\n")
    print("%d blocks, %d counter styles: %s" % (len(blocks), len(names), " ".join(names)), file=sys.stderr)


if __name__ == "__main__":
    main()
