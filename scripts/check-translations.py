#!/usr/bin/env python3
# GPLv2+
"""Checks the interface translations (gui/i18n/*.json).

Every string marked for translation in the sources (qsTr, tr, QT_TR_NOOP,
QT_TRANSLATE_NOOP, QCoreApplication::translate) needs a translation into
every language, plural strings ("%n") need their forms in every language, no
translation may be left without a source, and no Cyrillic text may stay in the
sources outside the translations (the tests and the command line tool aside).
"""
import json
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
gui = root / "gui"
forms = {"en": 2, "de": 2, "es": 2, "fr": 2, "pt_BR": 2, "ru": 3, "zh_CN": 1}
literal = r'"((?:[^"\\]|\\.)*)"'
marks = [
    re.compile(r'\b(?:qsTr|tr|QT_TR_NOOP)\(\s*' + literal),
    re.compile(r'\b(?:QT_TRANSLATE_NOOP|QCoreApplication::translate)\(\s*' + literal + r'\s*,\s*' + literal),
]
escapes = {'"': '"', "'": "'", "\\": "\\", "n": "\n", "t": "\t"}


def unescape(text):
    return re.sub(r"\\(.)", lambda m: escapes.get(m.group(1), m.group(0)), text)


def sources():
    for pattern in ("*.qml", "*.js", "*.cpp", "*.h"):
        for path in sorted(gui.rglob(pattern)):
            if path.name != "UiTest.cpp":
                yield path


def used():
    keys = {}
    for path in sources():
        text = path.read_text(encoding="utf-8")
        for mark in marks:
            for match in mark.finditer(text):
                key = unescape(match.group(match.lastindex))
                keys.setdefault(key, f"{path.relative_to(root)}:{text.count(chr(10), 0, match.start()) + 1}")
    return keys


def cyrillic():
    found = []
    trees = [gui, root / "Sources", root / "vendor/sipe/src/core"]
    kinds = ("*.qml", "*.js", "*.cpp", "*.h", "*.c", "*.swift", "*.mm")
    for tree in trees:
        for kind in kinds:
            for path in sorted(tree.rglob(kind)):
                if path.name == "UiTest.cpp":
                    continue
                for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                    if re.search("[\u0400-\u04ff]", line):
                        found.append(f"{path.relative_to(root)}:{number}: {line.strip()[:100]}")
    return found


def main():
    problems = []
    keys = used()
    tables = {}
    for language in forms:
        path = gui / "i18n" / f"{language}.json"
        try:
            tables[language] = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError) as error:
            problems.append(f"{path.relative_to(root)}: {error}")
            tables[language] = {}
    for key, where in sorted(keys.items(), key=lambda item: item[1]):
        plural = "%n" in key
        for language, count in forms.items():
            value = tables[language].get(key)
            if language == "en" and not plural:
                continue
            if value is None:
                problems.append(f"{where}: no {language} translation for {key!r}")
            elif plural and (not isinstance(value, list) or len(value) != count):
                problems.append(f"{where}: {language} needs {count} plural forms for {key!r}")
            elif not plural and not isinstance(value, str):
                problems.append(f"{where}: {language} translation of {key!r} must be text")
            elif isinstance(value, str):
                for arg in set(re.findall(r"%\d", key)):
                    if arg not in value:
                        problems.append(f"{where}: {language} translation of {key!r} lost {arg}")
    for language, table in tables.items():
        for key in table:
            if not key.startswith("_") and key not in keys:
                problems.append(f"gui/i18n/{language}.json: {key!r} is not used")
    problems += [f"{line} (Cyrillic outside the translations)" for line in cyrillic()]
    for problem in problems:
        print(problem)
    print(f"{len(keys)} strings, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
