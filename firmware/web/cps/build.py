#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""WaveX Mini CPS, wavexradio.com: builds the one offline HTML file from src/.

    python3 build.py [--wasm] [OUT.html]

--wasm (or no build/web/wavex-mini.wasm yet) builds the firmware's screens for the page first (tests/web/build.sh). What the
page must know of the firmware (the apps' numbers, names, icons; the built-in themes; the APRS icons) is read from its
sources here, so the two can't drift apart."""
import base64, hashlib, json, os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(os.path.dirname(HERE))
VERSION = "1.0.7"
MODULES = ["mini", "proto", "ext", "zones", "pics", "themes", "plan", "edit", "csv", "presets", "store", "serial", "link", "pick", "grid", "emu", "app", "pages", "studio"]
OUT = os.path.join(HERE, "dist", "WaveX-Mini-CPS-1.0.7.html")
WASM = os.path.join(FW, "build", "web", "wavex-mini.wasm")
def read(*p): return open(os.path.join(HERE, *p), encoding="utf-8").read()
def fw(p): return open(os.path.join(FW, p), encoding="utf-8").read()
def rgb(r, g, b): return (r * 31 + 127) // 255 << 11 | (g * 63 + 127) // 255 << 5 | (b * 31 + 127) // 255
def firmware():
    ui, look_h, look_c, assets, wx, aprs = (fw("src/wavex/" + f) for f in ("ui.c", "look.h", "look.c", "assets.h", "wx.h", "aprs.c"))
    names = lambda src, first: [x.split("=")[0].strip() for x in re.sub(r"/\*.*?\*/", "", src[src.index(first):src.index("}", src.index(first))], flags=re.S).split(",") if x.strip()]
    col = {m[0]: rgb(*map(int, m[1:])) for m in re.findall(r"#define (C_\w+)\s+RGB\((\d+), (\d+), (\d+)\)", wx)}
    ids, icons = names(look_h, "AP_TEXT"), names(assets, "IC_RADIO")
    apps = [None] * ids.index("AP_COUNT")
    for a, ic, c, n in re.findall(r"\[(AP_\w+)\]\s*=\s*\{\s*(IC_\w+), (C_\w+), \"([^\"]+)\"", ui): apps[ids.index(a)] = [n, icons.index(ic), col[c]]
    if None in apps: sys.exit("ui.c ALL[]: an app isn't read: %s" % apps)
    built = [ids.index(a) for a in re.findall(r"AP_\w+", ui[ui.index("BUILT[] = {"):ui.index("};", ui.index("BUILT[] = {"))])]
    themes = []
    body = look_c[look_c.index("LOOK_TH[LOOK_THEMES] = {"):]
    for n, rest in re.findall(r"\{ \"([^\"]+)\",\s*(.*?) \},\n", body[:body.index("\n};")] + "\n"):
        v = [rgb(*map(int, m)) if m[0] else 0 for m in re.findall(r"RGB\((\d+), (\d+), (\d+)\)|\b0\b", rest)]
        if len(v) != 5: sys.exit("look.c: theme %s" % n)
        themes.append([n] + v)
    sym = dict(((t, c), n) for t, c, n in re.findall(r"\{ '(\\?.)', '(\\?.)', APRS_S_\w+, \"([^\"]+)\" \}", aprs))
    mine = re.findall(r"\{ '(.)', '(.)' \}", aprs[aprs.index("APRS_MY_SYM[APRS_MY_SYMS][2] = {"):][:400])[:8]
    return {"apps": apps, "built": built, "tools": ids.index("AP_TOOLS"), "themes": themes, "syms": [sym[m] for m in mine],
            "version": re.search(r'#else\s+#define WX_VERSION\s+"([^"]+)"', wx)[1]}
def main():
    args = [a for a in sys.argv[1:] if a != "--wasm"]
    if "--wasm" in sys.argv or not os.path.exists(WASM): subprocess.run(["sh", os.path.join(FW, "tests", "web", "build.sh")], check=True)
    html, css = read("src", "index.html"), read("src", "style.css") + read("src", "cps.css")
    ble = open(os.path.join(FW, "web", "phone", "ble.js"), encoding="utf-8").read()
    exports = re.findall(r"^export (?:const|function|class) (\w+)", ble, re.M)
    ble = "WX.Ble = (function () {\n%s\nreturn { %s };\n})();\n" % (re.sub(r"^export ", "", ble, flags=re.M), ", ".join(exports))
    js = '"use strict";\nwindow.WX = {};\nWX.TOOL_VERSION = "%s";\nWX.FW = %s;\n' % (VERSION, json.dumps(firmware())) + "\n".join((ble if m == "link" else "") + read("src", m + ".js") for m in MODULES)
    js += '\nWX.start("%s");\n' % base64.b64encode(open(WASM, "rb").read()).decode()
    for name, src in (("css", css), ("js", js)):
        if "</script" in src.lower() or "</style" in src.lower(): sys.exit("a closing tag inside the %s" % name)
    uri = lambda f: "data:image/png;base64," + base64.b64encode(open(os.path.join(HERE, "assets", f), "rb").read()).decode()
    build = hashlib.sha256((css + js + html).encode()).hexdigest()[:10]
    out = html.replace("{{CSS}}", css).replace("{{JS}}", js).replace("{{MARK}}", uri("mark-96.png")).replace("{{LOGO}}", uri("logo-128.png")).replace("{{VERSION}}", VERSION).replace("{{BUILD}}", build)
    left = re.findall(r"\{\{[A-Z0-9]+\}\}", out)
    if left: sys.exit("placeholders left: %s" % left)
    dst = args[0] if args else OUT
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    open(dst, "w", encoding="utf-8").write(out)
    print("wrote %s (%d bytes, build %s)" % (dst, len(out.encode()), build))
if __name__ == "__main__": main()
