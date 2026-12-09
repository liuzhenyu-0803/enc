"""从固定版上游实跑两个 S-64 危险物的混合阈值条件过程。使用 x86 MSVC 开发者命令行。"""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET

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


def wreck_cases():
    """逐项改变 WRECKS02 的点面属性、水域浅限与设置；CATWRK=3 在外层由直接表行接管。"""
    for primitive in ("point", "area"):
        for category in (None, 1, 2, 4, 5):
            for level in (None, 1, 2, 3, 4, 5, 6, 7):
                yield primitive, 10, 5, "none", dict(CATWRK=category, WATLEV=level)
        for contour, water in ((19.99,20), (20,19.99), (20,20), (20.01,21)):
            yield primitive, contour, 5, water, dict(CATWRK=1, WATLEV=3, EXPSOU=1)
        for contour in (0, .01):
            for level in (3, 5):
                yield primitive, contour, 10, 10, dict(WATLEV=level)
        for expsou in (None, 1, 3):
            yield primitive, 10, 10, "none", dict(WATLEV=7, EXPSOU=expsou)
            yield primitive, 10, 10, 12, dict(WATLEV=7, EXPSOU=expsou)
        for measured in (None, 0, 9.99, 10, 19.99, 20, 20.01):
            for water, quality in ((9.99, None), (10,None), (10,"6,7")):
                yield primitive, 10, 5, water, dict(CATWRK=2, WATLEV=3, VALSOU=measured, QUASOU=quality)
        for quality in (1, 2, 4, 5, 6, 7, 8, 9, 10):
            yield primitive, 10, 5, 5, dict(QUAPOS=quality, VALSOU=8)
        yield primitive, 0, 10, "missing", dict(CATWRK=2, WATLEV=3)
        yield primitive, 10, 10, 15, dict(CATWRK=4, WATLEV=2)
        yield primitive, 30, 5, 30, dict(WATLEV=3, VALSOU=21)


def capture_wrecks(exe, env, target):
    """保存原版完整指令串及其对 m_DisplayCat 的副作用；none 为无关联水域，missing 为水域浅限缺失。"""
    attrs = ("CATWRK", "WATLEV", "VALSOU", "QUASOU", "QUAPOS", "EXPSOU")
    with target.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(("geometry", "safetyContour", "safetyDepth", "DRVAL1", *attrs, "instructions", "displayBase"))
        for primitive, contour, depth, water, values in wreck_cases():
            fields = [f"{name}={value}" for name, value in values.items() if value is not None]
            if primitive == "area": fields.append("--area")
            raw = subprocess.check_output([exe, str(contour), str(depth), "WRECKS", str(water), "40", "--category", *fields], env=env)
            cat, commands = raw.decode("ascii").split("\n", 1)
            instructions = ";".join(s for s in re.split(r"[;\x1f]", commands) if s)
            writer.writerow((primitive, contour, depth, water, *(values.get(k) for k in attrs), instructions, int(cat.strip() == "D")))


def obstruction_cases():
    """OBSTRN 的三种几何和 UWTROC 点分别改变阈值、关联水域、质量及属性缺项。"""
    for layer, primitive in (("OBSTRN","point"),("OBSTRN","line"),("OBSTRN","area"),("UWTROC","point")):
        for level in (None,1,2,3,4,5,6):
            for measured in (None,0,20,20.01):
                yield layer, primitive, 10, 5, "none", dict(WATLEV=level, VALSOU=measured)
        for expsou in (None,1,2,3):
            for water in (9.99,10):
                yield layer, primitive, 10, 5, water, dict(EXPSOU=expsou,WATLEV=3)
        for quality in (1,2,4,5,7,8,9,10):
            for water in (5,10):
                yield layer, primitive, 10, 5, water, dict(QUAPOS=quality,VALSOU=8,QUASOU="3,7")
        for measured in (9.99,10,19.99,20,20.01):
            yield layer, primitive, 10, 30, 10, dict(VALSOU=measured,WATLEV=3)
        for level in (3,5):
            for contour in (0,.01):
                yield layer, primitive, contour, 10, "missing", dict(WATLEV=level)
        if layer=="OBSTRN" and primitive=="area":
            for level in (None,1,3,4,5,7):
                for measured in (None,5,25):
                    yield layer, primitive, 10, 30, 5, dict(CATOBS=6,WATLEV=level,VALSOU=measured)


