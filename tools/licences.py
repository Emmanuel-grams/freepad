"""Collects the licence texts of everything that is delivered with Freepad into licenses/.

    python tools/licences.py <Qt's folder> <MinGW's folder> <KSyntaxHighlighting's source> <folder with SPDX licence texts>
                             <KSyntaxHighlighting's build folder> <GCC's libstdc++-v3/src/c++17/fast_float> <Inno Setup's folder>

Qt's own list of what it contains is its SBOM (Qt/<version>/<kit>/sbom). The texts are those of
https://github.com/spdx/license-list-data (text/*.txt).
"""
import collections, html, json, re, shutil, sys
from pathlib import Path

qt, mingw, ksh, spdx, kshb, ff, inno = map(Path, sys.argv[1:8])
out = Path(__file__).resolve().parent.parent / "licenses"
shutil.rmtree(out, ignore_errors=True)
out.mkdir()


def text(src, name):
    body = Path(src).read_text(encoding="utf8", errors="replace").replace("\r\n", "\n").rstrip() + "\n"
    (out / name).parent.mkdir(exist_ok=True)
    (out / name).write_text(body, encoding="utf8", newline="\n")


# the main ones
text(mingw / "licenses/gcc/COPYING3.LIB", "LGPL-3.0.txt")
text(mingw / "licenses/gcc/COPYING3", "GPL-3.0.txt")
text(mingw / "licenses/gcc/COPYING.RUNTIME", "GCC-runtime-exception.txt")
text(mingw / "licenses/winpthreads/COPYING", "winpthreads.txt")
text(mingw / "licenses/mingw-w64/COPYING.MinGW-w64-runtime.txt", "MinGW-w64-runtime.txt")
for f in sorted((ksh / "LICENSES").glob("*.txt")):
    text(f, "KSyntaxHighlighting/" + f.name)

# what the small formula reader learned from, and the installer
for l in ("ODbL-1.0", "CC-BY-4.0"):
    text(spdx / f"{l}.txt", f"{l}.txt")
text(inno / "license.txt", "Inno-Setup.txt")

# what is inside the C++ library, besides GCC's own
BAR = "-" * 100
header = next((mingw / "lib/gcc").rglob("bits/stl_algo.h")).read_text(encoding="utf8")
sgi = re.search(r"/\*\n \*\n( \* Copyright \(c\) 1994\n.*?) \*/", header, re.S).group(1)
sgi = re.sub(r"^ \* ?", "", sgi, flags=re.M).rstrip()
fast = []
for x in (ff / "fast_float.h").read_text(encoding="utf8").splitlines():
    if not x.startswith("//"):
        break
    fast.append(re.sub(r"^// ?", "", x).rstrip())
(out / "libstdc++.txt").write_text("\n".join([
    "Software of others inside GCC's C++ library (libstdc++-6.dll, and its headers, which are part of every C++ program).",
    "The library itself: GPL-3.0.txt with GCC-runtime-exception.txt.", "",
    BAR, "Containers and algorithms", "", sgi, "",
    BAR, "Reading decimal numbers (fast_float)", "", "\n".join(fast).strip(), "",
    BAR, "Writing decimal numbers (Ryu), Copyright 2018 Ulf Adams; shared pointers, Copyright (C) 2001, 2002, 2003 Peter Dimov,",
    "Copyright (C) 1998, 1999 Greg Colvin and Beman Dawes", "", (spdx / "BSL-1.0.txt").read_text(encoding="utf8").strip(), "",
    BAR, "The list of time zones (tzdata) is in the public domain.", ""]), encoding="utf8", newline="\n")

