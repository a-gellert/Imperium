#!/usr/bin/env python3
"""Builds font resources and CJK subsets for all ten locales.

  python tools/locales/build_fonts.py

- Existing Latin/Cyrillic fonts (Source Sans Pro Regular, PT Serif Bold) get every character used
  by the non-CJK locales in extra_characters; missing glyphs are reported.
- Japanese, Korean and Chinese use subsets of Noto Sans and Noto Serif (SIL OFL), instantiated at
  regular/bold weights from the variable fonts in out/fonts_src and cut down to the characters
  actually used by the locale files and the English fallback names in the scenarios.
"""
import json
import os
import shutil
import sys
from pathlib import Path

from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from fontTools import subset

ROOT = Path(__file__).resolve().parents[2]
FONTS = ROOT / "clients" / "defold" / "fonts"
SRC = ROOT / "out" / "fonts_src"
LOC = ROOT / "clients" / "defold" / "data" / "locales"
BASE_LOC = ROOT / "content" / "base" / "locales"
SCEN = ROOT / "content" / "scenarios"

NON_CJK = ["en", "ru", "es", "pt", "de", "fr", "it"]
CJK = {
    "ja": {"sans": ("NotoSansJP-Regular.ttf", 400, "NotoSansJP-Regular-subset.ttf"),
           "serif": ("NotoSerifJP-Bold.ttf", 700, "NotoSerifJP-Bold-subset.ttf"),
           "lic": "OFL-NotoSansJP.txt", "names": "NotoSansJP"},
    "ko": {"sans": ("NotoSansKR-Regular.ttf", 400, "NotoSansKR-Regular-subset.ttf"),
           "serif": ("NotoSerifKR-Bold.ttf", 700, "NotoSerifKR-Bold-subset.ttf"),
           "lic": "OFL-NotoSansKR.txt", "names": "NotoSansKR"},
    "zh": {"sans": ("NotoSansSC-Regular.ttf", 400, "NotoSansSC-Regular-subset.ttf"),
           "serif": ("NotoSerifSC-Bold.ttf", 700, "NotoSerifSC-Bold-subset.ttf"),
           "lic": "OFL-NotoSansSC.txt", "names": "NotoSansSC"},
}
SYMBOLS = "·—–…«»“”‘’›×−‰€™№°"
ASCII = "".join(chr(c) for c in range(32, 127))


