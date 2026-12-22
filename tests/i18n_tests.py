#!/usr/bin/env python3
"""Validation tests for NotNow Shell internationalization (i18n).
Checks:
  - Every language file lang/<code>.txt exists for all 21 supported languages.
  - Every key from lang/_keys.tsv is present in every language file.
  - No empty translations.
  - No duplicate or extraneous keys.
  - Format placeholders (%s, %d, %u, %ld, %08lX, %%) match between key and translation.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
LANG_DIR = ROOT / 'lang'
KEYS_FILE = LANG_DIR / '_keys.tsv'

LANGUAGES = [
    'en', 'ru', 'uk', 'de', 'fr', 'es', 'pt-BR', 'it', 'pl', 'tr', 'nl',
    'sv', 'cs', 'hu', 'ro', 'id', 'vi', 'zh-CN', 'zh-TW', 'ja', 'ko'
]

PLACEHOLDER_RE = re.compile(r'%(?:[0-9]+[a-zA-Z]|ld|lu|llu|lld|[sdXxufF%])')


def get_placeholders(text):
    return sorted(PLACEHOLDER_RE.findall(text))


def test_i18n():
    if not KEYS_FILE.exists():
        print(f"FAIL: {KEYS_FILE} does not exist", file=sys.stderr)
        return False

    keys = []
    with open(KEYS_FILE, 'r', encoding='utf-8-sig') as f:
        for line_no, line in enumerate(f, 1):
            line = line.rstrip('\r\n')
            if not line or line.startswith('#'):
                continue
            parts = line.split('\t')
            if len(parts) < 2:
                print(f"FAIL: {KEYS_FILE}:{line_no} invalid format", file=sys.stderr)
                return False
            keys.append(parts[0])

    expected_key_set = set(keys)
    print(f"Total keys in _keys.tsv: {len(keys)}")

    all_passed = True
    for lang in LANGUAGES:
        lang_file = LANG_DIR / f"{lang}.txt"
        if not lang_file.exists():
            print(f"FAIL: Missing language file: {lang_file.name}", file=sys.stderr)
            all_passed = False
            continue

        file_keys = []
        translations = {}
        with open(lang_file, 'r', encoding='utf-8-sig') as f:
            for line_no, line in enumerate(f, 1):
                line = line.rstrip('\r\n')
                if not line or line.startswith('#'):
                    continue
                parts = line.split('\t', 1)
                if len(parts) != 2:
                    print(f"FAIL: {lang_file.name}:{line_no} invalid line (no tab)", file=sys.stderr)
                    all_passed = False
                    continue
                k, v = parts
                if k in translations:
                    print(f"FAIL: {lang_file.name}:{line_no} duplicate key: {repr(k)}", file=sys.stderr)
                    all_passed = False
                translations[k] = v
                file_keys.append(k)

        # Check missing keys
        missing_keys = [k for k in keys if k not in translations]
        if missing_keys:
            print(f"FAIL: {lang_file.name} missing {len(missing_keys)} keys (first: {repr(missing_keys[0])})", file=sys.stderr)
            all_passed = False

        # Check extraneous keys
        extra_keys = [k for k in translations if k not in expected_key_set]
        if extra_keys:
            print(f"FAIL: {lang_file.name} has {len(extra_keys)} extraneous keys (first: {repr(extra_keys[0])})", file=sys.stderr)
            all_passed = False

        # Check empty translations (except when Russian hint itself was explicitly empty or intentional)
        empty_keys = [k for k, v in translations.items() if v == "" and k != " more"]
        if empty_keys:
            print(f"FAIL: {lang_file.name} has {len(empty_keys)} empty translations (first: {repr(empty_keys[0])})", file=sys.stderr)
            all_passed = False

        # Check placeholders
        placeholder_mismatches = 0
        for k, v in translations.items():
            kp = get_placeholders(k)
            vp = get_placeholders(v)
            if kp != vp:
                # print first few mismatches
                if placeholder_mismatches < 3:
                    print(f"FAIL: {lang_file.name} placeholder mismatch for {repr(k)}: expected {kp}, got {vp}", file=sys.stderr)
                placeholder_mismatches += 1
        if placeholder_mismatches > 0:
            print(f"FAIL: {lang_file.name} has {placeholder_mismatches} placeholder mismatches", file=sys.stderr)
            all_passed = False

        if not missing_keys and not extra_keys and not empty_keys and placeholder_mismatches == 0:
            print(f"OK: {lang_file.name} ({len(translations)} keys)")

    return all_passed


def test_code_keys():
    """Every tr::pick(en, ru) pair found in src/ (tools/i18n/extract.py) is a key of lang/_keys.tsv: a new string that nobody
    added to the language files shows untranslated."""
    import importlib.util
    spec = importlib.util.spec_from_file_location('i18n_extract', ROOT / 'tools' / 'i18n' / 'extract.py')
    extract = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(extract)
    listed = set()
    with open(KEYS_FILE, 'r', encoding='utf-8-sig') as f:
        for line in f:
            line = line.rstrip(chr(13) + chr(10))
            if line and not line.startswith('#'):
                listed.add(line.split(chr(9))[0])
    missing = [k for k in extract.collect() if extract.esc(k) not in listed]
    if missing:
        print(f"FAIL: {len(missing)} strings of the code are not in lang/_keys.tsv (python tools/i18n/extract.py, then every lang/*.txt); first: {repr(missing[0])}", file=sys.stderr)
        return False
    print("OK: every string of the code is in lang/_keys.tsv")
    return True


if __name__ == '__main__':
    ok = test_i18n()
    ok = test_code_keys() and ok
    sys.exit(0 if ok else 1)
