"""在五张原版显示表的属性见证上执行原生图层绘制，按源行导出输出和证据边界。"""
import argparse
import csv
import json
import re
import subprocess
from collections import Counter, defaultdict
from pathlib import Path
from xml.etree import ElementTree

from audit_lookups import read_classes, source_rows
from audit_native_topmarks import check_topmarks, verify_reference
from lookup_witnesses import match, predicates


# 同一字段既用于查找也用于文字时，保持命中的行优先。数值为有效的 S-57 显示见证。
VALUES = {"OBJNAM": "Native witness", "INFORM": "Note", "NATSUR": "4", "ORIENT": "95",
          "VERCLR": "12", "VERCCL": "12", "VERCOP": "18", "VERCSA": "10", "CURVEL": "4.2",
          "COMCHA": "16", "VALMAG": "8", "HEIGHT": "12", "ELEVAT": "15", "VALSOU": "4.2",
          "DRVAL1": "5", "DRVAL2": "10", "VALDCO": "5"}

AREA_KEYS = {"RESARE01": (), "RESARE02": ("RESTRN","CATREA"), "RESTRN01": ("RESTRN",),
             "SLCONS03": ("QUAPOS","CONDTN","CATSLC","WATLEV"), "QUAPOS01": ("QUAPOS","CONRAD")}


def area_references():
    """索引独立 x86 原函数证据，按过程实际读取的参数匹配。"""
    samples = {}
    filename = Path(__file__).resolve().parents[1] / "tests/data/portrayal-reference/area-conditions.tsv"
    with filename.open(encoding="utf-8", newline="") as src:
        for case in csv.DictReader(src, delimiter="\t"):
            attrs = dict(pair.split("=",1) for pair in case["attributes"].split())
            key = area_key(case["procedure"], case["object"], int(case["primitive"]),
                           case["symbolized"]=="1", int(case["spatialQuality"]), attrs)
            cmds = case["instructions"]
            if key in samples and samples[key]!=cmds:
                raise ValueError(f"不同的源规则共用同一证据索引 {key}")
            samples[key]=cmds
    return samples


def area_key(procedure, obj, primitive, symbolized, spatial_quality, attrs):
    """限制过程不读取物标名；位置质量过程只区分岸线和其他物标。"""
    return (procedure, obj=="COALNE" if procedure=="QUAPOS01" else None, primitive,
            symbolized if procedure=="RESARE02" else False, spatial_quality,
            tuple(attrs.get(key) for key in AREA_KEYS[procedure]))


