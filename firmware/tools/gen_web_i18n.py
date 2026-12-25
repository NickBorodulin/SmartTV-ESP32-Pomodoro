"""Translate Russian static labels in assets/index.html with the public Google
Translate endpoint and inject a WEB_I18N dictionary into the page.

The generated dictionary is cached in tools/web_i18n_map.json.  Dynamic JS
messages are translated at runtime only when they match a dictionary entry.
"""
import json
import re
import sys
import time
import urllib.parse
import urllib.request
import ast
from html.parser import HTMLParser
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HTML = ROOT / "assets" / "index.html"
CACHE = ROOT / "tools" / "web_i18n_map.json"
LANGS = ["en", "de", "fr", "pt", "es", "it"]
BEGIN = "/* WEB_I18N_BEGIN */"
END = "/* WEB_I18N_END */"
CYR = re.compile(r"[\u0400-\u04ff]")


class Collector(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.skip = 0
        self.texts = set()

    def handle_starttag(self, tag, attrs):
        if tag in ("script", "style", "code", "pre"):
            self.skip += 1
        if self.skip:
            return
        for k, v in attrs:
            if k in ("placeholder", "title", "aria-label") and v and CYR.search(v):
                self.texts.add(v.strip())

    def handle_endtag(self, tag):
        if tag in ("script", "style", "code", "pre") and self.skip:
            self.skip -= 1

    def handle_data(self, data):
        if self.skip:
            return
        s = data.strip()
        if s and CYR.search(s):
            self.texts.add(s)


def strip_old_block(html):
    return re.sub(re.escape(BEGIN) + r".*?" + re.escape(END), "", html, flags=re.S)


def gtx(texts, lang):
    q = "\n".join(texts)
    url = ("https://translate.googleapis.com/translate_a/single?client=gtx&sl=ru&tl="
           + lang + "&dt=t&q=" + urllib.parse.quote(q))
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    data = json.loads(urllib.request.urlopen(req, timeout=40).read().decode("utf-8"))
    out = "".join(part[0] for part in data[0] if part and part[0] is not None)
    lines = out.split("\n")
    if len(lines) != len(texts):
        raise RuntimeError("batch split %d != %d" % (len(lines), len(texts)))
    return lines


def translate_one(text, lang):
    for attempt in range(4):
        try:
            return gtx([text], lang)[0]
        except Exception as e:
            if attempt == 3:
                raise
            time.sleep(1.0 + attempt)
    return text


def main():
    html = HTML.read_text(encoding="utf-8")
    clean = strip_old_block(html)
    col = Collector()
    col.feed(clean)
    # Also collect literal UI messages used by the script (setMsg, dynamic
    # labels). Only strings, never code identifiers.
    for sm in re.finditer(r"<script>(.*?)</script>", clean, re.S):
        script = sm.group(1)
        for lm in re.finditer(r"'(?:[^'\\]|\\.)*'|\"(?:[^\"\\]|\\.)*\"|`(?:[^`\\]|\\.)*`", script, re.S):
            lit = lm.group(0)
            try:
                val = lit[0] + lit[1:-1] + lit[-1]
                if lit[0] == "`":
                    if "${" in val:
                        continue
                    val = val.strip("`")
                else:
                    val = ast.literal_eval(val)
            except Exception:
                continue
            if not isinstance(val, str):
                continue
            s = val.strip()
            if s and CYR.search(s):
                col.texts.add(s)
    # Keep stable order; source Russian strings are the dictionary keys.
    sources = sorted(col.texts)

    cache = {}
    if CACHE.exists():
        cache = json.loads(CACHE.read_text(encoding="utf-8"))
    missing = []
    for s in sources:
        if s not in cache:
            missing.append(s)
    if missing:
        print("translating %d new strings..." % len(missing))
        batch = 12
        for lang in LANGS:
            for i in range(0, len(missing), batch):
                part = missing[i:i + batch]
                for attempt in range(4):
                    try:
                        vals = gtx(part, lang)
                        break
                    except Exception as e:
                        if attempt == 3:
                            print("batch failed for", lang, part[:2], e)
                            vals = [translate_one(x, lang) for x in part]
                        time.sleep(1.5)
                for src, val in zip(part, vals):
                    cache.setdefault(src, {})[lang] = val
                time.sleep(0.15)
                print(lang, min(i + batch, len(missing)), "/", len(missing), flush=True)
        CACHE.write_text(json.dumps(cache, ensure_ascii=False, indent=1), encoding="utf-8")

    # Drop stale keys that no longer occur in the page.
    cache = {s: cache[s] for s in sources if s in cache}
    by_lang = {lang: {s: cache[s][lang] for s in sources if s in cache and lang in cache[s]}
               for lang in LANGS}
    block = (BEGIN + "\nconst WEB_I18N=" + json.dumps(by_lang, ensure_ascii=False,
             separators=(",", ":")) + ";\n" + END)

    html, inserted = re.subn(r"<script>\s*const \$=",
                             lambda _m: "<script>\n" + block + "\nconst $=",
                             clean, count=1)
    if inserted != 1:
        raise SystemExit("could not find the script insertion point")
    HTML.write_text(html, encoding="utf-8", newline="\n")
    print("sources=%d embedded=%d" % (len(sources), sum(len(v) for v in by_lang.values())))


if __name__ == "__main__":
    main()
