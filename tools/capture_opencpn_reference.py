"""Capture an OpenCPN 5.14.2 chart-only reference on Windows.

Run from an x86 Visual Studio Developer Command Prompt for the x86 OpenCPN
distribution. Pass --wx-include pointing to wxWidgets 3.2.9's include directory
and --source pointing to the OpenCPN git checkout. No installation is modified.
"""
import argparse
import ctypes
import csv
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time
import zipfile
from xml.etree import ElementTree

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SOURCE_TAG = "Release_5.14.2"
SCHEME_IDS = {"DAY_BRIGHT": 1, "DUSK": 2, "NIGHT": 3}


def import_library(work, image):
    """为原版随附的 Windows 共享库生成临时 MSVC 链接声明。"""
    exports = subprocess.check_output(["dumpbin", "/nologo", "/exports", str(image)], encoding="mbcs", errors="replace")
    names = re.findall(r"^\s*\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)", exports, re.M)
    definition = work / (image.stem + ".def")
    definition.write_text("LIBRARY " + image.name + "\nEXPORTS\n" + "\n".join(names) + "\n", encoding="ascii")
    lib = work / (image.stem + ".lib")
    subprocess.run(["lib", "/nologo", "/machine:x86", "/def:" + str(definition), "/out:" + str(lib)],
                   cwd=work, check=True, stdout=subprocess.DEVNULL)
    return str(lib)


def build_plugin(work, install, source, wx):
    header = subprocess.check_output(["git", "-C", str(source), "show", SOURCE_TAG + ":include/ocpn_plugin.h"])
    (work / "ocpn_plugin.h").write_bytes(header)
    (work / "wx").mkdir()
    shutil.copy(wx / "wx/msw/setup.h", work / "wx/setup.h")
    libraries = [import_library(work, install / name) for name in
                 ("opencpn.exe", "wxbase32u_vc14x.dll", "wxmsw32u_core_vc14x.dll")]
    plugin = work / "capture_pi.dll"
    subprocess.run(["cl", "/nologo", "/utf-8", "/EHsc", "/O2", "/MD", "/std:c++17", "/LD", "/DWXUSINGDLL",
                    "/DwxNO_AUTOLIB", "/DUNICODE", "/D_UNICODE", "/D__WXMSW__", "/D_CRT_SECURE_NO_WARNINGS",
                    "/I" + str(work), "/I" + str(wx), str(ROOT / "tools/capture_opencpn_reference_pi.cpp"),
                    "/link", "/out:" + str(plugin), *libraries, "gdi32.lib", "user32.lib", "opengl32.lib"], cwd=work, check=True)
    return plugin


def configure(folder, charts, lat, lon, ppm, safety, symbolized, config_version, show_soundings, separate_depth=None, class_filter="", scheme="DAY_BRIGHT", paper_points=False):
    config = f"""[Settings]
ConfigVersionString={config_version}
NavMessageShown=1
Locale=en_US
ShowMenuBar=0
ShowStatusBar=0
OpenGL=1
GUIScaleFactor=0
ChartObjectScaleFactor=0
ENCSoundingScaleFactor=0
ENCTextScaleFactor=0
ShowCompassWindow=0
ShowChartBar=0
[Settings/GlobalState]
FrameMax=0
FrameWinX=2150
FrameWinY=1276
FrameWinPosX=0
FrameWinPosY=0
bShowS57Text=1
bShowS57ImportantTextOnly=0
nDisplayCategory=79
nSymbolStyle={ord("R" if paper_points else "L")}
nBoundaryStyle={ord("O" if symbolized else "N")}
bShowSoundg={int(show_soundings)}
bShowMeta=0
bUseSCAMIN=1
bShowAtonText=0
bShowLightDescription=1
bExtendLightSectors=1
bDeClutterText=1
bShowNationalText=0
S52_MAR_SAFETY_CONTOUR={safety}
S52_MAR_SHALLOW_CONTOUR=2
S52_MAR_DEEP_CONTOUR=30
S52_MAR_TWO_SHADES=0
S52_DEPTH_UNIT_SHOW=1
ZoomDetailFactorVector=0
nColorScheme={SCHEME_IDS[scheme]}
[Settings/MSWFonts]
en_US-cdd49e1d=ChartTexts:1;9;-24;0;0;0;400;0;0;0;1;0;0;2;32;Microsoft YaHei UI:rgb(0, 0, 0)
[Canvas]
CanvasConfig=0
[Canvas/CanvasConfig1]
canvasVPLatLon={lat:.10f},{lon:.10f}
canvasVPScale={ppm:.12g}
canvasVPRotation=0
canvasInitialdBIndex=0
canvasbFollow=0
canvasQuilt=1
canvasShowENCText=1
canvasENCDisplayCategory=79
canvasENCShowDepths={int(show_soundings)}
canvasENCShowBuoyLabels=0
canvasENCShowLightDescriptions=1
canvasENCShowLights=1
canvasENCShowAnchorInfo=0
canvasENCShowDataQuality=0
canvasShowDepthUnits=0
canvasShowOutlines=0
canvasEnableBasemapTile=0
[ChartDirectories]
ChartDir1={charts.as_posix()}^
[PlugIns/capture_pi.dll]
bEnabled=1
"""
    if class_filter:
        config = config.replace("DisplayCategory=79", "DisplayCategory=77")
        config += "[Settings/ObjectFilter]\n" + class_filter
    if separate_depth is not None:
        config = config.replace("S52_MAR_SHALLOW_CONTOUR=",
                                f"ENC_REFERENCE_SAFETY_DEPTH={separate_depth}\nS52_MAR_SHALLOW_CONTOUR=")
    (folder / "opencpn.conf").write_text(config, encoding="utf-8")
    return config


