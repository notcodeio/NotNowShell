#!/usr/bin/env python3
"""Collects the UI strings of the code so lang/_keys.tsv stays complete.

Every `tr::pick(en, ru)` pair in src/ (also through a local `pick(en, ru)` wrapper) is a key: the English text
exactly as the C++ literal evaluates to it — escapes resolved the way `unescapeLine` in src/strings.hpp resolves
them when a language file is loaded. The table stores the same text escaped (`\n` `\t` `\\`), which is what `esc`
gives back.

Run `python tools/i18n/extract.py` after adding a string: new keys are appended to lang/_keys.tsv (the Russian
side comes from the `ru` argument of `pick`), then every lang/*.txt needs the translation. `tests/i18n_tests.py`
checks the same set through collect() and esc().
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC_DIR = ROOT / 'src'
KEYS_FILE = ROOT / 'lang' / '_keys.tsv'

_LITERAL = r'L"((?:[^"\\\r\n]|\\[^\r\n])*)"'
_PICK_RE = re.compile(r'\b(?:tr::)?pick\(\s*' + _LITERAL + r'\s*,\s*' + _LITERAL)


def unescape(text):
    """The escapes `unescapeLine` in src/strings.hpp resolves when a language file is loaded: \n \t \r, and any
    other backslash pair stands for the second character itself."""
    out = []
    i = 0
    while i < len(text):
        if text[i] == '\\' and i + 1 < len(text):
            i += 1
            out.append({'n': '\n', 't': '\t', 'r': '\r'}.get(text[i], text[i]))
        else:
            out.append(text[i])
        i += 1
    return ''.join(out)


def esc(text):
    """The table form of a string: the inverse of `unescape` for the escapes the format defines."""
    return text.replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t').replace('\r', '\\r')


def pairs():
    """(english, russian) of every pick literal of src/ in file order; duplicates kept."""
    found = []
    for path in sorted(SRC_DIR.rglob('*')):
        if not path.is_file() or path.suffix not in ('.cpp', '.hpp', '.h'):
            continue
        text = path.read_text(encoding='utf-8-sig')
        for m in _PICK_RE.finditer(text):
            found.append((unescape(m.group(1)), unescape(m.group(2))))
    return found


def collect():
    """Every English key of the code (what tests/i18n_tests.py checks against lang/_keys.tsv)."""
    return [en for en, _ in pairs()]


def listedKeys():
    raw = KEYS_FILE.read_bytes()
    return {line.split('\t')[0] for line in raw.decode('utf-8-sig').split('\r\n') if line and not line.startswith('#')}


def main():
    listed = listedKeys()
    missing, seen = [], set()
    for en, ru in pairs():
        key = esc(en)
        if key not in listed and key not in seen:
            seen.add(key)
            missing.append((en, ru))
    if not missing:
        print(f'OK: every string of the code is in {KEYS_FILE.relative_to(ROOT)} ({len(listed)} keys)')
        return 0
    raw = KEYS_FILE.read_bytes()
    with open(KEYS_FILE, 'ab') as f:
        if raw and not raw.endswith(b'\r\n'):
            f.write(b'\r\n')
        f.write(''.join(esc(en) + '\t' + esc(ru) + '\r\n' for en, ru in missing).encode('utf-8'))
    print(f'Added {len(missing)} keys to {KEYS_FILE.relative_to(ROOT)}; translate them in every lang/*.txt:')
    for en, _ in missing:
        print('  ' + esc(en))
    return 0


if __name__ == '__main__':
    sys.exit(main())