def native_cases(symbols, dictionary):
    xml = symbols / "chartsymbols.xml"
    source, probes = source_rows(xml, read_classes(dictionary))
    entries = ElementTree.parse(xml).findall("lookups/lookup")
    ranked = defaultdict(list)
    for order in probes:
        entry = entries[order - 1]
        row = source[order - 1]
        ranked[row["table"], row["object"]].append((order, int(row["id"]), predicates(entry)))
    for group in ranked.values():
        group.sort(key=lambda item: (-len(item[2]), item[1], -item[0]))
    area_samples = area_references()
    for row in source:
        if row["scope"] != "geo-meta" or row["selection"] != "candidate":
            continue
        order = row["row"]
        entry = entries[order - 1]
        instruction = entry.findtext("instruction", "")
        selected, request = probes[order]
        attrs = dict(request["attributes"])
        group = ranked[row["table"], row["object"]]

        def chosen(trial):
            return next((i for i, _, cond in group if all(match(trial, p) for p in cond)), group[0][0])

        for name, value in list(attrs.items()):
            if value == "~":
                attrs[name] = VALUES.get(name, "1")
        if "SYMINS" in attrs:
            attrs["SYMINS"] = {"Point": "SY(QUESMRK1)", "Area": "AC(DEPIT)", "Line": "LS(SOLD,1,CSTLN)"}[row["geometry"]]
        # 保留相同命中行，选用原版条件过程确实产生符号或底纹的见证。缺属性的反例另行逐项核对。
        if row["procedures"] == "WRECKS02" and row["geometry"] == "Point":
            attrs.update(CATWRK="1", WATLEV="3")
        if row["procedures"] == "OBSTRN04" and row["geometry"] == "Area" and attrs.get("CATOBS") == "6":
            attrs.setdefault("WATLEV", "3")
        # 给 TX/TE 需要的属性赋值，从而区分文字实际执行与仅仅选中了显示行。
        keys = re.findall(r"TX\(([A-Z_]{6})[,)]|TE\('[^']*','([A-Z_,]+)'", instruction)
        extras = [name for pair in keys for field in pair for name in field.split(",") if name in VALUES]
        if row["object"] in {"DEPARE", "DEPCNT", "DRGARE"}:
            extras += ["DRVAL1", "DRVAL2", "VALDCO"]
        for name in extras:
            if name not in attrs and chosen(dict(attrs, **{name: VALUES[name]})) == selected:
                attrs[name] = VALUES[name]
        if chosen(attrs) != selected:
            raise ValueError(f"属性样例不再匹配预期行 {order}")
        # _LUP2rules 以八个原始字节识别图形，固定表中也存在缺少闭括号的 SY。
        symbols_used = re.findall(r"\bSY\(([^);,]{1,8})", instruction)
        request = dict(request, attributes=attrs, symbols=symbols_used)
        if row["procedures"] in AREA_KEYS:
            primitive = {"Point":1, "Line":2, "Area":3}[row["geometry"]]
            key = area_key(row["procedures"],row["object"],primitive,row["table"]=="Symbolized",0,attrs)
            request["sourceCondition"] = area_samples[key]
            symbols_used += re.findall(r"\bSY\(([^);,]{1,8})",request["sourceCondition"])
        yield row, request, instruction, int(source[selected - 1]["rcid"])


def evaluate(row, request, instruction, expected, output):
    if output["rcid"] != expected:
        return "mismatch", f"expected RCID {expected}"
    if row["witness"] != "self":
        return "unreachable", f"matched RCID {expected}"
    if row["dictionary_absent"]:
        return "non-enc-attribute", row["dictionary_absent"]
    attrs = request["attributes"]
    expected_cs = request.get("sourceCondition")
    effective = instruction + ";" + (expected_cs or "")
    if expected_cs is not None and output.get("areaCondition")!=expected_cs:
        return "mismatch", f"expected CS {expected_cs!r}, got {output.get('areaCondition')!r}"
    required = set()
    for op, channel in (("SY", "symbol"), ("AC", "fill"), ("AP", "pattern"), ("LS", "edge"), ("LC", "edge")):
        if re.search(rf"\b{op}\(", effective):
            required.add(channel)
    # 固定表内 TE 均为单属性格式串，保留宽度、前导零和空格，与 SDK 输出逐字比较。
    texts = []
    for field, template, key in re.findall(r"TX\(([^,)]+)|TE\('([^']*)','([^']*)'", instruction):
        if template and key in attrs:
            value = float(attrs[key]) if "lf" in template else attrs[key]
            texts.append(template.replace("lf", "f") % value)
        elif field.startswith("'"):
            texts.append(field.strip("'"))
        elif field == "NATSUR" and field in attrs:
            sediments = {"4": "sand", "9": "rock", "11": "lava", "14": "coral"}
            texts.append(",".join(sediments[k] for k in attrs[field].split(",")))
        elif field in attrs:
            texts.append(attrs[field])
    # CS 的出墨方向来自固定版过程，并不等同于任意一项笔迹。无条件图示另行检查。
    proc = row["procedures"]
    if proc in {"TOPMAR01", "LIGHTS05", "SOUNDG02"}:
        required.add("symbol")
    elif proc == "SYMINS01":
        required.add({"Point": "symbol", "Line": "edge", "Area": "fill"}[row["geometry"]])
    elif proc == "DEPARE01":
        required.add("fill")
    elif proc in {"DEPCNT02", "DATCVR01"}:
        required.add("edge")
    elif proc in {"WRECKS02", "OBSTRN04"}:
        required.add("symbol" if row["geometry"] == "Point" else "edge")
    missing = sorted(k for k in required if not output[k])
    missing.extend(f"SY({name})" for name in output["missingSymbols"])
    missing.extend(f"text({content})" for content in (Counter(texts) - Counter(output["text"])).elements())
    if missing:
        return "missing", ",".join(missing)
    channels = [k for k in ("fill", "pattern", "edge", "symbol", "text") if output[k]]
    if not instruction.strip() and channels:
        return "unexpected-ink", ",".join(channels)
    if expected_cs=="" and not required and not texts and channels:
        return "unexpected-ink", ",".join(channels)
    if channels:
        return "emitted", ",".join(channels)
    if not instruction.strip():
        return "empty-rule", ""
    if expected_cs=="" and not required and not texts:
        return "empty-condition", proc
    return "missing", "no output from nonempty rule"


