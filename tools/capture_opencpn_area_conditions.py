"""在 x86 MSVC 开发者命令行中重采 OpenCPN 5.14.2 区域、位置质量和岸工规则。"""
import argparse
import csv
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from capture_opencpn_reference import import_library

COMMIT = "bd6986a0854d89c662a3d3cab011e629337fcb88"
ROOT = Path(__file__).resolve().parents[1]
FUNCTIONS = ("_parseList", "CSQUALIN01", "CSQUAPNT01", "QUAPOS01", "SLCONS03", "RESARE02", "_RESCSP01", "RESTRN01")


def source_at(repo, name):
    """始终从固定提交读文件，工作树可处于其他版本。"""
    return subprocess.check_output(["git", "-C", repo, "show", f"{COMMIT}:libs/s52plib/src/{name}"]).decode()


def extract(repo):
    """逐函数检查生产副本和原始源文件相同，再以 wx 的真实字符串实现编译。"""
    source = source_at(repo, "s52cnsy.cpp").splitlines(keepends=True)
    production = (ROOT / "third_party/opencpn/s52/area_conditions.inc").read_text(encoding="utf-8")
    functions = ["#define LISTSIZE 32\n"]
    for name in FUNCTIONS:
        signature = re.compile(r"^(?:static )?(?:wxString|void|int) +\*?" + name + r"\(")
        start = next(i for i, line in enumerate(source) if signature.match(line) and ";" not in line)
        end = next(i for i in range(start + 1, len(source)) if source[i].rstrip() == "}")
        body = "".join(source[start:end+1])
        if body not in production:
            raise ValueError("生产副本偏离固定源码: " + name)
        functions.append(body)
    table = "".join(source).split("Cond condTable[] = {", 1)[1].split('{"########"', 1)[0]
    if '"RESARE01"' in table or '"QUESMRK1"' in table:
        raise ValueError("此版本条件过程注册表发生变化")
    parser = source_at(repo, "s52plib.cpp").split("Rules *s52plib::StringToRules", 1)[1].split("return top;", 1)[0]
    if '"OP"' in parser:
        raise ValueError("此版本的指令解释器支持 OP")
    return "\n".join(functions)


def cases():
    """覆盖普通、符号化边界、每种单值、主次限制优先组合和两种质量来源。"""
    for sym in (0, 1):
        for proc in ("RESARE02", "RESTRN01", "RESARE01"):
            for restriction in (*range(1, 28), "1,3", "7,2", "7,11", "1,12", "6,12", "24,8"):
                yield proc, "RESARE", 3, sym, 0, {"RESTRN": str(restriction)}
            for cat in (*range(1, 29), "1,4", "4,25"):
                yield proc, "RESARE", 3, sym, 0, {"CATREA": str(cat)}
            for restriction in (None, 2, 3, 7, 14, 24):
                for cat in (None, 1, 4, 18, 24, 26):
                    yield proc, "RESARE", 3, sym, 0, {k:str(v) for k,v in (("RESTRN",restriction),("CATREA",cat)) if v}
            for restriction in (None, 2, 7):
                yield proc, "ACHARE", 3, sym, 0, {"RESTRN":str(restriction)} if restriction else {}
    for proc, obj in (("QUAPOS01", "COALNE"), ("QUAPOS01", "LNDARE"), ("SLCONS03", "SLCONS")):
        for primitive in (1, 2, 3):
            for quality in range(12):
                yield proc, obj, primitive, 0, quality, {}
                yield proc, obj, primitive, 0, 0, {"QUAPOS": str(quality)}
            for attr in ({"CONRAD":"1"}, {"CONRAD":"2"}, {"CONDTN":"1"}, {"CONDTN":"2"}, {"CATSLC":"6"},
                         {"CATSLC":"15"}, {"CATSLC":"16"}, {"WATLEV":"2"}, {"WATLEV":"3"}, {"WATLEV":"4"},
                         {"CONDTN":"2", "CATSLC":"15","WATLEV":"4"}, {"QUAPOS":"2","CONDTN":"2"}):
                yield proc, obj, primitive, 0, 0, attr


def main():
    """用隔离的临时编译目录运行实际规则，把原指令及显示结果写入证据表。"""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source","install","wx-include","output"):
        parser.add_argument("--"+name, type=Path, required=True)
    args = parser.parse_args()
    cases_list = list(cases())
    requests = []
    for proc, obj, primitive, sym, quality, attrs in cases_list:
        encoded = dict(attrs)
        if primitive == 1 and quality not in (0, 10):
            encoded.setdefault("QUAPOS", str(quality))
        requests.append(" ".join((proc, obj, str(primitive), str(sym), *(f"{k}={v}" for k,v in encoded.items()))))
    with tempfile.TemporaryDirectory(prefix="enc-area-cs-") as tmp:
        work = Path(tmp)
        (work / "upstream_area.inc").write_text(extract(args.source), encoding="utf-8")
        (work / "wx").mkdir()
        wx = args.wx_include.resolve()
        install = args.install.resolve()
        shutil.copy(wx / "wx/msw/setup.h", work / "wx/setup.h")
        lib = import_library(work, install / "wxbase32u_vc14x.dll")
        exe = work / "rules.exe"
        subprocess.run(["cl","/nologo","/EHsc","/MD","/O2","/std:c++17","/utf-8","/DWXUSINGDLL","/DwxNO_AUTOLIB",
                        "/DUNICODE","/D_UNICODE","/D__WXMSW__","/D_CRT_SECURE_NO_WARNINGS","/I"+str(work),"/I"+str(wx),
                        str(Path(__file__).resolve().with_suffix(".cpp")),"/link","/out:"+str(exe),lib], cwd=work, check=True)
        raw = subprocess.check_output([exe], input=("\n".join(requests)+"\n").encode("ascii"),
                                      env=dict(os.environ,PATH=str(install)+os.pathsep+os.environ["PATH"]))
        # 最后一项的输出可能为空，按记录换行移除一处结尾。
        lines = raw.decode("ascii").replace("\r\n","\n").removesuffix("\n").split("\n")
        if len(cases_list) != len(lines):
            raise ValueError("上游记录数不匹配")
    with args.output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(("procedure","object","primitive","symbolized","spatialQuality","attributes","instructions"))
        for (proc,obj,primitive,sym,quality,attrs),result in zip(cases_list,lines):
            commands = [cmd for cmd in result.strip(";\x1f").split(";") if cmd and not cmd.startswith("OP(")]
            writer.writerow((proc,obj,primitive,sym,quality," ".join(f"{k}={v}" for k,v in attrs.items()),";".join(commands)))


if __name__ == "__main__":
    main()