def windows_for_process(pid):
    user = ctypes.windll.user32
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(512)
            user.GetWindowTextW(hwnd, title, len(title))
            found.append((hwnd, title.value))
        return True
    user.EnumWindows(visit, 0)
    return found


def capture(exe, profile, charts, plugin, args, cell_id):
    profile.mkdir()
    (profile / "plugins").mkdir()
    shutil.copy(plugin, profile / "plugins")
    config = configure(profile, charts, args.lat, args.lon, args.ppm, args.safety, bool(args.s64_chart),
                       args.config_version, args.show_soundings, args.safety_depth, args.class_filter, args.scheme, args.paper_points)
    sparse_land = None
    if args.standard_scene == "topmark":
        # 顶标落在陆面，大部分窗口为 LANDA。简化表留空时，不能用最少颜色数筛掉正确帧。
        color = ElementTree.parse(exe.parent / "s57data/chartsymbols.xml").find(
            f".//color-table[@name='{args.scheme}']/color[@name='LANDA']")
        sparse_land = tuple(int(color.get(channel)) for channel in "rgb")
    capture_dir = profile / "capture"
    capture_dir.mkdir()
    process = subprocess.Popen([str(exe), "-p", "-c", str(profile), "-D"], cwd=exe.parent,
                               env=dict(os.environ, ENC_CAPTURE_DIR=str(capture_dir)))
    try:
        deadline = time.monotonic() + 90
        user = ctypes.windll.user32
        stable = 0
        previous = None
        requested_settings = False
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"OpenCPN exited with {process.returncode}")
            time.sleep(1)
            windows = windows_for_process(process.pid)
            # Only paint windows belonging to this test process.
            for hwnd, title in windows:
                if title.startswith("OpenCPN 5.14"):
                    user.RedrawWindow(hwnd, None, None, 0x0185)  # invalidate + all children + update now
            request = capture_dir / "request"
            if not request.exists():
                if (capture_dir / "frame.ppm").exists():
                    with Image.open(capture_dir / "frame.ppm") as image:
                        pixels = image.tobytes()
                        colors = image.getcolors(image.width * image.height)
                        # SENC conversion finishes asynchronously; ignore startup/base-map frames.
                        senc = exe.parent / "SENC"
                        if sparse_land is None:
                            chart_colors = len(colors) > 12
                        else:
                            # 原版以通道值/256 着色，在颜色缓冲取整后可与 RGB 表相差一个色阶。
                            count, dominant = max(colors)
                            chart_colors = (count > image.width * image.height // 2 and
                                            all(abs(a-b) <= 1 for a,b in zip(dominant,sparse_land)))
                        if chart_colors and any(senc.glob(f"*_{cell_id}.S57")):
                            stable = stable + 1 if pixels == previous else 0
                            previous = pixels
                            if stable >= 2:
                                camera = json.loads((capture_dir / "frame.json").read_text())
                                mariner = capture_dir / "mariner.json"
                                if mariner.exists():
                                    state = json.loads(mariner.read_text(encoding="utf-8"))
                                    camera["marinerSafetyDepth"] = state["OpenCPN S52PLIB Safety Depth"]
                                    symbol_style = state["OpenCPN S52PLIB SymbolStyle"]
                                    if symbol_style != ord("R" if args.paper_points else "L"):
                                        raise RuntimeError(f"OpenCPN symbol style differs from requested: {symbol_style}")
                                    if args.standard_scene == "topmark" or args.paper_points:
                                        camera["marinerSymbolStyle"] = symbol_style
                                    if camera["appColorScheme"] != SCHEME_IDS[args.scheme]:
                                        raise RuntimeError(f"OpenCPN did not apply {args.scheme}: {camera}")
                                    expected = (args.safety, args.safety_depth if args.safety_depth is not None else args.safety)
                                    if (camera["marinerSafetyContour"], camera["marinerSafetyDepth"]) != expected:
                                        raise RuntimeError(f"Mariner settings differ from requested {expected}: {camera}")
                                    return image.copy(), camera, config
                                if not requested_settings:
                                    # 便携启动有时在插件启用前已广播设置。调用原版菜单两次还原灯光，
                                    # 令两个正常 UI 事件都处理完，再等待新帧稳定。固定标签 idents.h 定义为 2015。
                                    main_window = next(h for h, title in windows if title.startswith("OpenCPN 5.14"))
                                    for _ in range(2):
                                        user.SendMessageW(main_window, 0x0111, 2015, 0)
                                    stable = 0
                                    requested_settings = True
                request.touch()
        log = profile / "opencpn.log"
        detail = log.read_text(encoding="utf-8", errors="replace").splitlines()[-22:] if log.exists() else []
        raise RuntimeError(f"Timed out; windows {windows}\n" + "\n".join(detail))
    finally:
        for hwnd, title in windows_for_process(process.pid):
            if title.startswith("OpenCPN 5.14"):
                ctypes.windll.user32.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            process.wait(5)
        except subprocess.TimeoutExpired:
            process.terminate()
            process.wait(10)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--wx-include", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    cells = parser.add_mutually_exclusive_group()
    cells.add_argument("--s64-base", type=Path, help="IHO S-64 3.0(.3) 的原始 AA5DBASE.000，聚焦沉船与岩礁")
    cells.add_argument("--s64-standard", type=Path, help="IHO S-64 3.0(.3) 中带普通灯与扇区灯的 AA5STNDR.000")
    cells.add_argument("--s64-other", type=Path, help="IHO S-64 3.0(.3) 的 AA5OTHER.000")
    parser.add_argument("--other-scene", choices=("landmarks", "wrecks", "obstructions"), help="AA5OTHER 的固定局部，默认陆标组")
    parser.add_argument("--standard-scene", choices=("lights","topmark"), help="AA5STNDR 的灯光组或独立顶标")
    parser.add_argument("--paper-points", action="store_true", help="切换原版到纸图点表")
    parser.add_argument("--mariner-hide", metavar="CLASS", help="逐类诊断，MARINERS_STANDARD 模式开启除指定类以外的全部类。传 NONE 为全开对照")
    parser.add_argument("--show-soundings", action="store_true", help="在相同相机下打开独立 SOUNDG")
    parser.add_argument("--scheme", choices=tuple(SCHEME_IDS), default="DAY_BRIGHT", help="原版应用的海图配色")
    parser.add_argument("--safety", type=int, default=10, choices=(5,10,11),
                        help="原版只公开一个开关，同时应用于安全等深线和安全水深")
    parser.add_argument("--source-build", type=Path, help="capture_opencpn_reference_build.py 生成的独立参考构建目录")
    parser.add_argument("--safety-depth", type=int, choices=(5,10,11), help="仅独立源码构建支持单独设置水深")
    parser.add_argument("--lat", type=float)
    parser.add_argument("--lon", type=float)
    parser.add_argument("--ppm", type=float)
    args = parser.parse_args()
    if args.other_scene and not args.s64_other:
        parser.error("--other-scene requires --s64-other")
    if args.standard_scene and not args.s64_standard:
        parser.error("--standard-scene requires --s64-standard")
    args.s64_chart = args.s64_base or args.s64_standard or args.s64_other
    args.class_filter = ""
    if args.mariner_hide:
        with (args.install / "s57data/s57objectclasses.csv").open(encoding="latin1", newline="") as stream:
            names = sorted({r["Acronym"].upper() for r in csv.DictReader(stream) if len(r["Acronym"]) == 6})
        if args.mariner_hide != "NONE" and args.mariner_hide not in names:
            parser.error("Unknown S-57 class " + args.mariner_hide)
        args.class_filter = "".join(f"viz{name}={int(name != args.mariner_hide)}\n" for name in names)
    if (args.safety_depth is not None) != bool(args.source_build) or (args.source_build and not args.s64_base):
        parser.error("--source-build and --safety-depth must be supplied together with --s64-base")
    center = (10.00525,9.84318,1.6) if args.s64_base else (39.2159234,-76.5779364,1.25)
    if args.s64_standard:
        center = (10.11207,10.00572,2.) if args.standard_scene == "topmark" else (10.1486,10.1535,.72)
    if args.s64_other:
        center = {"landmarks": (10.1111,10.1770,1.1), "wrecks": (10.01313,10.2831,1.25),
                  "obstructions": (10.0895,10.26375,.82)}[args.other_scene or "landmarks"]
    args.lat, args.lon, args.ppm = (value if value is not None else default
                                    for value, default in zip((args.lat,args.lon,args.ppm),center))
    with tempfile.TemporaryDirectory(prefix="enc-reference-") as temp:
        work = Path(temp)
        plugin = build_plugin(work, args.install.resolve(), args.source.resolve(), args.wx_include.resolve())
        runtime = work / "OpenCPN"
        runtime.mkdir()
        for file in args.install.iterdir():
            if file.is_dir() and file.name in {"s57data","uidata","gshhs","basemap_shp","ssfndata","tcdata","share","sounds","filters"}:
                shutil.copytree(file, runtime / file.name)
            elif file.is_file() and (file.suffix.lower() in {".dll",".xml",".png",".ico"} or file.name in {"opencpn.exe","opencpn-glutil.exe","curl-ca-bundle.crt"}):
                shutil.copy(file, runtime / file.name)
        source_build = {}
        args.config_version = "Version 5.14.2-0+37fcbab Build 2026-09-28"
        if args.source_build:
            provenance = json.loads((args.source_build / "build.json").read_text(encoding="utf-8"))
            application = args.source_build / "build/Release/opencpn.exe"
            if (provenance["upstream"] != "bd6986a0854d89c662a3d3cab011e629337fcb88" or
                    provenance["sha256Application"] != hashlib.sha256(application.read_bytes()).hexdigest()):
                raise ValueError("Reference executable differs from the recorded source build")
            shutil.copyfile(application, runtime / "opencpn.exe")
            source_build = {"sourceBuild": provenance}
            args.config_version = provenance["configVersion"]
        if args.s64_chart:
            # 校验官方单元本体，只把这一份基础单元交给两个互相隔离的原版进程。
            base = args.s64_chart.resolve()
            digest = hashlib.sha256(base.read_bytes()).hexdigest()
            cell_id = "AA5DBASE" if args.s64_base else "AA5STNDR" if args.s64_standard else "AA5OTHER"
            known = {"AA5DBASE": "012d08bfc42a3c7e7a2e2032020365bb76eca00501efb9ae2c42975c4c77c743",
                     "AA5STNDR": "a6e931ce13ba771bd69041c08357771b8b9579680110b55054219b47bca20430",
                     "AA5OTHER": "719bcc67c2ee27ae7cf6993ce3f07aa4b3e9361dee16a527b5f7f0d921050e01"}
            if base.name.upper() != cell_id + ".000" or digest != known[cell_id]:
                raise ValueError(f"Expected the verified S-64 {cell_id} edition 1, update 0")
            cell = {"id":cell_id, "edition":1, "update":0}
            inputs = {"sha256CellFiles": {cell_id + ".000": digest}}
            charts = work / "fixture"
            charts.mkdir()
            shutil.copyfile(base, charts / (cell_id + ".000"))
            stem = ("aa5stndr-lights-opencpn-gl" if args.s64_standard else f"aa5dbase-safety-{args.safety}-opencpn-gl")
            if args.standard_scene == "topmark":
                stem = "aa5stndr-topmark-" + ("paper" if args.paper_points else "simple") + "-opencpn-gl"
            if args.s64_other:
                stem = "aa5other-" + (args.other_scene or "landmarks") + "-opencpn-gl"
            if args.source_build:
                stem = f"aa5dbase-contour-{args.safety}-depth-{args.safety_depth}-opencpn-source-gl"
        else:
            cell = {"id":"US5BALBA", "edition":6, "update":3}
            fixture = ROOT / "tests/data/updates/US5BALBA.zip"
            inputs = {"sha256Fixture": hashlib.sha256(fixture.read_bytes()).hexdigest()}
            with zipfile.ZipFile(fixture) as archive:
                archive.extractall(work / "fixture")
            charts = work / "fixture/ENC_ROOT/US5BALBA"
            stem = "us5balba-352-opencpn-gl" if args.safety == 10 else f"us5balba-352-safety-{args.safety}-opencpn-gl"
        if args.mariner_hide:
            stem = stem.replace("-opencpn", "-mariner-hide-" + args.mariner_hide.lower() + "-opencpn")
        if args.paper_points and args.standard_scene != "topmark":
            stem = stem.replace("-opencpn", "-paper-opencpn")
        if args.show_soundings:
            stem = stem.replace("-opencpn", "-soundings-opencpn")
        if args.scheme != "DAY_BRIGHT":
            stem = stem.replace("-opencpn", "-" + args.scheme.lower() + "-opencpn")
        second_runtime = work / "OpenCPN2"
        shutil.copytree(runtime, second_runtime)
        first, camera, config = capture(runtime / "opencpn.exe", work / "run1", charts, plugin, args, cell["id"])
        second, second_camera, _ = capture(second_runtime / "opencpn.exe", work / "run2", charts, plugin, args, cell["id"])
        if first.tobytes() != second.tobytes() or camera != second_camera:
            raise RuntimeError("Independent launches produced different pixels or camera parameters")
        args.output.mkdir(parents=True, exist_ok=True)
        filename = stem + ".png"
        first.save(args.output / filename)
        # 与上游 SelectBaseMap 一致，记录该视口使用的独立世界底图几何。
        choices = [("full", 10000), ("high", 300000), ("medium", 1000000), ("low", 15000000),
                   ("crude_10x10", float("inf"))]
        basemap = next(path for name, limit in choices
                       if camera["scaleDenominator"] <= limit
                       and (path := runtime / "basemap_shp" / f"basemap_{name}.shp").is_file())
        meta = {
            "host": {"shape": basemap.name, "sha256Shape": hashlib.sha256(basemap.read_bytes()).hexdigest()},
            "cell": cell,
            "camera": camera,
            "display": {"logicalDpiX":camera["windowDpi"], "logicalDpiY":camera["windowDpi"],
                        "devicePixelRatio":1, "samples":camera["samples"], "scheme":args.scheme,
                        "safetyDepth":camera["marinerSafetyDepth"], "safetyContour":camera["marinerSafetyContour"],
                        "showSoundings":args.show_soundings, "displayCategory":2,
                        **({"upstreamCategory":"MARINERS_STANDARD", "hiddenClass":args.mariner_hide} if args.mariner_hide else {}),
                        "symbolizedBoundaries":bool(args.s64_chart), "simplifiedPoints":not args.paper_points, "textGroups":[-1], "showQuality":False,
                        "showAtonText":False, "showLightDescriptions":True, "declutterText":True, "showAnchorInfo":False},
            "reference": {"file":filename, "version":("Release_5.14.2 source build" if source_build else "5.14.2-0+37fcbab"),
                          "captureStage":"OVERLAY_CHARTS", **source_build,
                          "format":"RGB8/sRGB", "independentLaunches":2,
                          "sha256Rgb":hashlib.sha256(first.tobytes()).hexdigest(),
                          "sha256Png":hashlib.sha256((args.output/filename).read_bytes()).hexdigest(),
                          **inputs,
                          "sha256Application":hashlib.sha256((runtime/"opencpn.exe").read_bytes()).hexdigest(),
                          "sha256SymbolFiles":{
                              name: hashlib.sha256((runtime/"s57data"/name).read_bytes()).hexdigest()
                              for name in ("chartsymbols.xml", "rastersymbols-day.png",
                                           "rastersymbols-dusk.png", "rastersymbols-dark.png")},
                          "profile":config.replace(charts.as_posix(), "${CHART_DIRECTORY}").replace((work/'run1').as_posix(), "${PROFILE}")}
        }
        (args.output / (stem + ".json")).write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(camera, indent=2))


if __name__ == "__main__":
    main()
