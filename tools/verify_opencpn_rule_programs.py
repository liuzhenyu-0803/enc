"""按海上 ENC 类和显示表逐行执行固定版 OpenCPN 的指令解析、图形、面积与文字循环。"""
import argparse
import csv
import json
import re
import subprocess
import tempfile
from collections import Counter, defaultdict
from pathlib import Path
from xml.etree import ElementTree

from audit_native_rules import native_cases
from audit_native_topmarks import function
from capture_opencpn_area_conditions import extract as verify_areas
from capture_opencpn_lights import portable, portable_box
from verify_opencpn_procedures import upstream, TARGET
from hazard_lookup_source import hazard_lookup_source
from verify_opencpn_lookups import COMMIT, source

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "tests/data/portrayal-reference"
TABLES = ("Simplified", "Paper", "Lines", "Plain", "Symbolized")


def verify_copies(repo,library,conditionals):
    """核验 SDK 执行的函数体和明确列出的移植变换。"""
    visibility=ROOT/"third_party/opencpn/portrayal/visibility.inc"
    checks=((TARGET,upstream(repo)),
            (TARGET.parent/"lights.inc",portable(conditionals)),
            (ROOT/"third_party/opencpn/geoprim/light_bounds.inc",portable_box(repo)))
    for path,expected in checks:
        if path.read_text(encoding="utf-8")!=expected: raise ValueError(f"上游函数内容不同 {path}")
    original=function(library,"bool s52plib::ObjectRenderCheckCat(").replace("s52plib::","",1).strip()
    local=visibility.read_text(encoding="utf-8")
    if local[local.index("bool ObjectRenderCheckCat("):].strip()!=original: raise ValueError("ObjectRenderCheckCat")
    verify_areas(repo)


def reference(src):
    """只截取原函数完整的解释器和三个 while 循环。保留原指针赋值和 switch。"""
    first=src.index("#define SCANFWRD")
    end=src.index("\n}",src.index("return top;",first))+2
    parts=[src[first:end]]
    for name,method in (("DoRenderObject","object"),("RenderAreaToGL","area"),("DoRenderObjectTextOnly","labels")):
        first=src.index("Rules *rules = rzRules->LUP->ruleList;",src.index("int s52plib::"+name+"("))
        end=src.index("rules = rules->next;",src.index("}  // switch",first))+len("rules = rules->next;")
        end=src.index("}",end)+1
        parts.append("void s52plib::"+method+"(ObjRazRules *rzRules) {\n"+src[first:end]+"\n}")
    return "\n".join(parts)


def condition_outputs():
    """从已提交的原版过程记录收集不同指令流，包括空值和原版控制符。"""
    outputs=defaultdict(set)
    for file,procedure in (("wrecks02-cases.tsv","WRECKS02"),("obstrn04-cases.tsv","OBSTRN04"),
                           ("lights05-cases.tsv","LIGHTS05"),("area-conditions.tsv",None),
                           ("depth-conditions.tsv",None)):
        with (FIXTURES/file).open(encoding="utf-8",newline="") as f:
            for row in csv.DictReader(f,delimiter="\t",quoting=csv.QUOTE_NONE):
                proc=procedure or row.get("procedure") or ("DEPCNT02" if row["object"]=="DEPCNT" else "DEPARE01")
                outputs[proc].add(row["instructions"])
    with (FIXTURES/"topmar01-symbols.csv").open(encoding="utf-8",newline="") as f:
        rows=csv.reader(f)
        next(rows)
        for row in rows:
            outputs["TOPMAR01"].update(f"SY({value})" for value in row[1:])
    return outputs


