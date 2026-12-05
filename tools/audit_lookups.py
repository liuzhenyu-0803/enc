"""复核固定版本的桌面查找表，定位每条规则的参考来源、验证场景和已知缺项。"""

import argparse
import csv
import hashlib
import io
import re
import sys
from collections import Counter, defaultdict
from itertools import groupby
from pathlib import Path
from xml.etree import ElementTree


INDEX = Path(__file__).resolve().parents[1] / "docs/verification/lookup-index.csv"
# 对 LF 字节取摘要，允许上游源码和 Windows 发行包使用不同换行。
SYMBOLS_SHA = "98aa40f56ec87706aecf282730bfc90ff197f2117ea3a7f8d21e3ecdeaaa7f81"
CLASSES_SHA = "06acd7c27d8b9cc0e02db9136aff60c9c95cfad2f5c0cbbd9cdf8aa4d07d8716"
BASE_TABLES = {"Simplified", "Plain", "Lines"}
NAV_POINTS = set("BOYCAR BOYINB BOYISD BOYLAT BOYSAW BOYSPP BCNCAR BCNISD BCNLAT BCNSAW BCNSPP "
                 "LIGHTS TOPMAR DAYMAR".split())

# 键为源查找记录号，只给实际有独立断言的分支建索引。直接断言的内容见文档中的同名场景。
# RCID 32120 在源表内有两个相同的陆地面条目，二者保留独立序号。
EVIDENCE = {
    "32075": ("sampled", "depth-unknown"),
    "32076": ("sampled", "depth-fill"),
    "32120": ("partial", "land-name"),
    "31791": ("sampled", "coast-dashed"),
    "31792": ("sampled", "coast-quality"),
    "31804": ("sampled", "depth-line"),
    "31805": ("sampled", "contour"),
    "31311": ("sampled", "sounding"),
    "31094": ("sampled", "lateral-marks"),
    "31095": ("sampled", "lateral-marks"),
    "31183": ("sampled", "lights"),
    "31155": ("sampled", "daymark-priority"),
    "31539": ("sampled", "topmarks"),
    "31540": ("sampled", "topmarks"),
    "31314": ("sampled", "topmarks"),
    "32136": ("partial", "coverage-boundary"),
    "31348": ("sampled", "wreck-remains"),
    "31349": ("sampled", "wreck-remains"),
    "32275": ("sampled", "wreck-remains"),
    "32276": ("sampled", "wreck-remains"),
    "31350": ("partial", "wreck-safety"),
    "32277": ("partial", "wreck-safety"),
    "32157": ("sampled", "floating-obstructions"),
    "31855": ("sampled", "floating-obstructions"),
    "31251": ("partial", "obstruction-safety"),
    "31328": ("partial", "obstruction-safety"),
}

GAP_GROUPS = {
    "dredging": "DRGARE SWPARE UNSARE",
    "restrictions": "ACHARE ACHBRT RESARE CTNARE PRCARE MILARE MIPARE DMPGRD CBLARE "
                    "PIPARE FSHGRD FSHZNE EXEZNE TESARE ICNARE",
    "traffic": "TSELNE TSEZNE TSSBND TSSCRS TSSLPT TSSRON FAIRWY DWRTCL DWRTPT TWRTPT "
               "RCRTCL RECTRC NAVLNE FERYRT ARCSLN ASLXIS ISTZNE SUBTLN",
    "structures": "SLCONS PONTON BRIDGE CBLOHD CBLSUB PIPOHD PIPSOL BERTHS HRBFAC HRBARE MORFAC",
    "other-aids": "LITFLT LITVES FOGSIG RADRFL RDOSTA RADSTA RADRNG RETRFL RTPBCN DISMAR LNDMRK PILPNT",
}
GAP_SCENE = {name: group for group, names in GAP_GROUPS.items() for name in names.split()}


def verified_bytes(path, sha):
    """核对输入版本，再将同一份字节交给解析器。"""
    data = path.read_bytes().replace(b"\r\n", b"\n")
    if hashlib.sha256(data).hexdigest() != sha:
        raise ValueError(f"输入版本或内容不匹配：{path}；需要 LF SHA-256 {sha}")
    return data


def read_classes(path):
    """保留大小写以及字典扩展编号，同名对象优先使用低编号的基础定义。"""
    rows = csv.DictReader(io.StringIO(verified_bytes(path, CLASSES_SHA).decode("utf-8")))
    result = {}
    for obj in sorted(rows, key=lambda row: int(row["Code"])):
        if obj["Acronym"]:
            result.setdefault(obj["Acronym"], obj)
    return result


def scope_of(entry, obj):
    """区分基础对象、通配和扩展；字典只用来划分待审输入，不代表适用的规范规则。"""
    if entry.get("name") == "######":
        return "fallback"
    if not obj:
        if (entry.findtext("display-cat") == "Mariners"
                or entry.get("name") in {"ownshp", "waypnt", "leglin"}):
            return "mariner-overlay"
        return "unresolved"
    code = int(obj["Code"])
    if 17000 <= code < 18000:
        return "inland"
    if code >= 1000:
        return "additional-catalog"
    if obj["Class"] in {"M", "G"}:
        if entry.findtext("type") not in obj["Primitives"].split(";"):
            return "geometry-review"
        return "geo-meta"
    return "auxiliary-catalog"


