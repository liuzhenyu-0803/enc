"""从固定源码编译 TX、TE，与真实 wxWidgets 复核海上 ENC 五表的每一种文字参数组合。"""
import argparse
import csv
import io
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path
from xml.etree import ElementTree

from audit_lookups import read_classes, scope_of, verified_bytes, SYMBOLS_SHA
from capture_opencpn_area_conditions import COMMIT, ROOT
from capture_opencpn_reference import import_library


def source(repo, path):
    return subprocess.check_output(["git", "-C", repo, "show", f"{COMMIT}:{path}"]).decode()


def body(text, name):
    signature = re.search(r"^(?:int|wxString|char|S52_TextC|void) +\*?(?:s52plib|S57Obj)::"
                          + name + r"\(", text, re.M)
    return text[signature.start():text.index("\n}", signature.start()) + 2]


def extract(repo):
    plib = source(repo, "libs/s52plib/src/s52plib.cpp")
    obj = source(repo, "gui/src/s57obj.cpp")
    natsur = body(plib, "InitializeNatsurHash")
    if natsur not in (ROOT / "third_party/opencpn/portrayal/text_natsur.inc").read_text(encoding="utf-8"):
        raise ValueError("底质字典与固定源码不同")
    return "\n".join([body(obj, name) for name in ("GetAttributeIndex", "GetAttrValueAsString")] +
                     [natsur] + [body(plib, name) for name in ("_getParamVal", "_parseTEXT", "S52_PL_parseTX", "S52_PL_parseTE")])


def attribute_types(repo):
    data = csv.DictReader(io.StringIO(source(repo, "data/s57data/s57attributes.csv")))
    types = {}
    for row in sorted(data, key=lambda row: int(row["Code"])):
        types.setdefault(row["Acronym"], row["Attributetype"])
    production = (ROOT / "third_party/opencpn/portrayal/text_numeric_attributes.inc").read_text(encoding="utf-8")
    for name, kinds in (("Integer", "IE"), ("Real", "F")):
        keys = sorted(key for key, kind in types.items() if len(key) == 6 and kind in kinds)
        included = production.split("text" + name + "Keys[] = {", 1)[1].split("};", 1)[0]
        if re.findall(r'"([^"]+)"', included) != keys:
            raise ValueError(f"属性类型列表与固定源码不同 {name}")
    return types


def cases(install, dictionary):
    data = install / "s57data"
    classes = read_classes(dictionary)
    symbols = ElementTree.fromstring(verified_bytes(data / "chartsymbols.xml", SYMBOLS_SHA))
    commands = set()
    for row in symbols.findall("lookups/lookup"):
        if scope_of(row, classes.get(row.get("name"))) == "geo-meta":
            commands.update(re.findall(r"\b(?:TX|TE)\([^;]+", row.findtext("instruction") or ""))
    samples = dict(OBJNAM="South Buoy", NOBJNM="南标", COMCHA="16,71", ORIENT="-5.2", CURVEL="8.7654321",
                   INFORM="Danger,West", NATSUR="4,3,999,51,56", VALMAG="2.34567891", VERCLR="1.25",
                   VERCCL="0.25", VERCOP="6.75", VERCSA="3.45", ELEVAT="45.000009", HEIGHT="9.999999")
    for command in sorted(commands):
        names = re.findall(r"\b[A-Z]{6}\b", command)
        attrs = {key: samples.get(key, "5.25") for key in names}
        if "OBJNAM" in attrs:
            attrs["NOBJNM"] = samples["NOBJNM"]
        for flags in ("00", "11"):
            yield command, flags, attrs
        yield command, "00", {}
    layout = ",3,2,2,'15110',1,0,CHBLK,26)"
    for op, attrs in (("TX(OBJNAM", {"NOBJNM": "原名"}), ("TX(OBJNAM", {"OBJNAM":"Sea", "NOBJNM":"NOBJNM"}),
                      ("TX(VERCSA", {"VERCSA":"1.25"}), ("TX(OBJNAM='none'", {}),
                      ("TX(INFORM", {"INFORM":"a"*550}), ("TX(INFORM", {"INFORM":"标"*171}),
                      ("TX(ELEVAT", {"ELEVAT":"0.000000125"}), ("TX(VALMAG", {"VALMAG":"-0.000000125"}),
                      ("TX(VALMAG", {"VALMAG":"1000000"}), ("TX(HEIGHT", {"HEIGHT":"8.5"}), ("TX(NATSUR", {"NATSUR":"1,2,3,4,5,6,7,8,9,11,14,17,18,51,56"}),
                      ("TE('%s','SIGGEN'", {"SIGGEN":"03"}), ("TE('%d','SIGGEN'", {"SIGGEN":"2147483641"}),
                      ("TE('%f','ORIENT'", {"ORIENT":"12.3456789"}), ("TE('%d/%s','SIGGEN,OBJNAM'", {"SIGGEN":"2","OBJNAM":"R"}),
                      ("TE('%d','SIGGEN,OBJNAM'", {"SIGGEN":"3"})):
        yield op + layout, "11", attrs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "install", "wx-include", "dictionary", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    types = attribute_types(args.source)
    tests = list(cases(args.install, args.dictionary))
    requests = ["\t".join([flags, cmd] + [types[k]+k+"="+v for k, v in attrs.items()]) for cmd, flags, attrs in tests]
    with tempfile.TemporaryDirectory(prefix="enc-opencpn-text-") as tmp:
        work = Path(tmp)
        (work / "upstream_text.inc").write_text(extract(args.source), encoding="utf-8")
        (work / "wx").mkdir()
        wx = args.wx_include.resolve()
        install = args.install.resolve()
        shutil.copy(wx / "wx/msw/setup.h", work / "wx/setup.h")
        lib = import_library(work, install / "wxbase32u_vc14x.dll")
        exe = work / "reference.exe"
        subprocess.run(["cl", "/nologo", "/EHsc", "/MD", "/O2", "/std:c++17", "/utf-8", "/DWXUSINGDLL",
                        "/DwxNO_AUTOLIB", "/DUNICODE", "/D_UNICODE", "/D__WXMSW__", "/D_CRT_SECURE_NO_WARNINGS",
                        "/I"+str(work), "/I"+str(wx), str(Path(__file__).resolve().with_suffix(".cpp")),
                        "/link", "/out:"+str(exe), lib], cwd=work, check=True)
        output = subprocess.check_output([exe], input=("\n".join(requests)+"\n").encode(),
                                         env=dict(os.environ, PATH=str(install)+os.pathsep+os.environ["PATH"]))
        lines = output.decode().replace("\r\n", "\n").removesuffix("\n").split("\n")
        if len(lines) != len(tests):
            raise ValueError("原函数返回的行数与输入不同")
    with args.output.open("w", encoding="utf-8", newline="") as stream:
        stream.write("instruction\tfeet,national\tattributes\ttext\tcolor\tbody\tweight\thorizontal\tvertical\tx\ty\tgroup\n")
        for (cmd, flags, attrs), result in zip(tests, lines):
            stream.write("\t".join([cmd, flags, "|".join(k+"="+v for k,v in attrs.items()), result or "-"])+"\n")
    print(f"{len(tests)} original text results")


if __name__ == "__main__":
    main()
