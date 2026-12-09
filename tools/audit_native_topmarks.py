"""用固定标签内 TOPMAR01 原函数的输出验证原生顶标过程及同位平台的实际渲染。"""
import csv
import io
import json
import re
import subprocess
import tempfile
from pathlib import Path
from xml.etree import ElementTree

from lookup_witnesses import match, predicates

REFERENCE = Path(__file__).resolve().parents[1] / "tests/data/portrayal-reference/topmar01-symbols.csv"
RELEASE = "Release_5.14.2"
PLATFORMS = {"none": [], "beacon": [("BCNLAT", 0)], "buoy": [("BOYLAT", 0)],
             "light-float": [("LITFLT", 0)], "light-vessel": [("LITVES", 0)],
             "nearby-buoy": [("BOYLAT", .00001)], "light": [("LIGHTS", 0)],
             "beacon-and-buoy": [("BCNLAT", 0), ("BOYLAT", 0)]}
SHAPES = [-1, *range(34), 99]


def function(source, signature):
    """取有完整函数定义的原文，结束大括号在固定标签内独占行首。"""
    pattern = re.escape(signature) + r"(?!\s*;).*?^\} *\r?$"
    found = re.search(pattern, source, re.MULTILINE | re.DOTALL)
    if not found:
        raise ValueError(f"固定标签缺少函数 {signature}")
    return found.group()


# 外壳仅提供函数需要的字符串、对象、指针数组及输入属性。全部平台分类与符号分支从标签读取。
BRIDGE = r"""
#include <iostream>
#include <vector>
#include <string>
#include <cstring>
#include <cstdlib>
#ifdef _WIN32
#define strncasecmp _strnicmp
#else
#include <strings.h>
#endif
#define _T(s) s
#define TRUE 1
#define FALSE 0
struct wxString : std::string {
    using std::string::operator=;
    void Append(const std::string& s) { append(s); }
    void Append(char c) { push_back(c); }
    size_t Len() const { return size(); }
    const char* mb_str() const { return c_str(); }
};
struct S57Obj;
struct wxArrayPtrVoid : std::vector<S57Obj*> {
    size_t GetCount() const { return size(); }
    S57Obj* Item(size_t n) { return at(n); }
    void Add(S57Obj* obj) { push_back(obj); }
};
struct Context { wxArrayPtrVoid* pFloatingATONArray; };
struct S57Obj { double x, y; int shape; const char* FeatureName; Context* m_chart_context; };
struct ObjRazRules { S57Obj* obj; };
bool GetIntAttr(S57Obj* obj,const char*,int& shape) { shape=obj->shape; return shape!=-1; }
"""
MAIN = r"""
int main() {
    int shape, count;
    while (std::cin >> shape >> count) {
        wxArrayPtrVoid floating;
        Context context{&floating};
        S57Obj top{0,0,shape,"TOPMAR",&context};
        ObjRazRules rules{&top};
        std::vector<std::string> names(count);
        std::vector<S57Obj> platforms(count);
        for (int i=0;i<count;++i) {
            auto* obj=&platforms[i];
            std::cin >> names[i] >> obj->x;
            obj->y=0; obj->FeatureName=names[i].c_str();
            auto* pFloatingATONArray=&floating;
            PLATFORM_CODE
        }
        auto* text=static_cast<char*>(TOPMAR01(&rules));
        std::cout << text << '\n';
        free(text);
    }
}
"""


def compiled_reference(repo):
    """用 CMake 与现有编译器执行固定标签的原始条件过程，临时生成物随上下文清理。"""
    def source(file):
        return subprocess.check_output(["git", "-C", str(repo), "show", f"{RELEASE}:{file}"]).decode("utf-8")
    csp = source("libs/s52plib/src/s52cnsy.cpp")
    chart = source("gui/src/s57chart.cpp")
    float_code = re.search(r"// set floating platform\s*(if\s*\(.*?pFloatingATONArray->Add\(obj\);\s*})",
                           chart, re.DOTALL).group(1)
    code = "\n".join([BRIDGE, function(csp, "wxArrayPtrVoid *GetChartFloatingATONArray(ObjRazRules *rzRules)"),
                      function(csp, "static int _atPtPos(S57Obj *objNew, wxArrayPtrVoid *curntList, int bSectorCheck)"),
                      function(csp, "static void *TOPMAR01(void *param)"), MAIN.replace("PLATFORM_CODE", float_code)])
    with tempfile.TemporaryDirectory(prefix="enc-topmar-oracle-") as tmp:
        folder = Path(tmp)
        (folder / "probe.cpp").write_text(code, encoding="utf-8")
        (folder / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.18)\nproject(topmark_oracle LANGUAGES CXX)\n"
            "add_executable(topmark_oracle probe.cpp)\n", encoding="utf-8")
        build = folder / "build"
        subprocess.run(["cmake", "-S", str(folder), "-B", str(build)], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["cmake", "--build", str(build), "--config", "Release"], check=True, stdout=subprocess.DEVNULL)
        binary = next(p for p in build.rglob("topmark_oracle*") if p.name in {"topmark_oracle.exe", "topmark_oracle"} and p.is_file())
        inputs = [f"{shape} {len(platforms)} " + " ".join(f"{name} {x}" for name, x in platforms)
                  for shape in SHAPES for platforms in PLATFORMS.values()]
        output = subprocess.check_output([str(binary)], input="\n".join(inputs).encode("ascii")).decode("ascii")
    codes = re.findall(r";SY\(([A-Z0-9]{8})\)\x1f\r?\n", output)
    if len(codes) != len(inputs):
        raise ValueError("原版 TOPMAR01 的返回数量或格式不符")
    result = io.StringIO()
    writer = csv.writer(result, lineterminator="\n")
    writer.writerow(["TOPSHP", *PLATFORMS])
    for i, shape in enumerate(SHAPES):
        writer.writerow([shape, *codes[i*len(PLATFORMS):(i+1)*len(PLATFORMS)]])
    return result.getvalue()


