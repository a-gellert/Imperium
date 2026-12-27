#!/usr/bin/env python3
"""Checks the ten locale sets and their fonts.

  python tools/locales/qa_locales.py

Checks: key parity with English, format specifiers and indexed arguments, named placeholders,
plural slots, newlines, leftovers of the translation masks, and that every character of every
locale (and every English/Russian scenario fallback name) is present in the .font extra_characters
and in the underlying TrueType glyf/cmap tables.
"""
import json
import re
import sys
from pathlib import Path
from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[2]
LOC = ROOT / "clients" / "defold" / "data" / "locales"
BASE = ROOT / "content" / "base" / "locales"
FONTS = ROOT / "clients" / "defold" / "fonts"
SCEN = ROOT / "content" / "scenarios"
LANGS = ["en", "ru", "es", "pt", "de", "fr", "it", "ja", "ko", "zh"]
NEW = ["es", "pt", "de", "fr", "it", "ja", "ko", "zh"]
CJK = {"ja": ("NotoSansJP-Regular-subset.ttf", "NotoSerifJP-Bold-subset.ttf", "ja"),
       "ko": ("NotoSansKR-Regular-subset.ttf", "NotoSerifKR-Bold-subset.ttf", "ko"),
       "zh": ("NotoSansSC-Regular-subset.ttf", "NotoSerifSC-Bold-subset.ttf", "zh")}
FILES = [("client", LOC / "client_{}.json", LOC / "client_en.json"),
         ("politics", LOC / "politics_{}.json", LOC / "politics_en.json"),
         ("base", ROOT / "content" / "base" / "locales" / "{}.json", ROOT / "content" / "base" / "locales" / "en.json")]

errors = []
warns = []


def err(msg):
    errors.append(msg)


def load(p):
    return json.loads(p.read_text(encoding="utf-8"))


def specs(src):
    """[(kind, spec)] for format specifiers; %% has kind 'pct'."""
    out = []
    for m in re.finditer(r"%%|%([+\-]?\d*(?:\.\d+)?[sdif])", src):
        out.append(("pct", "%%") if m.group(0) == "%%" else ("arg", m.group(1)))
    return out


def check_template(where, src, dst):
    # masks left over
    if re.search(r"\[\[[A-Z]+\d*\]\]", dst):
        err(f"{where}: translation mask left: {dst[:80]!r}")
    if "\u200b" in dst:
        err(f"{where}: zero-width space left")
    # format specifiers
    ss = specs(src)
    sargs = [s for k, s in ss if k == "arg"]
    indexed = list(re.finditer(r"%(\d+)\$([+\-]?\d*(?:\.\d+)?[sdif])", dst))
    plain = [(m.start(), m.group(1)) for m in re.finditer(r"(?<![\d$])%([+\-]?\d*(?:\.\d+)?[sdif])", dst)]
    if indexed and plain:
        err(f"{where}: mixes indexed and plain format specifiers: {dst[:80]!r}")
    if indexed:
        idx = [(int(m.group(1)), m.group(2)) for m in indexed]
        nums = sorted(i for i, _ in idx)
        if nums != list(range(1, len(sargs) + 1)):
            err(f"{where}: indexed args {nums} != 1..{len(sargs)}: {dst[:100]!r}")
        if sorted(s for _, s in idx) != sorted(sargs):
            err(f"{where}: indexed spec types {[s for _, s in idx]} != {sargs}: {dst[:100]!r}")
    else:
        if [s for _, s in plain] != sargs:
            err(f"{where}: plain spec types {[s for _, s in plain]} != {sargs}: {dst[:100]!r}")
    # %% count
    spct = sum(1 for k, _ in ss if k == "pct")
    dpct = dst.count("%%")
    if spct != dpct:
        err(f"{where}: %% count {dpct} != {spct}: {dst[:100]!r}")
    # named placeholders {name}
    svars = re.findall(r"\{([A-Za-z_]\w*)\}", src)
    dvars = re.findall(r"\{([A-Za-z_]\w*)\}", dst)
    if sorted(svars) != sorted(dvars):
        err(f"{where}: named vars {sorted(dvars)} != {sorted(svars)}: {dst[:100]!r}")
    # plural slots {a|b}
    spl = re.findall(r"\{[^{}]*\|[^{}]*\}", src)
    dpl = re.findall(r"\{[^{}]*\|[^{}]*\}", dst)
    if len(spl) != len(dpl):
        err(f"{where}: plural slots {len(dpl)} != {len(spl)}: {dst[:100]!r}")
    # newlines
    if src.count("\n") != dst.count("\n"):
        err(f"{where}: newlines {dst.count(chr(10))} != {src.count(chr(10))}: {dst[:80]!r}")


def scenario_names():
    chars = set()

    def walk(v):
        if isinstance(v, dict):
            for k, x in v.items():
                if k in ("en", "ru"):
                    collect(x)
                walk(x)
        elif isinstance(v, list):
            for x in v:
                walk(x)

    def collect(v):
        if isinstance(v, str):
            chars.update(v)
        elif isinstance(v, list):
            for x in v:
                collect(x)
        elif isinstance(v, dict):
            for x in v.values():
                collect(x)

    for p in SCEN.rglob("*.json"):
        walk(json.loads(p.read_text(encoding="utf-8")))
    return {c for c in chars if c >= " "}


def read_extra(font_path):
    for line in font_path.read_text(encoding="utf-8").splitlines():
        if line.startswith("extra_characters:"):
            return set(json.loads(line.split(":", 1)[1].strip()))
    return set()


