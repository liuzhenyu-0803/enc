"""复核固定版本的桌面查找表，定位每条规则的参考来源、验证场景和已知缺项。"""

import argparse
import csv
import hashlib
import io
import sys
from collections import Counter, defaultdict
from itertools import groupby
from pathlib import Path
from xml.etree import ElementTree

from lookup_resources import Resources
from lookup_witnesses import check_runtime, witnesses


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

# 对桌面普通及符号化的查找行分别登记。本次有实际断言的行才有抽样标记。
EVIDENCE.update({
    "31224": ("sampled", "landmark2"), "31191": ("sampled", "landmark24"),
    "32462": ("sampled", "landmark38"), "31220": ("sampled", "ordinary-tower"),
    "31186": ("partial", "land-point"), "31836": ("sampled", "land-line"),
    "31771": ("partial", "bridge3"),
    "32092": ("sampled", "fairway43"), "32431": ("sampled", "fairway43"),
    "32038": ("sampled", "anchorage197"), "32377": ("sampled", "anchorage197"),
    "32202": ("partial", "restricted161"), "32543": ("partial", "restricted161"),
    "93668": ("partial", "reserve-text-synthetic"), "32081": ("partial", "dredged-area"),
    "32541": ("partial", "sensitive-areas"), "32542": ("partial", "sensitive-areas"),
    "32256": ("sampled", "unsurveyed"), "31347": ("sampled", "kelp64"),
    "32274": ("sampled", "kelp70"),
})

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


def route(entry, scope):
    """指出存在的读取/派发路径；专用绘图与通用指令解释器单独标记。"""
    obj, geom, table = entry.get("name"), entry.findtext("type"), entry.findtext("table-name")
    if scope in {"mariner-overlay", "inland"}:
        return "outside-input"
    if obj == "######":
        return "lookup-fallback"
    if obj in {"DEPARE", "DEPCNT", "COALNE", "SOUNDG"}:
        return "depth-coast"
    if obj in {"OBSTRN", "UWTROC", "WRECKS"}:
        return "hazard"
    if obj in NAV_POINTS and geom == "Point":
        return "nav" if table == "Simplified" or obj in {"LIGHTS", "TOPMAR"} else "lookup-paper-nav"
    if obj == "LNDARE" and geom == "Area":
        return "land-and-label"
    return "lookup"


def remaining_procedures(procedures, entry, route_name):
    """按生效的实际派发路径核对 CS；有入口只表明存在代码。"""
    obj = entry.get("name")
    supported = {
        "depth-coast": {"DEPARE01", "DEPCNT02", "QUAPOS01", "SOUNDG02"},
        "hazard": {"OBSTRN04", "WRECKS02"}, "nav": {"LIGHTS05", "TOPMAR01"},
    }
    if route_name in supported:
        known = supported[route_name]
    else:
        known = {"RESARE01", "RESARE02", "RESTRN01", "QUAPOS01", "SLCONS03",
                 "DATCVR01", "SYMINS01", "TOPMAR01"}
        if obj == "DRGARE":
            known.add("DEPARE01")
    return "|".join(name for name in procedures.split("|") if name and name not in known)


