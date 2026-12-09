"""将五张表分别输入固定版 FindBestLUP 与 SDK。使用 MSVC 开发者环境，或传入 GCC/Clang。"""
import argparse
import csv
import io
import json
from pathlib import Path
import re
import subprocess
import tempfile
from xml.etree import ElementTree

from lookup_witnesses import witnesses

COMMIT = "bd6986a0854d89c662a3d3cab011e629337fcb88"


def source(repo, path):
    """读取标记提交中指定文件的精确字节。"""
    return subprocess.check_output(["git","-C",repo,"show",f"{COMMIT}:{path}"])


def run(args):
    """同时覆盖源行、自身缺项、列表换序、数值编码、未知物标，以及真实空数值哨兵。"""
    src = source(args.source, "libs/s52plib/src/s52plib.cpp").decode().splitlines(keepends=True)
    bodies = []
    for name in ("int CompareLUPObjects(", "LUPrec *s52plib::FindBestLUP("):
        first = next(i for i,line in enumerate(src) if line.startswith(name))
        end = next(i for i in range(first+1,len(src)) if src[i].rstrip()=="}")
        bodies.append("".join(src[first:end+1]))
    xml = source(args.source, "data/s57data/chartsymbols.xml")
    if xml.replace(b"\r\n",b"\n")!=(args.symbols/"chartsymbols.xml").read_bytes().replace(b"\r\n",b"\n"):
        raise ValueError("显示表不属于指定版本")
    entries = ElementTree.fromstring(xml).findall("lookups/lookup")
    dictionary = csv.DictReader(io.StringIO(source(args.source,"data/s57data/s57attributes.csv").decode()))
    types = {r["Acronym"]:r["Attributetype"] for r in reversed(list(dictionary))}
    compiled_types = (Path(__file__).resolve().parents[1] /
                      "third_party/opencpn/portrayal/lookup_numeric_attributes.inc").read_text(encoding="utf-8")
    used = {a.text[:6] for e in entries for a in e.findall("attrib-code") if a.text and len(a.text)>=6}
    for label, numeric_types in (("integerAttributes","EI"),("realAttributes","F")):
        actual = re.findall(r'"([^"]+)"',compiled_types.split(label+"[]{",1)[1].split("};",1)[0])
        expected = sorted(key for key in used if types.get(key,"?") in numeric_types)
        if actual!=expected: raise ValueError("属性类型表与固定 S-57 字典不同：" + label)
    final, records, inputs = {}, [], []
    for i,e in enumerate(entries):
        tbl, obj = e.findtext("table-name"), e.get("name")
        # 五个 _RDOCAL 草案行的类名长于 S-57 六字节，原 BuildLookup 会写满 OBCL[7] 而不终止。
        if len(obj.encode())>6: continue
        attrs = [a.text for a in e.findall("attrib-code") if a.text]
        records.append("\t".join(("row",tbl,obj,e.get("RCID"),e.get("id"),*attrs)))
        final[tbl,e.get("RCID")]=i+1
    for _, original in witnesses(entries,final).values():
        table,obj,attrs=original["table"],original["object"],dict(original["attributes"])
        attrs={k:("0" if v=="~" and types.get(k) in ("F","E","I") else v) for k,v in attrs.items()}
        def query(attributes):
            inputs.append(dict(table=table,object=obj,attributes=attributes))
        query(attrs)
        for k,v in attrs.items():
            query({name:val for name,val in attrs.items() if name!=k})
            if types.get(k) in ("E","I") and v.isdigit():
                query(dict(attrs,**{k:"00"+v}))
            elif types.get(k)=="L":
                query(dict(attrs,**{k:v+",99"}))
                query(dict(attrs,**{k:",".join(reversed(v.split(",")))}))
            elif types.get(k)=="F":
                query(dict(attrs,**{k:"2147483641"}))
    for table in ("Simplified","Paper","Lines","Plain","Symbolized"):
        inputs.append(dict(table=table, object="ZZZZZZ", attributes={}))
    for key in ("", "DRVAL1", "DRVAL2"):
        for table in ("Plain","Symbolized"):
            inputs.append(dict(table=table, object="DEPARE",attributes={key:"2147483641"} if key else {}))
    for q in inputs:
        records.append("\t".join(("query",q['table'],q['object'],*(types.get(k,"S")+k+v for k,v in q["attributes"].items()))))
    harness=Path(__file__).with_suffix(".cpp").resolve()
    with tempfile.TemporaryDirectory(prefix="enc-findbestlup-") as tmp:
        work=Path(tmp)
        (work/"upstream_lookup.inc").write_text("\n".join(bodies),encoding="utf-8")
        if Path(args.compiler).stem.lower()=="cl":
            command=[args.compiler,"/nologo","/utf-8","/O2","/EHsc","/std:c++17","/D_CRT_SECURE_NO_WARNINGS","/I"+str(work),str(harness),"/Fereference.exe"]
        else:
            command=[args.compiler,"-std=c++17","-O2","-I"+str(work),str(harness),"-o",str(work/"reference.exe")]
        subprocess.run(command,cwd=work,check=True)
        results=subprocess.check_output([str(work/"reference.exe")],input=("\n".join(records)+"\n").encode(),cwd=work)
    actual=json.loads(subprocess.check_output([str(args.probe.resolve()),str(args.symbols.resolve())],input=json.dumps(inputs).encode()))
    expected=list(map(int,results.splitlines()))
    if len(actual)!=len(expected) or len(actual)!=len(inputs): raise ValueError("选行返回数量不符")
    for q,e,a in zip(inputs,expected,actual):
        if e!=a: raise ValueError(f"{q}: OpenCPN={e}, SDK={a}")
    print(f"FindBestLUP: {len(inputs)} exact RCID comparisons")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("source","probe","symbols"):
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--compiler",default="cl")
    run(parser.parse_args())