def class_report(groups, exceptions, count, csv_name):
    """每个类单列五表覆盖、调用的过程与无法由合法 ENC 选中的源行。"""
    out=["# 海上 ENC 物标与 OpenCPN 源码的逐类核对","",
         f"基准为 OpenCPN 5.14.2 的提交 \x60{COMMIT}\x60。核对 {len(groups)} 类、"
         f"{sum(sum(v['tables'].values()) for v in groups.values())} 条候选记录。"
         f"原版解释器和三个绘制循环共执行 {count:,} 组指令输入，各组依次比较解析结果、对象绘制、面填充、文字绘制，按顺序保留每一条指令和参数。","",
         f"[逐条查看 RCID、匹配条件、源指令、测试组数和例外原因]({csv_name})。","",
         "五表数字为候选记录数。对合法属性能选中的行，另核对运行时 RCID、显示优先级、显示类别及完整源指令。"
         "条件过程同时覆盖已记录的原函数输出、空返回和非空替换链。其输入属性和显示开关另由各过程的回归测试验证。","",
         "| 物标 | 简化点 | 纸图点 | 线 | 普通面界 | 符号面界 | 条件过程 |",
         "| --- | ---: | ---: | ---: | ---: | ---: | --- |"]
    for obj,values in sorted(groups.items()):
        out.append("| "+obj+" | "+" | ".join(str(values["tables"][t]) for t in TABLES)+
                   " | "+(", ".join(sorted(values["conditions"])) or "—")+" |")
    out+=["","## 无有效 ENC 属性见证的候选行","",
          "这些记录仍经过原版解释器的静态指令核对。下表记录固定版查表及对象字典给出的限制。","",
          "| 查找表 | 物标 | RCID | 原因 |","| --- | --- | ---: | --- |"]
    out.extend("| "+" | ".join(str(v) for v in r)+" |" for r in exceptions)
    out+=["","## 复跑","",
          "在已配置项目依赖的 MSVC 开发者 PowerShell 中运行。参数分别指向本地 OpenCPN 仓库、固定版资源、S-57 对象字典和 Release 探针。","",
          "```powershell",
          "python -B tools/verify_opencpn_rule_programs.py --source E:/projects/opencpn --symbols D:/OpenCPN/s57data --dictionary D:/OSGeo4W/apps/gdal/share/gdal/s57objectclasses.csv --probe build/task15/Release/native_rule_probe.exe --report docs/verification/rule-source-audit.md",
          "```","",
          "[源码核对工具](../../tools/verify_opencpn_rule_programs.py) · "
          "[原生绘制入口与条件过程证据](native-rule-coverage.md)",""]
    return "\n".join(out)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("source","probe","symbols","dictionary"):
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--compiler",default="cl")
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    xml=source(args.source,"data/s57data/chartsymbols.xml")
    if xml.splitlines()!=(args.symbols/"chartsymbols.xml").read_bytes().splitlines():
        raise ValueError("显示表来源不同")
    if hazard_lookup_source(xml)!=(ROOT/"third_party/opencpn/portrayal/hazard_lookups.inc").read_text(encoding="utf-8"):
        raise ValueError("危险物记录与固定版显示表不同")
    cases=list(native_cases(args.symbols,args.dictionary))
    groups=defaultdict(lambda:{"tables":Counter(),"conditions":set()})
    exceptions, records, requests, metadata, rows = [], [], [], [], []
    outputs=condition_outputs()
    conditions_source=source(args.source,"libs/s52plib/src/s52cnsy.cpp").decode()
    table=conditions_source.split("Cond condTable[] = {",1)[1].split("};",1)[0]
    registered=re.findall(r'^\s*\{"([^"]+)",\s*\w+\}',table,re.MULTILINE)
    registry=["@registry CS "+name for name in registered]
    root=ElementTree.fromstring(xml)
    for op,collection in (("SY","symbols/symbol"),("AP","patterns/pattern"),("LC","line-styles/line-style")):
        registry.extend("@registry "+op+" "+item.findtext("name") for item in root.findall(collection))
    # SOUNDG02 指示 RenderMPS 执行多点测深，SYMINS01 的内容由 NEWOBJ 携带。
    outputs["SOUNDG02"].add("MP();")
    outputs["DATCVR01"].add("LC(HODATA01)")
    outputs["SYMINS01"].update(("SY(QUESMRK1)","LS(SOLD,1,CSTLN)","AC(DEPIT)"))

    priorities=("No data","Group 1","Area 1","Area 2","Point Symbol","Line Symbol","Area Symbol","Routing","Hazards","Mariners")
    categories=("Displaybase","Standard","Other","Mariners")
    for row,req,program,rcid in cases:
        obj,table=row["object"],row["table"]
        group=groups[obj]
        group["tables"][table]+=1
        procedures=re.findall(r"CS\((.{8})",program)
        group["conditions"].update(procedures)
        reason=""
        if row["witness"]!="self" or row["dictionary_absent"]:
            reason=("优先命中 RCID "+str(rcid) if row["witness"]!="self" else "对象字典没有属性 "+row["dictionary_absent"])
            exceptions.append((table,obj,row["rcid"],reason))
        else:
            requests.append(dict(req,inspectLookup=True))
            metadata.append([rcid,priorities.index(row["priority"]),categories.index(row["category"] or "Other"),program])
        conditions={""}
        if procedures:
            # 两个专门的输入覆盖只有未知操作码、以及产生多个不同图元时外层后缀的执行位置。
            conditions.update(("OP(8---)","AC(DEPVS);LS(SOLD,1,CSTLN);SY(QUESMRK1);TX('x',3,2,1,'15110',0,0,CHBLK,21)"))
            for name in procedures: conditions.update(outputs[name])
        rows.append(dict(object=obj,table=table,xml_row=row["row"],source_rcid=row["rcid"],selected_rcid=rcid,
                         filters=row["predicates"],priority=row["priority"],category=row["category"] or "Other",
                         program=program,conditions="|".join(procedures),program_cases=len(conditions),
                         enc_witness="yes" if not reason else "no",witness_note=reason))
        for text in sorted(conditions): records.append("\t".join((str(row["rcid"]),obj,program,text)))
    actual=json.loads(subprocess.check_output([str(args.probe.resolve()),str(args.symbols.resolve())],
                                              input=json.dumps(requests).encode()))
    if len(actual)!=len(metadata): raise ValueError("生产查表返回数量不符")
    for a,e,req in zip(actual,metadata,requests):
        if a.get("lookup")!=e: raise ValueError(f"lookup {req}: {a} != {e}")
    src=source(args.source,"libs/s52plib/src/s52plib.cpp").decode()
    verify_copies(args.source,src,conditions_source)
    with tempfile.TemporaryDirectory(prefix="enc-source-programs-") as tmp:
        work=Path(tmp)
        (work/"upstream_rule_program.inc").write_text(reference(src),encoding="utf-8")
        harness=Path(__file__).resolve().with_suffix(".cpp")
        if Path(args.compiler).stem.lower()=="cl":
            command=[args.compiler,"/nologo","/utf-8","/O2","/EHsc","/std:c++17","/D_CRT_SECURE_NO_WARNINGS","/I"+str(work),str(harness),"/Fereference.exe"]
        else:
            command=[args.compiler,"-std=c++17","-O2","-I"+str(work),str(harness),"-o",str(work/"reference.exe")]
        subprocess.run(command,cwd=work,check=True)
        result=subprocess.check_output([str(work/"reference.exe")],input=("\n".join(registry+records)+"\n").encode())
    if int(result.strip())!=len(records): raise ValueError("执行组数与输入不符")
    if args.report:
        detail=args.report.with_suffix(".csv")
        with detail.open("w",encoding="utf-8",newline="") as stream:
            writer=csv.DictWriter(stream,fieldnames=rows[0],lineterminator="\n")
            writer.writeheader()
            writer.writerows(rows)
        args.report.write_text(class_report(groups,exceptions,len(records),detail.name),encoding="utf-8",newline="\n")
    print(f"{len(groups)} classes, {len(cases)} rows, {len(requests)} matched production records, {len(records)} parser/three-pass comparisons")


if __name__=="__main__":
    main()