def capture_obstructions(exe, env, args):
    """CS 记录来自原函数；同版 XML 的直接查找行逐行保留 RCID、显示类别、原始指令。"""
    target = args.obstruction_matrix
    attrs = ("CATOBS", "WATLEV", "VALSOU", "QUASOU", "QUAPOS", "EXPSOU")
    with target.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(("source", "object", "geometry", "safetyContour", "safetyDepth", "DRVAL1", *attrs, "instructions", "displayBase"))
        for layer, primitive, contour, depth, water, values in obstruction_cases():
            fields = [f"{k}={v}" for k,v in values.items() if v is not None]
            if primitive != "point": fields.append("--" + primitive)
            raw = subprocess.check_output([exe, str(contour), str(depth), layer, str(water), "40", "--category", *fields], env=env)
            cat, commands = raw.decode("ascii").split("\n", 1)
            instructions = ";".join(s for s in re.split(r"[;\x1f]", commands) if s)
            writer.writerow(("OBSTRN04",layer,primitive,contour,depth,water,*(values.get(k) for k in attrs),instructions,int(cat.strip()=="D")))
        xml = args.install / "s57data/chartsymbols.xml"
        if hashlib.sha256(xml.read_bytes()).hexdigest() != "95b519c1b53e262f53a6d18ffe09aadbfd5d379e73854c98e251fb03141d046d":
            raise ValueError("Expected the pinned OpenCPN chart symbols")
        tables = {"Simplified":"point","Paper":"point","Lines":"line","Plain":"area","Symbolized":"symbolized"}
        for row in ET.parse(xml).findall(".//lookup[@name='OBSTRN']"):
            instructions = row.findtext("instruction")
            if "CS(" in instructions: continue
            table = row.findtext("table-name")
            values = {code.text[:6]: code.text[6:] or "5" for code in row.findall("attrib-code")}
            writer.writerow((table + "-" + row.get("RCID"),"OBSTRN",tables[table],10,5,10,
                             *(values.get(k) for k in attrs),instructions,int(row.findtext("display-cat")=="Displaybase")))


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
    subprocess.run(["cl", "/nologo", "/EHsc", "/MD", "/O2", "/std:c++17", "/utf-8", "/DWXUSINGDLL", "/DwxNO_AUTOLIB",
                    "/DUNICODE", "/D_UNICODE", "/D__WXMSW__", "/D_CRT_SECURE_NO_WARNINGS", "/I" + str(work),
                    "/I" + str(args.wx_include), str(harness), "/link", "/out:" + str(exe), library],
                   cwd=work, check=True)
    env = dict(os.environ, PATH=str(args.install) + os.pathsep + os.environ["PATH"])
    if args.wreck_matrix:
        capture_wrecks(exe, env, args.wreck_matrix)
    if args.obstruction_matrix:
        capture_obstructions(exe, env, args)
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
    parser.add_argument("--wreck-matrix",type=Path,help="另存固定版 WRECKS02 的属性组合和指令 TSV")
    parser.add_argument("--obstruction-matrix",type=Path,help="另存固定版 OBSTRN04 与直接查找行的指令 TSV")
    args = parser.parse_args()
    args.wx_include = args.wx_include.resolve()
    args.install = args.install.resolve()
    with tempfile.TemporaryDirectory(prefix="enc-rule-") as temp:
        report = run(args,Path(temp))
    args.output.write_text(json.dumps(report,indent=2)+"\n",encoding="utf8")


if __name__ == "__main__":
    main()
