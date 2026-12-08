"""Capture an OpenCPN 5.14.2 chart-only reference on Windows.

Run from an x86 Visual Studio Developer Command Prompt for the x86 OpenCPN
distribution. Pass --wx-include pointing to wxWidgets 3.2.9's include directory
and --source pointing to the OpenCPN git checkout. No installation is modified.
"""
import argparse
import ctypes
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

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SOURCE_TAG = "Release_5.14.2"


def build_plugin(work, install, source, wx):
    header = subprocess.check_output(["git", "-C", str(source), "show", SOURCE_TAG + ":include/ocpn_plugin.h"])
    (work / "ocpn_plugin.h").write_bytes(header)
    (work / "wx").mkdir()
    shutil.copy(wx / "wx/msw/setup.h", work / "wx/setup.h")
    libraries = []
    for image in [install / "opencpn.exe", install / "wxbase32u_vc14x.dll", install / "wxmsw32u_core_vc14x.dll"]:
        exports = subprocess.check_output(["dumpbin", "/nologo", "/exports", str(image)], encoding="mbcs", errors="replace")
        names = re.findall(r"^\s*\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)", exports, re.M)
        definition = work / (image.stem + ".def")
        definition.write_text("LIBRARY " + image.name + "\nEXPORTS\n" + "\n".join(names) + "\n", encoding="ascii")
        lib = work / (image.stem + ".lib")
        subprocess.run(["lib", "/nologo", "/machine:x86", "/def:" + str(definition), "/out:" + str(lib)], cwd=work, check=True, stdout=subprocess.DEVNULL)
        libraries.append(str(lib))
    plugin = work / "capture_pi.dll"
    subprocess.run(["cl", "/nologo", "/utf-8", "/EHsc", "/O2", "/MD", "/std:c++17", "/LD", "/DWXUSINGDLL",
                    "/DwxNO_AUTOLIB", "/DUNICODE", "/D_UNICODE", "/D__WXMSW__", "/D_CRT_SECURE_NO_WARNINGS",
                    "/I" + str(work), "/I" + str(wx), str(ROOT / "tools/capture_opencpn_reference_pi.cpp"),
                    "/link", "/out:" + str(plugin), *libraries, "gdi32.lib", "user32.lib", "opengl32.lib"], cwd=work, check=True)
    return plugin


def configure(folder, charts, lat, lon, ppm):
    config = f"""[Settings]
ConfigVersionString=Version 5.14.2-0+37fcbab Build 2026-09-28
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
nSymbolStyle=76
nBoundaryStyle=78
bShowSoundg=0
bShowMeta=0
bUseSCAMIN=1
bShowAtonText=0
bShowLightDescription=1
bExtendLightSectors=1
bDeClutterText=1
bShowNationalText=0
S52_MAR_SAFETY_CONTOUR=10
S52_MAR_SHALLOW_CONTOUR=2
S52_MAR_DEEP_CONTOUR=30
S52_MAR_TWO_SHADES=0
S52_DEPTH_UNIT_SHOW=1
ZoomDetailFactorVector=0
nColorScheme=1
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
canvasENCShowDepths=0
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


def capture(exe, profile, charts, plugin, args):
    profile.mkdir()
    (profile / "plugins").mkdir()
    shutil.copy(plugin, profile / "plugins")
    config = configure(profile, charts, args.lat, args.lon, args.ppm)
    capture_dir = profile / "capture"
    capture_dir.mkdir()
    process = subprocess.Popen([str(exe), "-p", "-c", str(profile), "-D"], cwd=exe.parent,
                               env=dict(os.environ, ENC_CAPTURE_DIR=str(capture_dir)))
    try:
        deadline = time.monotonic() + 90
        user = ctypes.windll.user32
        stable = 0
        previous = None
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
                        if len(colors) > 12 and any(senc.glob("*_US5BALBA.S57")):
                            stable = stable + 1 if pixels == previous else 0
                            previous = pixels
                            if stable >= 2:
                                return image.copy(), json.loads((capture_dir / "frame.json").read_text()), config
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
    parser.add_argument("--lat", type=float, default=39.2159234)
    parser.add_argument("--lon", type=float, default=-76.5779364)
    parser.add_argument("--ppm", type=float, default=1.25)
    args = parser.parse_args()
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
        fixture = ROOT / "tests/data/updates/US5BALBA.zip"
        with zipfile.ZipFile(fixture) as archive:
            archive.extractall(work / "fixture")
        charts = work / "fixture/ENC_ROOT/US5BALBA"
        second_runtime = work / "OpenCPN2"
        shutil.copytree(runtime, second_runtime)
        first, camera, config = capture(runtime / "opencpn.exe", work / "run1", charts, plugin, args)
        second, second_camera, _ = capture(second_runtime / "opencpn.exe", work / "run2", charts, plugin, args)
        if first.tobytes() != second.tobytes() or camera != second_camera:
            raise RuntimeError("Independent launches produced different pixels or camera parameters")
        args.output.mkdir(parents=True, exist_ok=True)
        filename = "us5balba-352-opencpn-gl.png"
        first.save(args.output / filename)
        # 与上游 SelectBaseMap 一致，记录该视口使用的独立世界底图几何。
        choices = [("full", 10000), ("high", 300000), ("medium", 1000000), ("low", 15000000),
                   ("crude_10x10", float("inf"))]
        basemap = next(path for name, limit in choices
                       if camera["scaleDenominator"] <= limit
                       and (path := runtime / "basemap_shp" / f"basemap_{name}.shp").is_file())
        meta = {
            "host": {"shape": basemap.name, "sha256Shape": hashlib.sha256(basemap.read_bytes()).hexdigest()},
            "cell": {"id":"US5BALBA", "edition":6, "update":3},
            "camera": camera,
            "display": {"logicalDpiX":camera["windowDpi"], "logicalDpiY":camera["windowDpi"],
                        "devicePixelRatio":1, "samples":camera["samples"], "scheme":"DAY_BRIGHT",
                        "safetyDepth":10, "safetyContour":10, "showSoundings":False, "displayCategory":2,
                        "symbolizedBoundaries":False, "simplifiedPoints":True, "textGroups":[-1], "showQuality":False,
                        "showAtonText":False, "showLightDescriptions":True, "declutterText":True, "showAnchorInfo":False},
            "reference": {"file":filename, "version":"5.14.2-0+37fcbab", "captureStage":"OVERLAY_CHARTS",
                          "format":"RGB8/sRGB", "independentLaunches":2,
                          "sha256Rgb":hashlib.sha256(first.tobytes()).hexdigest(),
                          "sha256Png":hashlib.sha256((args.output/filename).read_bytes()).hexdigest(),
                          "sha256Fixture":hashlib.sha256(fixture.read_bytes()).hexdigest(),
                          "sha256Application":hashlib.sha256((runtime/"opencpn.exe").read_bytes()).hexdigest(),
                          "sha256SymbolFiles":{
                              name: hashlib.sha256((runtime/"s57data"/name).read_bytes()).hexdigest()
                              for name in ("chartsymbols.xml", "rastersymbols-day.png",
                                           "rastersymbols-dusk.png", "rastersymbols-dark.png")},
                          "profile":config.replace(charts.as_posix(), "${CHART_DIRECTORY}").replace((work/'run1').as_posix(), "${PROFILE}")}
        }
        (args.output / "us5balba-352-opencpn-gl.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(camera, indent=2))


if __name__ == "__main__":
    main()