# what is inside KSyntaxHighlighting: its definitions are compiled in without their comments
TEXTS = {
    "MIT": "MIT", "LGPL": "LGPL-2.0-or-later", "LGPLv2": "LGPL-2.0-or-later", "LGPLv2+": "LGPL-2.0-or-later",
    "LGPLv2.1+": "LGPL-2.1-or-later", "LGPLv2.1+KDE e.V.": "LGPL-2.1-or-later", "LGPLv3": "../LGPL-3.0",
    "LGPL version 2.1, or version 3 or later versions approved by the membership of KDE e.V.; or any other license appoved by the emembership of KDE e.V.": "LGPL-2.1-or-later",
    "GPL": "GPL-2.0-only", "GPLv2": "GPL-2.0-only", "GPLv2+": "GPL-2.0-only", "GPLv3": "GPL-3.0-or-later", "GPLv3+": "GPL-3.0-or-later",
    "BSD": "BSD-3-Clause", "BSD3": "BSD-3-Clause", "BSD-3-Clause": "BSD-3-Clause", "New BSD License": "BSD-3-Clause", "GPL,BSD": "BSD-3-Clause",
    "CC0 Public Domain Dedication, version 1.0, as published by Creative Commons": "CC0-1.0",
    "Apache License 2.0": "Apache-2.0", "Apache & LGPL": "Apache-2.0", "Artistic": "Artistic-1.0", "FDL": "GFDL-1.3",
    "zlib/libpng": "Zlib", "LLVM Release License": "NCSA", "WTFPL": "WTFPL", "Public Domain": "", "": ""}
SHORT = {"LGPL-2.1-or-later": "LGPL 2.1 or 3, or later versions KDE e.V. approved", "CC0-1.0": "CC0 1.0"}
for l in ("Apache-2.0", "Artistic-1.0", "GFDL-1.3", "Zlib", "NCSA", "WTFPL"):
    f = spdx / f"{l}.txt"
    text(f if f.exists() else spdx / f"{l}-or-later.txt", f"KSyntaxHighlighting/{l}.txt")


def copyright_of(line):
    return re.sub(r"^SPDX-FileCopyrightText:\s*", "Copyright ", re.sub(r"^[\s*#=/]+", "", line).strip())


rights = re.compile(r"SPDX-FileCopyrightText:|copyright|\(c\) ?\d{4}|©", re.I)
not_rights = re.compile(r"<item|permission notice|copyright holder|above copyright|copyright notice|retain", re.I)
said = sorted({copyright_of(x) for f in (ksh / "src").rglob("*") if f.suffix in (".cpp", ".h") and "cli" not in f.parts
               for x in f.read_text(encoding="utf8", errors="replace").splitlines() if "SPDX-FileCopyrightText:" in x})
a = ["What is inside KSyntaxHighlighting (libKF6SyntaxHighlighting.dll), and who made it. The texts are next to this file.", "",
     BAR, "The library    MIT (MIT.txt)", *("  " + x for x in said), "",
     BAR, "The languages: name, licence as the definition states it (its text), who made it. Where a file states none, KDE publishes it",
     "in the same project as the others.", ""]
files = [Path(x) for x in re.findall(r"<file>([^<]+)</file>", (kshb / "data/syntax-data-xml.qrc").read_text(encoding="utf8"))]
for f in sorted(files, key=lambda f: f.name.lower()):
    t = f.read_text(encoding="utf8", errors="replace")
    tag = re.search(r"<language\b[^>]*>", t, re.S).group(0)
    attr = {k: re.sub(r"\s+", " ", html.unescape(v)).strip() for k, v in re.findall(r'\b(\w+)\s*=\s*"([^"]*)"', tag)}
    comments = "\n".join(re.findall(r"<!--(.*?)-->", t, re.S))
    licence = attr.get("license", "")
    if not licence and re.search(r"SPDX-License-Identifier:\s*MIT", comments):
        licence = "MIT"
    if not licence and "Library General Public License" in comments:
        licence = "LGPLv2+"
    file = TEXTS[licence]  # a new licence needs its text
    assert not file or (out / "KSyntaxHighlighting" / f"{file}.txt").exists(), file
    shown = SHORT[file] if len(licence) > 40 else licence or "not stated in the file"
    a.append(f"{attr['name']} ({f.name})    {shown}" + (f" ({file.removeprefix('../')}.txt)" if file else ""))
    who = [attr.get("author", "")] + [copyright_of(x) for x in comments.splitlines() if rights.search(x) and not not_rights.search(x)]
    a += ["  " + x for x in dict.fromkeys(who) if x]