def check_land_quality(cases,probe,symbols):
    """原版 LNDARE 点的 QUAPOS01 在低精度时以完整规则链替换后续地名。"""
    inputs=[]
    for row,req,program,rcid in cases:
        if row["object"]!="LNDARE" or row["geometry"]!="Point" or "CS(QUAPOS01" not in program:
            continue
        for quality in (0,2):
            attrs=dict(req["attributes"],OBJNAM="LAND")
            inputs.append(dict(req,attributes=attrs,spatialQuality=quality,
                               symbols=["LNDARE01"]+(["LOWACC03"] if quality else [])))
    if len(inputs)!=4: raise ValueError(f"LNDARE point lookup count {len(inputs)}")
    output=json.loads(subprocess.check_output([str(probe.resolve()),str(symbols.resolve())],
                                              input=json.dumps(inputs).encode()))
    for item,result in zip(inputs,output):
        if result["missingSymbols"] or result["text"]!=([] if item["spatialQuality"] else ["LAND"]):
            raise ValueError(f"LNDARE CS suffix: {item} -> {result}")
    print("LNDARE QUAPOS01 symbol and conditional label:",len(inputs))


def check_hazard_branches(cases, probe, symbols):
    """从固定版源码采集表取有墨和无墨的属性组合，同一 RCID 下双向核对原生出图。"""
    fixtures = Path(__file__).resolve().parents[1] / "tests/data/portrayal-reference"
    captures = {}
    for name in ("wrecks02", "obstrn04"):
        with (fixtures / f"{name}-cases.tsv").open(encoding="utf-8", newline="") as source:
            captures[name.upper()] = list(csv.DictReader(source, delimiter="\t"))
    inputs, checks = [], []
    for row, request, _, rcid in cases:
        proc, shape = row["procedures"], row["geometry"]
        if proc == "WRECKS02" and shape == "Point":
            fields = ("CATWRK", "WATLEV")
            variants = [("", ""), ("1", "3")]
            water, safety = "none", "5"
        elif proc == "OBSTRN04" and shape == "Area" and request["attributes"].get("CATOBS") == "6":
            fields = ("CATOBS", "WATLEV")
            variants = [("6", ""), ("6", "3")]
            water, safety = "5", "30"
        else:
            continue
        for values in variants:
            attrs = dict(zip(fields, values))
            signature = dict(geometry=shape.lower(), safetyContour="10", safetyDepth=safety, DRVAL1=water,
                             VALSOU="", QUAPOS="", QUASOU="", EXPSOU="", **attrs)
            recorded, = [r for r in captures[proc] if r.get("source", proc) == proc and
                         all(r[k] == v for k, v in signature.items())]
            # RenderAreaToGL 处理非空 CS 后沿条件指令链走到底，故 CATOBS=6 的 AP 取决于返回指令。
            program = recorded["instructions"]
            names = re.findall(r"SY\(([^)]+)\)", program)
            fixture = dict(request, attributes={k: v for k, v in attrs.items() if v}, symbols=names,
                           safetyContour=10, safetyDepth=int(safety))
            if water != "none":
                fixture["waterDepth"] = float(water)
            inputs.append(fixture)
            checks.append((rcid, {key for op, key in (("SY", "symbol"), ("AC", "fill"), ("AP", "pattern"),
                                                       ("LS", "edge"), ("LC", "edge")) if op + "(" in program}))
    if len(inputs) != 8:
        raise ValueError(f"预期两个危险物条件分支各经过两张表，得到 {len(inputs)} 个输入")
    results = json.loads(subprocess.check_output([str(probe.resolve()), str(symbols.resolve())],
                                                 input=json.dumps(inputs).encode()))
    if len(results) != len(inputs):
        raise ValueError("原生返回的危险物数量与原版样例数量不一致")
    for sample, (rcid, expected), result in zip(inputs, checks, results):
        actual = {key for key in ("symbol", "fill", "pattern", "edge", "text") if result[key]}
        if result["rcid"] != rcid or actual != expected or result["missingSymbols"]:
            raise ValueError(f"危险物条件分支与原版不符：{sample} -> {result}; expected={expected}")
    print(f"WRECKS02/OBSTRN04 conditional presence and absence: {len(results)}")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--symbols", type=Path, required=True)
    cli.add_argument("--dictionary", type=Path, required=True)
    cli.add_argument("--probe", type=Path, required=True)
    cli.add_argument("--csv", type=Path, help="按 XML 源序导出全部候选的可复跑属性和原生输出")
    cli.add_argument("--verify-topmarks-from", type=Path, help="从本地 OpenCPN 源码编译固定标签的 TOPMAR01 并核对预期表")
    args = cli.parse_args()
    cases = list(native_cases(args.symbols, args.dictionary))
    requests = [request for _, request, _, _ in cases]
    process = subprocess.run([str(args.probe.resolve()), str(args.symbols.resolve())],
                             input=json.dumps(requests).encode("utf-8"), stdout=subprocess.PIPE, check=True)
    outputs = json.loads(process.stdout)
    if len(outputs) != len(cases):
        raise ValueError("原生返回的对象数和样例数不一致")
    counts = defaultdict(Counter)
    records = []
    failures = []
    for (row, request, instruction, rcid), output in zip(cases, outputs):
        status, detail = evaluate(row, request, instruction, rcid, output)
        counts[row["table"]][status] += 1
        report = {k: row[k] for k in ("row", "table", "rcid", "object", "geometry", "procedures")}
        report.update(status=status, detail=detail, attributes=json.dumps(request["attributes"], ensure_ascii=False),
                      instruction=instruction, condition=request.get("sourceCondition"),
                      **{k: output[k] for k in ("fill", "pattern", "edge", "symbol")})
        report["text"] = json.dumps(output["text"], ensure_ascii=False)
        records.append(report)
        if status in {"missing", "mismatch", "unexpected-ink"}:
            failures.append(f"row={row['row']} {row['table']}/{row['object']}/{row['rcid']} {detail}")
    if args.csv:
        with args.csv.open("w", encoding="utf-8", newline="") as out:
            writer = csv.DictWriter(out, fieldnames=records[0], lineterminator="\n")
            writer.writeheader()
            writer.writerows(records)
    for table in sorted(counts):
        print(table, dict(sorted(counts[table].items())))
    print("Area source instructions:", Counter("empty" if not r["condition"] else "draw" for r in records if r["condition"] is not None))
    if failures:
        raise SystemExit("\n".join(failures))
    if args.verify_topmarks_from:
        verify_reference(args.verify_topmarks_from)
    check_land_quality(cases,args.probe,args.symbols)
    check_hazard_branches(cases, args.probe, args.symbols)
    check_topmarks(args.probe, args.symbols)


if __name__ == "__main__":
    main()