def verify_reference(repo):
    """运行源码而非从 SDK 推测预期。仓库只保存逐组合的可复现输出。"""
    if REFERENCE.read_text(encoding="utf-8") != compiled_reference(repo):
        raise ValueError("顶标预期表与固定版原函数的实际结果不同")
    print("upstream TOPMAR01 reference matched")


def check_topmarks(probe, symbols):
    """在 SDK 的查找、过程、同位识别和图形布局路径复验固定版输出。"""
    rows = list(csv.DictReader(REFERENCE.read_text(encoding="utf-8").splitlines()))
    if [int(row["TOPSHP"]) for row in rows] != SHAPES or set(rows[0]) != {"TOPSHP", *PLATFORMS}:
        raise ValueError("顶标原版样例不完整")
    # 固定版先选查找行，许多形状直接 SY；从 XML 独立确认每个输入是否应调用条件过程。
    entries = ElementTree.parse(symbols / "chartsymbols.xml").findall("lookups/lookup")
    effective = {(e.findtext("table-name"), int(e.get("RCID"))): (i, e) for i, e in enumerate(entries)}
    groups = {}
    for obj in ("TOPMAR", "DAYMAR"):
        for table in ("Paper", "Simplified"):
            matching = [(predicates(e), int(e.get("id")), -i, rcid, e.findtext("instruction", ""))
                        for (t, rcid), (i, e) in effective.items() if t == table and e.get("name") == obj]
            groups[obj, table] = sorted(matching, key=lambda x: (-len(x[0]), x[1], x[2]))
    inputs, expected = [], []
    for row in rows:
        for platform, definitions in PLATFORMS.items():
            peers = [{"name": name, "x": x, "y": 0} for name, x in definitions]
            # 原版 TOPSHP=1 在浮动和固定平台产生不同符号，直接从原版参考结果取得分类。
            floating = rows[2][platform] == rows[2]["buoy"]
            for obj in ("TOPMAR", "DAYMAR"):
                for table in ("Paper", "Simplified"):
                    attrs = {} if row["TOPSHP"] == "-1" else {"TOPSHP": row["TOPSHP"]}
                    group = groups[obj, table]
                    _, _, _, rcid, rule = next((r for r in group if all(match(attrs, p) for p in r[0])), group[0])
                    calls = "CS(TOPMAR01)" in rule
                    program = rule.replace("CS(TOPMAR01)", f"SY({row[platform]})")
                    names = re.findall(r"\bSY\(([^);,]{1,8})", program)
                    inputs.append(dict(table=table, object=obj, attributes=attrs, platforms=peers,
                                       floating=floating, symbols=names))
                    expected.append((row[platform], rcid, calls))
    output = subprocess.check_output([str(probe.resolve()), str(symbols.resolve())], input=json.dumps(inputs).encode())
    results = json.loads(output)
    if len(results) != len(inputs):
        raise ValueError("顶标 SDK 返回数量不符")
    routed = 0
    for sample, (glyph, rcid, calls), result in zip(inputs, expected, results):
        if (result["procedure"] != f"SY({glyph})" or result["rcid"] != rcid or result["callsTopmark"] != calls
                or result["missingSymbols"] or bool(sample["symbols"]) != bool(result["symbol"])):
            raise ValueError(f"顶标实际过程/布局不符合原版：{sample} -> {result}")
        routed += int(result["callsTopmark"])
    if not routed:
        raise ValueError("没有见证经选中的显示行进入顶标过程")
    print(f"TOPMAR01 shapes={len(rows)}, platform-scenes={len(PLATFORMS)}, "
          f"normal-lookup-procedure={routed}/{len(inputs)}")