a += ["", BAR, "The colour themes    MIT (MIT.txt)", ""]
for f in sorted((ksh / "data/themes").glob("*.theme")):
    m = json.loads(f.read_text(encoding="utf8"))["metadata"]
    assert "MIT" in m["license"], f
    c = m.get("copyright", [])
    a += [m["name"], *("  " + copyright_of(x) for x in ([c] if isinstance(c, str) else c))]
(out / "KSyntaxHighlighting/contents.txt").write_text("\n".join(a) + "\n", encoding="utf8", newline="\n")
print(len(files), "definitions")

# what is inside Qt's libraries
sbom = next((qt / "sbom").glob("qtbase-*.spdx.json"))
d = json.loads(sbom.read_text(encoding="utf8"))
packages = {p["SPDXID"]: p for p in d["packages"]}
links = collections.defaultdict(list)
for r in d["relationships"]:
    if r["relationshipType"] in ("DEPENDS_ON", "CONTAINS", "STATIC_LINK", "DYNAMIC_LINK"):
        links[r["spdxElementId"]].append(r["relatedSpdxElement"])
by_name = {p["name"]: i for i, p in packages.items()}
SHIPPED = ["Core", "Gui", "Widgets", "Network", "PrintSupport", "QWindowsIntegrationPlugin", "QJpegPlugin", "QGifPlugin", "QICOPlugin", "QSchannelBackendPlugin"]
found = {}


def follow(i, depth=0):
    if i in found or i not in packages or depth > 8:
        return
    found[i] = packages[i]
    for j in links[i]:
        follow(j, depth + 1)


for n in SHIPPED:
    follow(by_name[n])
parts = sorted((p for p in found.values() if "Qt-Commercial" not in p.get("licenseConcluded", "") and p.get("licenseConcluded") not in (None, "NOASSERTION", "NONE")), key=lambda p: p["name"].lower())
own = {x["licenseId"]: x["extractedText"] for x in d["hasExtractedLicensingInfos"]}
version = next(p["versionInfo"] for p in packages.values() if p["name"] == "Core")

lines = [f"Software of others inside Qt {version}'s libraries, as Qt lists it ({', '.join('Qt ' + n if not n.startswith('Q') else n for n in SHIPPED)}).",
         "Qt itself is under the GNU Lesser General Public License v3: LGPL-3.0.txt, which refers to GPL-3.0.txt.", "",
         "Portions of this software are copyright (c) The FreeType Project (www.freetype.org). All rights reserved.",
         "This software is based in part on the work of the Independent JPEG Group.",
         "The list of public suffixes inside Qt Network is under the Mozilla Public License 2.0; its source is at https://publicsuffix.org/list/.", ""]
needed = []
for p in parts:
    name = re.sub(r"^.*_Attribution_", "", p["name"]).removeprefix("Bundled")
    licence = p["licenseConcluded"]
    lines += ["-" * 100, f"{name}    {licence.replace('LicenseRef-', '')}"]
    c = (p.get("copyrightText") or "").strip()
    if c and c != "NOASSERTION":
        lines += ["  " + x.strip() for x in c.splitlines() if x.strip()]
    for l in re.findall(r"[\w.\-]+", licence):
        # one of those offered is enough
        if l in ("OR", "AND", "GPL-2.0-only", "WITH") or l in needed:
            continue
        needed.append(l)
lines += ["", "=" * 100, "The licences", ""]
for l in sorted(needed, key=str.lower):
    body = own.get(l) or (spdx / (l + ".txt")).read_text(encoding="utf8")
    lines += ["=" * 100, l.replace("LicenseRef-", ""), "", body.replace("\r\n", "\n").rstrip(), ""]
(out / "Qt-contains.txt").write_text("\n".join(lines) + "\n", encoding="utf8", newline="\n")
print(len(parts), "parts of Qt,", len(needed), "licences:", ", ".join(sorted(needed)))
for f in sorted(out.rglob("*.txt")):
    print("  ", f.relative_to(out), f.stat().st_size)