def cmap_of(ttf):
    f = TTFont(str(ttf))
    cm = set(f.getBestCmap().keys())
    f.close()
    return cm


def main():
    data = {}
    for kind, pat, en_pat in FILES:
        en = load(en_pat)
        data[kind] = {}
        for lang in LANGS:
            p = Path(str(pat).format(lang))
            if not p.exists():
                err(f"missing locale file: {p.relative_to(ROOT)}")
                continue
            j = load(p)
            data[kind][lang] = j
            if list(j.keys()) != list(en.keys()):
                missing = set(en) - set(j)
                extra = set(j) - set(en)
                err(f"{kind}/{lang}: key set differs from en (+{len(extra)} -{len(missing)}): {sorted(extra)[:5]} {sorted(missing)[:5]}")
            for k, v in j.items():
                if not isinstance(v, str) or not v.strip():
                    err(f"{kind}/{lang}: empty/non-string {k}")
    # staged base copies
    for lang in LANGS:
        a, b = BASE / f"{lang}.json", LOC / f"{lang}.json"
        if a.exists() and b.exists() and a.read_bytes() != b.read_bytes():
            err(f"staged locale differs: content/base/locales/{lang}.json != clients/defold/data/locales/{lang}.json")

    # translation checks on the new languages; en/ru only for leftovers/parity
    for kind, _, _ in FILES:
        en = data[kind].get("en", {})
        for lang in NEW:
            j = data[kind].get(lang, {})
            for k, sv in en.items():
                if k in j:
                    check_template(f"{kind}/{lang}/{k}", sv, j[k])
        for lang in ("en", "ru"):
            j = data[kind].get(lang, {})
            for k, v in j.items():
                if re.search(r"\[\[[A-Z]+\d*\]\]", v) or "\u200b" in v:
                    err(f"{kind}/{lang}/{k}: mask/ZWSP in text")

    # manifest lists all locales
    man = load(ROOT / "content" / "base" / "manifest.json")
    for lang in LANGS:
        if f"locales/{lang}.json" not in man["files"]:
            err(f"content/base/manifest.json: locales/{lang}.json not listed")

    # font coverage
    scen = scenario_names()
    base_font_files = {"main": ("ui.font", "SourceSansPro-Regular.ttf"), "label": ("label.font", "PTSerif-Bold.ttf"), "heading": ("heading.font", "PTSerif-Bold.ttf")}
    cm = {ttf: cmap_of(FONTS / ttf) for ttf in {"SourceSansPro-Regular.ttf", "PTSerif-Bold.ttf"}}
    for lang in ("en", "ru", "es", "pt", "de", "fr", "it"):
        chars = set(scen) if lang == "en" else set()
        for kind, _, _ in FILES:
            for v in data[kind].get(lang, {}).values():
                chars.update(ch for ch in v if ch >= " " and ch != "\x7f")
        for logical, (ff, ttf) in base_font_files.items():
            extra = read_extra(FONTS / ff)
            need = set(chars) | ({"→"} if logical == "main" else set())
            miss_extra = sorted(c for c in need if c not in extra and c not in "\n\r\t")
            miss_font = sorted(c for c in need if ord(c) not in cm[ttf] and c not in "\n\r\t")
            if miss_extra:
                err(f"font {ff}: extra_characters lacks {len(miss_extra)} chars from {lang}: {''.join(miss_extra[:30])!r}")
            if miss_font:
                err(f"font {ff} ({ttf}): missing glyphs for {lang}: {''.join(miss_font[:30])!r}")
    for lang, (sans, serif, suffix) in CJK.items():
        chars = set(scen) | {"→"}
        for kind, _, _ in FILES:
            for v in data[kind].get(lang, {}).values():
                chars.update(ch for ch in v if ch >= " " and ch != "\x7f")
        for logical, ttf in (("ui", sans), ("label", serif), ("heading", serif)):
            ff = FONTS / f"{logical}_{suffix}.font"
            if not ff.exists():
                err(f"missing CJK font resource: {ff.name}")
                continue
            extra = read_extra(ff)
            cmj = cmap_of(FONTS / ttf)
            miss_extra = sorted(c for c in chars if c not in extra and c not in "\n\r\t")
            miss_font = sorted(c for c in chars if ord(c) not in cmj and c not in "\n\r\t")
            if miss_extra:
                err(f"font {ff.name}: extra_characters lacks {len(miss_extra)} chars ({lang}): {''.join(miss_extra[:30])!r}")
            if miss_font:
                err(f"font {ff.name} ({ttf}): missing glyphs ({lang}): {''.join(miss_font[:30])!r}")
        # lang name must be native
        nm = data["client"].get(lang, {}).get("cl.lang.name", "")
        if not nm or nm == "English":
            err(f"client/{lang}: cl.lang.name not localized: {nm!r}")

    # stats
    for lang in NEW:
        same = 0
        for kind, _, _ in FILES:
            en = data[kind].get("en", {})
            j = data[kind].get(lang, {})
            for k, v in j.items():
                if en.get(k) == v and not re.match(r"^(country|province|city|army|unit)\.", k):
                    same += 1
        print(f"{lang}: keys client={len(data['client'].get(lang, {}))} politics={len(data['politics'].get(lang, {}))} base={len(data['base'].get(lang, {}))}; identical-to-English strings: {same}")

    if errors:
        print(f"\nFAILED: {len(errors)} problem(s)")
        for e in errors[:200]:
            print(" -", e)
        sys.exit(1)
    print("\nOK: 10 locales, keys/placeholders/newlines match, all characters are in extra_characters and font cmaps.")


if __name__ == "__main__":
    main()
