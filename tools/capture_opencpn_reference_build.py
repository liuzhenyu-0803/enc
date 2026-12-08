"""用固定标签和已有的离线构建依赖编译 OpenCPN 参考程序，仅在配置读取时拆开两个航海员参数。"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile


UPSTREAM = "bd6986a0854d89c662a3d3cab011e629337fcb88"


def prepare(args):
    """导出干净标签，记录配置读取的全部改动，使用已存在的源包和 Windows 开发库。"""
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    src = work / "src"
    src.mkdir()
    archive = work / "opencpn.zip"
    subprocess.run(["git", "-C", args.source, "archive", "--output", archive, UPSTREAM], check=True)
    with zipfile.ZipFile(archive) as files:
        files.extractall(src)
    archive.unlink()
    # 这三处在原版均从同一配置值设置安全水深。个别测试图标会暂时用 -100，保留其原行为。
    changes = {}
    for path, expected, reader in [("gui/src/navutil.cpp", 1, ""), ("libs/s52plib/src/s52plib.cpp", 2, "pconfig->")]:
        file = src / path
        original_bytes = file.read_bytes()
        old = original_bytes.decode("utf-8")
        pattern = r"(?m)^( +)S52_setMarinerParam\(S52_MAR_SAFETY_DEPTH,\n( +)dval\);  // Set safety_contour and safety_depth the same"
        replacement = r'\g<1>' + reader + r'Read("ENC_REFERENCE_SAFETY_DEPTH", &dval, dval);\n\g<0>'
        new, count = re.subn(pattern, replacement, old)
        if count != expected:
            raise ValueError(f"{path} expected {expected} exact configuration sites, found {count}")
        file.write_bytes(new.encode())
        changes[path] = {"sites": count, "upstreamSha256": hashlib.sha256(original_bytes).hexdigest(),
                         "sha256": hashlib.sha256(file.read_bytes()).hexdigest()}
    # 运行时从发行包加载资源。此目标只编译应用，不打包或新生成翻译。
    cmake = src / "CMakeLists.txt"
    original = cmake.read_text(encoding="utf-8")
    if original.count("find_package(Gettext REQUIRED)") != 1:
        raise ValueError("Unexpected upstream translation configuration")
    cmake.write_bytes(original.replace("find_package(Gettext REQUIRED)", "find_package(Gettext QUIET)").encode())
    cache = src / "cache"
    cache.mkdir(exist_ok=True)
    shutil.copytree(args.buildwin, cache / "buildwin")
    wx = args.wx.resolve()
    configure = ["cmake", "-S", src, "-B", work / "build", "-G", "Visual Studio 17 2022", "-A", "Win32",
                 "-DwxWidgets_ROOT_DIR=" + str(wx), "-DwxWidgets_LIB_DIR=" + str(wx / "lib/vc14x_dll"),
                 "-DOCPN_BUILD_TEST=OFF", "-DOCPN_CI_BUILD=OFF", "-DSKIP_PLUGINS=ON",
                 "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"]
    for library, archive, checksum in [("shapelib", args.shapelib, "ccdcabbc685eb575120fa3eb61003280"),
                                       ("rapidjson", args.rapidjson, "badd12c511e081fec6c89c43a7027bce")]:
        if hashlib.md5(archive.read_bytes()).hexdigest() != checksum:
            raise ValueError(f"{library} archive differs from the upstream CMake checksum")
        dep = work / library
        dep.mkdir()
        subprocess.run(["tar", "-xf", archive.resolve(), "-C", dep, "--strip-components", "1"], check=True)
        configure.append("-DFETCHCONTENT_SOURCE_DIR_" + library.upper() + "_SRC=" + str(dep))
    (work / "inputs.json").write_text(json.dumps(changes, indent=2) + "\n", encoding="utf-8")
    subprocess.run(configure, check=True)
    build(work, changes)


def build(work, changes):
    """构建 Release，记录采集使用的可执行映像及配置读取来源。"""
    env = dict(os.environ)
    # 上游按项目和编译单元分别并行，共享工作站上保留两个工程、每工程至多两个编译器。
    env["_CL_"] = (env.get("_CL_", "") + " /utf-8 /MP2").strip()
    # MSBuild 的子进程删掉空环境变量。用 Git 支持的带引号形式原样传递配置，保留空值。
    count = int(env.get("GIT_CONFIG_COUNT", "0"))
    if count and any(env[f"GIT_CONFIG_VALUE_{i}"] == "" for i in range(count)):
        entries = [env.get("GIT_CONFIG_PARAMETERS", "")]
        for index in range(count):
            key = env[f"GIT_CONFIG_KEY_{index}"]
            value = env[f"GIT_CONFIG_VALUE_{index}"]
            entries.append("'" + (key + "=" + value).replace("'", "'\\''") + "'")
        env["GIT_CONFIG_PARAMETERS"] = " ".join(filter(None, entries))
        del env["GIT_CONFIG_COUNT"]
    subprocess.run(["cmake", "--build", work / "build", "--config", "Release", "--target", "opencpn",
                    "--parallel", "2"], check=True, env=env)
    exe = work / "build/Release/opencpn.exe"
    config = (work / "build/include/config.h").read_text(encoding="utf-8")
    version = re.search(r'^#define VERSION_FULL "([^"]+)"', config, re.M).group(1)
    date = re.search(r'^#define VERSION_DATE "([^"]+)"', config, re.M).group(1)
    report = dict(upstream=UPSTREAM, configVersion=f"Version {version} Build {date}",
                  inputKey="ENC_REFERENCE_SAFETY_DEPTH", inputs=changes,
                  sha256Application=hashlib.sha256(exe.read_bytes()).hexdigest())
    (work / "build.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def main():
    """所有路径由调用者提供，在空的工作目录编译；不会安装或替换发行程序。"""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "work", "buildwin", "wx", "shapelib", "rapidjson"):
        parser.add_argument("--" + name, type=Path, required=True)
    prepare(parser.parse_args())


if __name__ == "__main__":
    main()
