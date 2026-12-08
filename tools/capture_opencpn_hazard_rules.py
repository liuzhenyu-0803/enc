"""从固定版上游实跑两个 S-64 危险物的混合阈值条件过程。使用 x86 MSVC 开发者命令行。"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from capture_opencpn_reference import import_library

COMMIT = "bd6986a0854d89c662a3d3cab011e629337fcb88"
UNIT_SHA = "012d08bfc42a3c7e7a2e2032020365bb76eca00501efb9ae2c42975c4c77c743"
SYMBOLS = ("_parseList", "_DEPVAL01", "_UDWHAZ03", "CSQUAPNT01", "SNDFRM02", "OBSTRN04", "WRECKS02")


def extract(source):
    """取文件中的完整上游定义，跳过前置声明及保留在注释内的 GString 旧实现。"""
    lines = source.splitlines(keepends=True)
    sections = [source[source.index("#define UNKNOWN "):source.index("WX_DEFINE_ARRAY_DOUBLE")],
                next(line for line in lines if line.startswith("#define LISTSIZE "))]
    for name in SYMBOLS:
        signature = re.compile(r"^(?:static )?(?:wxString|void|double|int) +\*?" + name + r"\(")
        first = next(i for i, line in enumerate(lines) if signature.match(line) and ";" not in line
                     and (name != "SNDFRM02" or "S57Obj *obj" in line))
        last = next(i for i in range(first + 1, len(lines)) if lines[i].rstrip() == "}")
        sections.append("".join(lines[first:last + 1]))
    return "\n".join(sections)


def features(ogr, cell, layer, *options):
    """用 GDAL 从固定单元读取源记录或与点精确相交的水域。"""
    out = subprocess.check_output([ogr, "-ro", "-json", "-features", *options, cell, layer])
    return json.loads(out)["layers"][0]["features"]


def run(args, work):
    """编译真实条件过程，用源物标和上游 wxString 还原各条件指令。"""
    digest = hashlib.sha256(args.cell.read_bytes()).hexdigest()
    if digest != UNIT_SHA:
        raise ValueError("Expected the original AA5DBASE.000 edition 1")
    source = subprocess.check_output(["git", "-C", args.source, "show", COMMIT + ":libs/s52plib/src/s52cnsy.cpp"])
    (work / "upstream_hazards.inc").write_bytes(extract(source.decode()).encode())
    (work / "wx").mkdir()
    shutil.copy(args.wx_include / "wx/msw/setup.h", work / "wx/setup.h")
    library = import_library(work, args.install / "wxbase32u_vc14x.dll")
    harness = Path(__file__).resolve().with_suffix(".cpp")
    exe = work / "rules.exe"
    subprocess.run(["cl", "/nologo", "/EHsc", "/MD", "/std:c++17", "/utf-8", "/DWXUSINGDLL", "/DwxNO_AUTOLIB",
                    "/DUNICODE", "/D_UNICODE", "/D__WXMSW__", "/D_CRT_SECURE_NO_WARNINGS", "/I" + str(work),
                    "/I" + str(args.wx_include), str(harness), "/link", "/out:" + str(exe), library],
                   cwd=work, check=True)
    env = dict(os.environ, PATH=str(args.install) + os.pathsep + os.environ["PATH"])
    results = []
    objects = []
    for layer, rcid in [("WRECKS", 113), ("UWTROC", 114)]:
        point, = features(args.ogr, args.cell, layer, "-where", f"RCID={rcid}")
        x, y = map(str, point["geometry"]["coordinates"][:2])
        water, = features(args.ogr, args.cell, "DEPARE", "-spat", x, y, x, y)
        area = water["properties"]
        if area["RCID"] != 111:
            raise ValueError("Unexpected associated water for fixed reference point")
        objects.append(dict(object=layer, rcid=rcid, coordinates=point["geometry"]["coordinates"],
                            VALSOU=point["properties"]["VALSOU"], WATLEV=point["properties"]["WATLEV"],
                            area={key: area[key] for key in ("RCID", "DRVAL1", "DRVAL2")}))
        fields = [f"{key}={value}" for key, value in point["properties"].items()]
        for contour, depth in [(10, 10), (5, 5), (5, 10), (5, 11), (11, 11)]:
            raw = subprocess.check_output([exe, str(contour), str(depth), layer, str(area["DRVAL1"]),
                                           str(area["DRVAL2"]), *fields], env=env).decode("ascii")
            results.append(dict(object=layer, rcid=rcid, safetyContour=contour, safetyDepth=depth,
                                instructions=[s for s in re.split(r"[;\x1f]", raw) if s]))
    return dict(commit=COMMIT, sha256Cell=digest, source="libs/s52plib/src/s52cnsy.cpp",
                sha256Source=hashlib.sha256(source).hexdigest(), functions=SYMBOLS, objects=objects, results=results)


def main():
    """用固定输入写出规则证据；上游源码、临时库与测试程序仅保留在临时目录中。"""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source","install","wx-include","cell","ogr","output"):
        parser.add_argument("--"+name,type=Path,required=True)
    args = parser.parse_args()
    args.wx_include = args.wx_include.resolve()
    args.install = args.install.resolve()
    with tempfile.TemporaryDirectory(prefix="enc-rule-") as temp:
        report = run(args,Path(temp))
    args.output.write_text(json.dumps(report,indent=2)+"\n",encoding="utf8")


if __name__ == "__main__":
    main()
