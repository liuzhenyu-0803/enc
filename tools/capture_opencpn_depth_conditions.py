"""在 x86 MSVC 开发者命令行中直接编译 OpenCPN 两个深度条件过程，导出独立指令和类别。"""
import argparse
import csv
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET

from capture_opencpn_hazard_rules import COMMIT
from capture_opencpn_reference import import_library

ATTRIBUTES = ("DRVAL1", "DRVAL2", "VALDCO", "QUAPOS")


def extract(path):
    """完整提取活动 C++ 函数体；较早注释中的 DEPCNT02A 和旧 GString 版本均不参与。"""
    source = subprocess.check_output(["git", "-C", path, "show", COMMIT + ":libs/s52plib/src/s52cnsy.cpp"]).decode()
    sections = []
    for name in ("DEPARE01", "DEPCNT02"):
        match = re.search(r"^static void \*" + name + r"\(void \*param\).*?^\}", source, re.M | re.S)
        if not match:
            raise ValueError("找不到固定上游定义 " + name)
        sections.append(match.group())
    return "\n\n".join(sections)


def cases():
    """四级水色、缺项与反序水深，以及真实线/线状水深区的容差和精度分支。"""
    for obj in ("DEPARE", "DRGARE"):
        for shallow, deep in ((None,None), (None,11), (-2,-1), (-1,0), (0,0), (0,1),
                              (1.9999,2.1), (2,2), (2,3), (9.9999,11), (10,9), (10,10.1),
                              (29.9999,31), (30,31), (30,30), (50,None), (10,None)):
            yield obj,"area",10,None,(shallow,deep,None,None)
        for requested in (2,10,30,60):
            yield obj,"area",requested,None,(10,20,None,None)
    for depth in (None,0,5,10,19.99989,19.99995,20,20.00005,20.00011,30):
        yield "DEPCNT","line",10,20,(None,None,depth,None)
    for quality in (None,0,1,2,4,9,10):
        for value in (5,10,20):
            yield "DEPCNT","line",10,20,(None,None,value,quality)
    for requested, selected, value in ((0,None,None),(3,None,3),(10,None,20),(30,None,40),(30,30,30)):
        yield "DEPCNT","line",requested,selected,(None,None,value,None)
    for shallow, deep in ((None,None),(None,9),(None,10),(5,None),(10,None),(5,9.9999),
                          (5,10),(10,10),(10.0001,12),(19.99995,21),(20.00011,21)):
        for quality in (None,4):
            yield "DEPARE","line",10,20,(shallow,deep,None,quality)


def capture(args, work):
    """使用安装的原版 wx DLL 和固定提交的函数，不链接 SDK。一次生成完整 TSV。"""
    install = args.install.resolve()
    include = args.wx_include.resolve()
    xml = (install / "s57data/chartsymbols.xml").read_bytes()
    if hashlib.sha256(xml).hexdigest() != "95b519c1b53e262f53a6d18ffe09aadbfd5d379e73854c98e251fb03141d046d":
        raise ValueError("预期 OpenCPN 5.14.2 的固定显示表")
    if any(row.get("name") in ("SAFECD","SAFECN") for row in ET.fromstring(xml).iter("lookup")):
        raise ValueError("此表需要实际加载其安全线伪对象")
    (work / "upstream_depth.inc").write_text(extract(args.source), encoding="utf-8")
    (work / "wx").mkdir()
    shutil.copy(include / "wx/msw/setup.h", work / "wx/setup.h")
    library = import_library(work, install / "wxbase32u_vc14x.dll")
    exe = work / "depth.exe"
    subprocess.run(["cl","/nologo","/EHsc","/MD","/O2","/std:c++17","/utf-8","/DWXUSINGDLL","/DwxNO_AUTOLIB",
                    "/DUNICODE","/D_UNICODE","/D__WXMSW__","/D_CRT_SECURE_NO_WARNINGS","/I"+str(work),
                    "/I"+str(include),str(Path(__file__).resolve().with_suffix(".cpp")),
                    "/link","/out:"+str(exe),library], cwd=work, check=True)
    env = dict(os.environ, PATH=str(install)+os.pathsep+os.environ["PATH"])
    result = io.StringIO(newline="")
    writer = csv.writer(result, delimiter="\t", lineterminator="\n")
    writer.writerow(("object","geometry","safetyContour","selected",*ATTRIBUTES,"instructions","displayBase","oracle"))
    for obj, geometry, requested, selected, values in dict.fromkeys(cases()):
        fields = [f"{k}={v}" for k,v in zip(ATTRIBUTES,values) if v is not None]
        raw = subprocess.check_output([exe,obj,geometry,str(requested),str(selected if selected is not None else 1e6),
                                       *fields], env=env).decode("ascii")
        cat, commands = raw.split("\n",1)
        commands = ";".join(filter(None,re.split(r"[;\x1f]",commands)))
        # 原版 DEPARE01 没有给缺失的 DRVAL2 初值；保留该 x86 程序的实测，单独标记。
        scope = "observed-x86" if geometry=="area" and values[1] is None else "defined"
        writer.writerow((obj,geometry,requested,selected,*values,commands,int(cat.strip()=="D"),scope))
    return result.getvalue()


def main():
    """编译、采集完成且所有进程均成功后才替换目标文件。"""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source","install","wx-include","output"):
        parser.add_argument("--"+name,required=True,type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="enc-depth-capture-") as tmp:
        result = capture(args,Path(tmp))
    args.output.write_bytes(result.encode("utf-8"))


if __name__ == "__main__":
    main()
