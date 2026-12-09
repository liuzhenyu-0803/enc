"""从固定显示表保留危险物的有效行、原属性判定和匹配顺序。"""
from xml.etree import ElementTree

NAMES = {"OBSTRN":"Obstruction", "UWTROC":"Rock", "WRECKS":"Wreck"}
TABLES = ("Simplified", "Paper", "Lines", "Plain", "Symbolized")


def hazard_lookup_source(xml):
    """危险物行只读取三个整型枚举和 VALSOU 的存在性。遇到新条件中止以便人工核查。"""
    rows = ElementTree.fromstring(xml).findall("lookups/lookup")
    owners = {(r.findtext("table-name"), r.get("RCID")): i for i,r in enumerate(rows)}
    source = ["// OpenCPN 5.14.2 chartsymbols.xml。由 hazard_lookup_source.py 按 FindBestLUP 次序提取。"]
    for name, kind in NAMES.items():
        for table in TABLES:
            group = [(i,r) for i,r in enumerate(rows) if r.get("name")==name and
                     r.findtext("table-name")==table and owners[table,r.get("RCID")]==i]
            for i,r in sorted(group,key=lambda p:(-len(p[1].findall("attrib-code")),int(p[1].get("id")),-p[0])):
                category = water = 0
                depth = False
                for predicate in r.findall("attrib-code"):
                    v = (predicate.text or "").strip()
                    if not v: continue
                    if v[:6] in ("CATWRK","CATOBS"): category = int(v[6:])
                    elif v[:6]=="WATLEV": water = int(v[6:])
                    elif v=="VALSOU": depth = True
                    else: raise ValueError(v)
                if r.findtext("disp-prio")!="Point Symbol": raise ValueError("new hazard priority")
                display = {"Displaybase":"true","Other":"false"}[r.findtext("display-cat")]
                program = r.findtext("instruction","")
                source.append(f'{{HazardKind::{kind}, LookupTable::{table}, {category}, {water}, '
                              f'{str(depth).lower()}, {display}, "{program}"}},')
    return "\n".join(source)+"\n"