def classify(entry, scope):
    """给源表的一条属性/几何分支指定审核状态及复验或修复场景。"""
    if entry.findtext("table-name") not in BASE_TABLES:
        return "alternate-mode", "display-mode"
    if scope == "geometry-review":
        return "review", "catalog-geometry"
    if scope == "fallback":
        return "gap", "unknown-object"
    if scope in {"inland", "mariner-overlay"}:
        return "outside-input", "other-input"
    if scope != "geo-meta":
        return "review", "source-scope"
    name = entry.get("name")
    geom = entry.findtext("type")
    if entry.get("RCID") in EVIDENCE:
        return EVIDENCE[entry.get("RCID")]
    if not entry.findtext("instruction", "").strip():
        return "unverified-empty", "empty-rule"
    if name in NAV_POINTS and geom == "Point":
        return "unverified-branch", "nav-variants"
    if name == "COALNE" and geom == "Line":
        return "unverified-branch", "coast-dashed"
    if name in {"OBSTRN", "UWTROC"}:
        return "unverified-branch", "underwater"
    if name == "LNDARE":
        return "gap", "land-geometries"
    if name.startswith("M_"):
        return "gap", "meta-portrayal"
    return "gap", GAP_SCENE.get(name, "other-" + geom.lower())


def source_rows(xml, dictionary):
    """按文件顺序逐条读取；重复的 XML id 和 RCID 也有独立的 row。"""
    root = ElementTree.fromstring(verified_bytes(xml, SYMBOLS_SHA))
    result = []
    for ordinal, entry in enumerate(root.findall("lookups/lookup"), start=1):
        name = entry.attrib["name"]
        obj = dictionary.get(name)
        scope = scope_of(entry, obj)
        status, scene = classify(entry, scope)
        # 仅索引条件字段、操作类型和条件过程名；精确预期由 row 定位到本机源文件。
        instruction = entry.findtext("instruction", "")
        ops = dict.fromkeys(re.findall(r"\b([A-Z]{2})\(", instruction))
        result.append({
            "row": ordinal, "rcid": entry.attrib["RCID"], "id": entry.attrib["id"],
            "table": entry.findtext("table-name"), "geometry": entry.findtext("type"), "object": name,
            "predicates": "|".join(a.text or "" for a in entry.findall("attrib-code")),
            "category": entry.findtext("display-cat"), "priority": entry.findtext("disp-prio"),
            "ops": "|".join(ops), "procedures": "|".join(re.findall(r"\bCS\(([A-Z0-9_]+)", instruction)),
            "code": obj["Code"] if obj else "", "scope": scope, "status": status, "scene": scene,
        })
    return result


def ranges(numbers):
    """把同组连续序号压缩成闭区间，序号之间的间隔原样保留。"""
    parts = []
    for _, group in groupby(enumerate(numbers), key=lambda item: item[1] - item[0]):
        section = [n for _, n in group]
        parts.append(str(section[0]) if len(section) == 1 else f"{section[0]}-{section[-1]}")
    return " ".join(parts)


def compact_index(rows):
    """将相同表、审核状态和场景归并；逐条查找信息可按所列源行号还原。"""
    groups = defaultdict(list)
    columns = ("table", "geometry", "scope", "status", "scene")
    for entry in rows:
        groups[tuple(entry[col] for col in columns)].append(entry)
    buffer = io.StringIO(newline="")
    writer = csv.writer(buffer, lineterminator="\n")
    writer.writerow((*columns, "count", "objects", "rows"))
    for key, entries in sorted(groups.items()):
        writer.writerow((*key, len(entries), " ".join(sorted({r["object"] for r in entries})),
                         ranges([r["row"] for r in entries])))
    return buffer.getvalue()


def main():
    """默认复核仓库索引；可按对象、行号展开，或输出全部可追溯字段。"""
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("symbols", type=Path, help="OpenCPN 5.14.2 的 chartsymbols.xml")
    cli.add_argument("classes", type=Path, help="固定版 GDAL 的 s57objectclasses.csv")
    options = cli.add_mutually_exclusive_group()
    options.add_argument("--object", help="展开精确匹配的对象名称，区分大小写")
    options.add_argument("--row", type=int, help="展开从 1 开始的 XML lookup 序号")
    options.add_argument("--all", action="store_true", help="将逐行清单写到标准输出")
    options.add_argument("--update-index", action="store_true", help="按当前审核映射重建仓库索引")
    args = cli.parse_args()
    dictionary = read_classes(args.classes)
    rows = source_rows(args.symbols, dictionary)
    if args.all or args.object is not None or args.row is not None:
        selected = [r for r in rows if (args.object is None or r["object"] == args.object)
                    and (args.row is None or r["row"] == args.row)]
        if not selected:
            cli.error("没有匹配的对象或行号")
        writer = csv.DictWriter(sys.stdout, fieldnames=rows[0].keys(), lineterminator="\n")
        writer.writeheader()
        writer.writerows(selected)
        return
    index = compact_index(rows)
    if args.update_index:
        INDEX.write_bytes(index.encode("utf-8"))
    elif INDEX.read_text(encoding="utf-8") != index:
        raise ValueError("仓库索引与源表或审核映射不一致")
    print(f"lookup={len(rows)}; " + ", ".join(f"{k}={v}" for k, v in sorted(Counter(r["status"] for r in rows).items())))
    # 反查字典中有几何但三张选用表未给同名条目的对象，保留供正式资料判定。
    present = {(r["object"], r["geometry"]) for r in rows if r["table"] in BASE_TABLES}
    missing = sorted(f"{n}/{g}" for n, obj in dictionary.items()
                     if int(obj["Code"]) < 1000 and obj["Class"] in {"G", "M"}
                     for g in obj["Primitives"].split(";") if g and (n, g) not in present)
    print("dictionary-without-direct-lookup=" + " ".join(missing))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, ElementTree.ParseError) as error:
        sys.exit(str(error))
