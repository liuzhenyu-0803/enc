"""从固定提交抽取 SDK 实际调用的条件过程，逐字检查维护副本。"""
import argparse
from pathlib import Path
import re
import subprocess

from capture_opencpn_hazard_rules import COMMIT, extract
from audit_native_topmarks import function

ROOT = Path(__file__).resolve().parents[1]
TARGET = ROOT / "third_party/opencpn/portrayal/conditionals.inc"


def upstream(repo):
    """仅替换实例作用域、两个未初始化的值和 SYMINS 末尾分隔符的容量。"""
    src = subprocess.check_output(["git", "-C", str(repo), "show",
                                   COMMIT + ":libs/s52plib/src/s52cnsy.cpp"]).decode()
    signatures = ("wxArrayPtrVoid *GetChartFloatingATONArray(ObjRazRules *rzRules)",
                  "static int _atPtPos(S57Obj *objNew, wxArrayPtrVoid *curntList, int bSectorCheck)",
                  "static void *TOPMAR01(void *param)", "static void *DATCVR01(void *param)",
                  "static void *SYMINS01(void *param)", "static void *DEPARE01(void *param)",
                  "static void *DEPCNT02(void *param)")
    bodies = extract(src) + "\n" + "\n".join(function(src, sig) for sig in signatures)
    bodies = re.sub(r"^static (?=(?:void|wxString) \*)", "", bodies, flags=re.MULTILINE)
    bodies = bodies.replace("long quapos;", "long quapos = 0;")
    bodies = bodies.replace("double drval1, drval2;", "double drval1, drval2 = -1.0;")
    bodies = bodies.replace("char symins[80]", "char symins[81]")
    return src[:src.index('#include')] + bodies + "\n"


def main():
    """正常运行只核验；显式传入 --write 时重建仓库内的固定来源文件。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    text = upstream(args.repo)
    if args.write:
        TARGET.parent.mkdir(parents=True, exist_ok=True)
        TARGET.write_text(text, encoding="utf-8", newline="\n")
    elif TARGET.read_text(encoding="utf-8") != text:
        raise SystemExit("生产条件过程与固定来源不同")


if __name__ == "__main__":
    main()
