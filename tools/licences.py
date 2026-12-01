"""Collects the licence texts of everything that is delivered with Freepad into licenses/.

    python tools/licences.py <Qt's folder> <MinGW's folder> <KSyntaxHighlighting's source> <folder with SPDX licence texts>

Qt's own list of what it contains is its SBOM (Qt/<version>/<kit>/sbom). The texts are those of
https://github.com/spdx/license-list-data (text/*.txt).
"""
import collections, json, re, shutil, sys
from pathlib import Path

qt, mingw, ksh, spdx = map(Path, sys.argv[1:5])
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
