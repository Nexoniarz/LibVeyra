"""A small JSON5 reader, enough for Blink's *.json5 data files.

Handles // and /* */ comments, unquoted keys, single- and double-quoted strings,
trailing commas, and the literals true/false/null/numbers. No dependencies.
"""
import re

_NUM = re.compile(r'[+-]?(?:0[xX][0-9a-fA-F]+|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?|Infinity|NaN)')
_IDENT = re.compile(r'[A-Za-z_$][\w$]*')
_ESC = {'n': '\n', 't': '\t', 'r': '\r', 'b': '\b', 'f': '\f', 'v': '\v', '0': '\0'}


class Json5Error(ValueError):
    pass


class _P:
    def __init__(self, s):
        self.s, self.i = s, 0

    def err(self, msg):
        line = self.s.count('\n', 0, self.i) + 1
        raise Json5Error(f'{msg} at line {line}')

    def ws(self):
        s, n = self.s, len(self.s)
        while self.i < n:
            c = s[self.i]
            if c in ' \t\r\n﻿':
                self.i += 1
            elif s.startswith('//', self.i):
                j = s.find('\n', self.i)
                self.i = n if j < 0 else j + 1
            elif s.startswith('/*', self.i):
                j = s.find('*/', self.i + 2)
                if j < 0:
                    self.err('unterminated comment')
                self.i = j + 2
            else:
                break

    def string(self):
        q = self.s[self.i]
        self.i += 1
        out = []
        s = self.s
        while self.i < len(s):
            c = s[self.i]
            if c == q:
                self.i += 1
                return ''.join(out)
            if c == '\\':
                self.i += 1
                e = s[self.i]
                if e == 'u':
                    out.append(chr(int(s[self.i + 1:self.i + 5], 16)))
                    self.i += 5
                    continue
                if e == 'x':
                    out.append(chr(int(s[self.i + 1:self.i + 3], 16)))
                    self.i += 3
                    continue
                if e == '\n':
                    self.i += 1
                    continue
                out.append(_ESC.get(e, e))
                self.i += 1
            else:
                out.append(c)
                self.i += 1
        self.err('unterminated string')

    def value(self):
        self.ws()
        s = self.s
        if self.i >= len(s):
            self.err('unexpected end')
        c = s[self.i]
        if c == '{':
            return self.obj()
        if c == '[':
            return self.arr()
        if c in '"\'':
            return self.string()
        m = _NUM.match(s, self.i)
        if m and (c in '+-.0123456789IN'):
            self.i = m.end()
            t = m.group(0)
            if t.lstrip('+-') in ('Infinity', 'NaN'):
                return float(t.replace('Infinity', 'inf').replace('NaN', 'nan'))
            if t.lower().lstrip('+-').startswith('0x'):
                return int(t, 16)
            return float(t) if any(x in t for x in '.eE') else int(t)
        m = _IDENT.match(s, self.i)
        if m:
            self.i = m.end()
            return {'true': True, 'false': False, 'null': None}.get(m.group(0), m.group(0))
        self.err(f'unexpected {c!r}')

    def key(self):
        self.ws()
        c = self.s[self.i]
        if c in '"\'':
            return self.string()
        m = _IDENT.match(self.s, self.i)
        if not m:
            self.err('bad key')
        self.i = m.end()
        return m.group(0)

    def obj(self):
        self.i += 1
        d = {}
        while True:
            self.ws()
            if self.s[self.i] == '}':
                self.i += 1
                return d
            k = self.key()
            self.ws()
            if self.s[self.i] != ':':
                self.err("expected ':'")
            self.i += 1
            d[k] = self.value()
            self.ws()
            if self.s[self.i] == ',':
                self.i += 1
            elif self.s[self.i] != '}':
                self.err("expected ',' or '}'")

    def arr(self):
        self.i += 1
        a = []
        while True:
            self.ws()
            if self.s[self.i] == ']':
                self.i += 1
                return a
            a.append(self.value())
            self.ws()
            if self.s[self.i] == ',':
                self.i += 1
            elif self.s[self.i] != ']':
                self.err("expected ',' or ']'")


def loads(text):
    p = _P(text)
    v = p.value()
    p.ws()
    if p.i != len(text):
        p.err('trailing data')
    return v


def load(path):
    with open(path, encoding='utf-8') as f:
        return loads(f.read())
