"""English strings passed to tr::pick in src/. tests/i18n_tests.py loads this module."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def esc(text):
    out = []
    for ch in text:
        if ch == '\\':
            out.append('\\\\')
        elif ch == '\n':
            out.append('\\n')
        elif ch == '\r':
            out.append('\\r')
        elif ch == '\t':
            out.append('\\t')
        else:
            out.append(ch)
    return ''.join(out)


def _decode(body):
    out = []
    i = 0
    while i < len(body):
        if body[i] != '\\':
            out.append(body[i])
            i += 1
            continue
        i += 1
        if i >= len(body):
            break
        c = body[i]
        simple = {'n': '\n', 'r': '\r', 't': '\t', '\\': '\\', '"': '"', "'": "'",
                  'a': '\a', 'b': '\b', 'f': '\f', 'v': '\v', '?': '?'}
        if c in simple:
            out.append(simple[c])
            i += 1
        elif c == 'x':
            i += 1
            digits = ''
            while i < len(body) and body[i] in '0123456789abcdefABCDEF' and len(digits) < 4:
                digits += body[i]
                i += 1
            if digits:
                out.append(chr(int(digits, 16)))
        elif c in '01234567':
            digits = c
            i += 1
            while i < len(body) and body[i] in '01234567' and len(digits) < 3:
                digits += body[i]
                i += 1
            out.append(chr(int(digits, 8)))
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def _concat(text, i):
    n = len(text)
    parts = []
    while True:
        while i < n and text[i] in ' \t\r\n':
            i += 1
        if text.startswith('//', i) or text.startswith('/*', i):
            break
        if i + 1 < n and text[i] == 'L' and text[i + 1] == '"':
            i += 2
            body = []
            while i < n:
                if text[i] == '\\' and i + 1 < n:
                    body.append(text[i])
                    body.append(text[i + 1])
                    i += 2
                    continue
                if text[i] == '"':
                    i += 1
                    break
                body.append(text[i])
                i += 1
            parts.append(_decode(''.join(body)))
            continue
        break
    return ''.join(parts), i, bool(parts)


def picks(text):
    found = []
    n = len(text)
    i = 0
    while i < n:
        if text.startswith('//', i):
            i = text.find('\n', i)
            if i < 0:
                break
            continue
        if text.startswith('/*', i):
            end = text.find('*/', i + 2)
            i = n if end < 0 else end + 2
            continue
        if text[i] == '"':
            i += 1
            while i < n:
                if text[i] == '\\' and i + 1 < n:
                    i += 2
                    continue
                if text[i] == '"':
                    i += 1
                    break
                i += 1
            continue
        if text.startswith('tr::pick', i) and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == '_')):
            j = i + len('tr::pick')
            while j < n and text[j] in ' \t\r\n':
                j += 1
            if j < n and text[j] == '(':
                value, _, ok = _concat(text, j + 1)
                if ok:
                    found.append(value)
            i = j
            continue
        i += 1
    return found


def collect():
    keys = []
    src = ROOT / 'src'
    for path in sorted(src.rglob('*')):
        if path.suffix.lower() not in {'.hpp', '.cpp', '.h'}:
            continue
        keys.extend(picks(path.read_text(encoding='utf-8')))
    return keys