def source_rows(xml, dictionary):
    """将原始序号、覆盖关系、检查项与回归场景关联。相同 RCID 在同表内覆盖。"""
    root = ElementTree.fromstring(verified_bytes(xml, SYMBOLS_SHA))
    resources = Resources(root, xml.parent)
    entries = root.findall("lookups/lookup")
    keys = [(e.findtext("table-name"), e.get("name"), e.get("RCID")) for e in entries]
    final = {(table, rcid): i for i, (table, _, rcid) in enumerate(keys, 1)}
    probes = witnesses(entries, final)
    # 谓词相同的行由 XML id 决定先后，完全并列的后发行插在先前记录前面。
    matches = {}
    identical = {}
    for index in sorted(final.values(), key=lambda i: (int(entries[i-1].get("id")), -i)):
        entry = entries[index - 1]
        predicates = tuple(sorted((a.text or "").strip() for a in entry.findall("attrib-code")))
        match = (entry.findtext("table-name"), entry.get("name"), predicates)
        identical[index] = matches.setdefault(match, index)
    result = []
    for i, (entry, key) in enumerate(zip(entries, keys), 1):
        table, name, rcid = key
        obj = dictionary.get(name)
        scope = scope_of(entry, obj)
        path = route(entry, scope)
        allowed = {k for column in ("Attribute_A", "Attribute_B", "Attribute_C")
                   for k in (obj[column] if obj else "").split(";") if k}
        absent = sorted({(a.text or "")[:6] for a in entry.findall("attrib-code")} - allowed) if obj else []
        ops, cs, missing, syntax = resources.inspect(entry.findtext("instruction", ""))
        effective = final[table, rcid]
        selected = identical[effective]
        selection = "replaced" if i != effective else "duplicate-match" if selected != i else "candidate"
        sampled, scene = EVIDENCE.get(rcid, ("unsampled", GAP_SCENE.get(name, "other-" + entry.findtext("type").lower())))
        if selection != "candidate":
            sampled, scene = "not-selected", ""
        atlas = []
        if (scope == "geo-meta" and not absent and selection == "candidate" and probes[effective][0] == i
                and table in {"Paper", "Simplified"} and path in {"lookup", "lookup-paper-nav"}):
            atlas = resources.atlas_symbols(entry.findtext("instruction", ""))
        atlas_evidence = "three-png" if atlas else ""
        if {"BCNSTK82", "BCNSTK83", "TOPSHPD5"}.intersection(atlas):
            atlas_evidence = "three-png-transparent-dusk-night"
        result.append({
            "row": i, "rcid": rcid, "id": entry.get("id"), "table": table,
            "geometry": entry.findtext("type"), "object": name,
            "predicates": "|".join(a.text or "" for a in entry.findall("attrib-code")),
            "category": entry.findtext("display-cat"), "priority": entry.findtext("disp-prio"),
            "ops": ops, "procedures": cs, "unhandled_cs": remaining_procedures(cs, entry, path),
            "source_issues": missing, "unresolved_resources": resources.uncompensated(missing),
            "syntax": syntax, "code": obj["Code"] if obj else "",
            "dictionary_absent": "|".join(absent),
            "scope": scope, "selection": selection, "selected_row": selected,
            "witness_row": probes[effective][0],
            "witness": "self" if i == probes[effective][0] else "other",
            "route": path, "evidence": sampled, "scene": scene,
            "atlas_evidence": atlas_evidence, "atlas_symbols": "|".join(atlas),
        })
    return result, probes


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
    columns = ("table", "geometry", "scope", "selection", "witness", "route", "source_issues",
               "unresolved_resources", "dictionary_absent", "syntax", "unhandled_cs", "evidence", "scene",
               "atlas_evidence")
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
    cli.add_argument("--check-runtime", type=Path, help="可选，调用编译的 lookup_probe 逐条比较实际 SDK 选行")
    args = cli.parse_args()
    dictionary = read_classes(args.classes)
    rows, probes = source_rows(args.symbols, dictionary)
    if args.check_runtime:
        check_runtime(args.check_runtime, args.symbols.parent, rows, probes)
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
    print(f"lookup={len(rows)}")
    for field in ("selection", "evidence", "route"):
        print(field + "=" + str(dict(sorted(Counter(r[field] for r in rows).items()))))
    candidates = [r for r in rows if r["selection"] == "candidate"]
    print("candidate-selected-by-witness=" + str(sum(r["witness_row"] == r["row"] for r in candidates)))
    print("candidate-resource-issues=" + str(sum(bool(r["source_issues"]) for r in candidates)))
    print("candidate-unresolved-resources=" + str(sum(bool(r["unresolved_resources"]) for r in candidates)))
    print("candidate-unhandled-cs=" + str(sum(bool(r["unhandled_cs"]) for r in candidates)))
    print("candidate-source-syntax=" + str(sum(bool(r["syntax"]) for r in candidates)))
    atlas_rows = [r for r in candidates if r["atlas_evidence"]]
    print("marine-atlas-rows=" + str(len(atlas_rows)) + "; glyphs=" +
          str(len({name for r in atlas_rows for name in r["atlas_symbols"].split("|")})))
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