def read_locale(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def locale_chars(lang, include_base=True):
    chars = set(SYMBOLS) | set(ASCII)
    files = [LOC / f"client_{lang}.json", LOC / f"politics_{lang}.json"]
    if include_base:
        files.append(BASE_LOC / f"{lang}.json")
    for p in files:
        if not p.exists():
            print("missing locale:", p.relative_to(ROOT))
            continue
        for v in read_locale(p).values():
            chars.update(ch for ch in str(v) if ch >= " " and ch != "\x7f")
    return chars


def scenario_en_chars():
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
            chars.update(ch for ch in v if ch >= " " and ch != "\x7f")
        elif isinstance(v, list):
            for x in v:
                collect(x)
        elif isinstance(v, dict):
            for x in v.values():
                collect(x)

    for p in SCEN.rglob("*.json"):
        try:
            walk(json.loads(p.read_text(encoding="utf-8")))
        except Exception as e:
            print("scenario read failed:", p, e)
    return chars


def defold_escape(s):
    out = []
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        else:
            out.append(ch)
    return "".join(out)


def extra_chars_string(chars):
    # Extra characters are sorted; ASCII printable characters are still listed explicitly so the
    # generated glyph set does not depend on the engine defaults.
    ordered = "".join(sorted(chars, key=lambda c: (ord(c) >= 127, ord(c))))
    return ordered


def set_font_extra(font_path, chars, font_rel=None):
    text = font_path.read_text(encoding="utf-8")
    lines = text.splitlines()
    out = []
    seen_font = False
    seen_extra = False
    for line in lines:
        if line.startswith("font:"):
            if font_rel is not None:
                out.append(f'font: "{font_rel}"')
            else:
                out.append(line)
            seen_font = True
        elif line.startswith("extra_characters:"):
            out.append("extra_characters: " + json.dumps(extra_chars_string(chars), ensure_ascii=False))
            seen_extra = True
        else:
            out.append(line)
    if not seen_extra:
        out.append("extra_characters: " + json.dumps(extra_chars_string(chars), ensure_ascii=False))
    font_path.write_text("\n".join(out) + "\n", encoding="utf-8")


def check_coverage(font_file, chars):
    f = TTFont(str(font_file))
    cmap = f.getBestCmap()
    missing = sorted(ch for ch in chars if ord(ch) not in cmap and ch not in "\n\r\t")
    f.close()
    return missing


def make_subset(src, dst, weight, chars):
    font = TTFont(str(src))
    if "fvar" in font:
        instantiateVariableFont(font, {"wght": weight}, inplace=True)
    cmap = font.getBestCmap()
    missing = sorted(ch for ch in chars if ord(ch) not in cmap and ch not in "\n\r\t")
    opts = subset.Options()
    opts.layout_features = ["*"]
    opts.name_IDs = ["*"]
    opts.name_languages = ["*"]
    opts.notdef_outline = True
    opts.recalc_bounds = True
    opts.drop_tables += ["DSIG", "BASE", "JSTF"]
    sub = subset.Subsetter(options=opts)
    sub.populate(unicodes=[ord(c) for c in chars if c not in "\n\r\t"])
    sub.subset(font)
    font.save(str(dst))
    font.close()
    return missing


def main():
    print("== non-CJK fonts")
    chars = set()
    for lang in NON_CJK:
        chars |= locale_chars(lang)
    chars |= scenario_en_chars()
    chars.discard("\ufeFF")
    print("unique chars:", len(chars))
    for fname, ttf in [("ui.font", "SourceSansPro-Regular.ttf"), ("label.font", "PTSerif-Bold.ttf"), ("heading.font", "PTSerif-Bold.ttf")]:
        p = FONTS / fname
        # Arrow "→" is only used in body text hardcoded in Lua (main font has it, PT Serif does not).
        font_chars = set(chars) | ({"→"} if fname == "ui.font" else set())
        missing = check_coverage(FONTS / ttf, font_chars)
        print(f"  {ttf}: missing {len(missing)}: {''.join(missing)[:120]!r}")
        set_font_extra(p, font_chars)

    print("== CJK subsets")
    en_names = scenario_en_chars()
    for lang, cfg in CJK.items():
        lc = locale_chars(lang)
        # Fallback names from scenarios, hardcoded arrow from Lua, symbols and all ASCII.
        lc |= en_names | {"→"}
        lc = {c for c in lc if ord(c) >= 32 and c != "\x7f"}
        print(f"  {lang}: {len(lc)} characters")
        for kind in ("sans", "serif"):
            src_name, weight, dst_name = cfg[kind]
            src = SRC / src_name
            dst = FONTS / dst_name
            if not src.exists():
                print("  missing source font:", src)
                sys.exit(1)
            missing = make_subset(src, dst, weight, lc)
            print(f"    {dst.name}: {dst.stat().st_size // 1024} KB; source missing {len(missing)}: {''.join(missing)[:80]!r}")
        # .font resources: clone the three base definitions, swap font file and extra characters
        for logical, base_font, rel in [("ui", "ui.font", f"/fonts/{cfg['sans'][2]}"),
                                        ("label", "label.font", f"/fonts/{cfg['serif'][2]}"),
                                        ("heading", "heading.font", f"/fonts/{cfg['serif'][2]}")]:
            base_text = (FONTS / base_font).read_text(encoding="utf-8")
            # Extra characters are language specific, not the union of all non-CJK locales.
            lines = []
            for line in base_text.splitlines():
                if line.startswith("font:"):
                    lines.append(f'font: "{rel}"')
                elif line.startswith("extra_characters:"):
                    lines.append("extra_characters: " + json.dumps(extra_chars_string(lc), ensure_ascii=False))
                else:
                    lines.append(line)
            (FONTS / f"{logical}_{lang}.font").write_text("\n".join(lines) + "\n", encoding="utf-8")
        for lic in (cfg["lic"], cfg["lic"].replace("NotoSans", "NotoSerif")):
            if (SRC / lic).exists():
                shutil.copyfile(SRC / lic, FONTS / lic)


if __name__ == "__main__":
    main()
