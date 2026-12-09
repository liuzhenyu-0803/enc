"""在独立的 Windows x86 OpenCPN 5.14.2 进程中核实尺度提示、覆盖边与 SENC。

从 x86 VS 开发命令行运行。--wx-include 为 wxWidgets 3.2.9 的 include 路径。
"""
import argparse
from collections import Counter
import csv
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import time
import zipfile

from PIL import Image, ImageChops
from capture_opencpn_reference import ROOT, SOURCE_TAG, configure, import_library, windows_for_process


COMMIT = "bd6986a0854d89c662a3d3cab011e629337fcb88"
VERSION = "Version 5.14.2-0+37fcbab Build 2026-09-28"


def build_plugin(work, install, source, wx):
    tag = subprocess.check_output(["git", "-C", source, "rev-parse", SOURCE_TAG + "^{commit}"], text=True).strip()
    if tag != COMMIT:
        raise ValueError("OpenCPN reference tag differs")
    (work / "ocpn_plugin.h").write_bytes(subprocess.check_output(["git", "-C", source, "show", COMMIT + ":include/ocpn_plugin.h"]))
    (work / "wx").mkdir()
    shutil.copy(wx / "wx/msw/setup.h", work / "wx/setup.h")
    libs = [import_library(work, install / name) for name in
            ("opencpn.exe", "wxbase32u_vc14x.dll", "wxmsw32u_core_vc14x.dll")]
    plugin = work / "capture_pi.dll"
    subprocess.run(["cl", "/nologo", "/utf-8", "/EHsc", "/O2", "/MD", "/std:c++17", "/LD",
                    "/DWXUSINGDLL", "/DwxNO_AUTOLIB", "/DUNICODE", "/D_UNICODE", "/D__WXMSW__",
                    "/D_CRT_SECURE_NO_WARNINGS", "/I" + str(work), "/I" + str(wx),
                    str(ROOT / "tools/capture_opencpn_scale_reference_pi.cpp"), "/link", "/out:" + str(plugin),
                    *libs, "gdi32.lib", "user32.lib", "opengl32.lib"], check=True, cwd=work)
    return plugin


def cell_records(original):
    """读取 ISO 8211 目录，保留每个记录原先的字段宽度和次序。"""
    offset = 0
    while offset < len(original):
        length = int(original[offset:offset + 5])
        record = original[offset:offset + length]
        start = int(record[12:17])
        nl, np, nt = (int(chr(record[i])) for i in (20, 21, 23))
        fields = {}
        for pos in range(24, start - 1, nt + nl + np):
            name = record[pos:pos + nt]
            size = int(record[pos + nt:pos + nt + nl])
            idx = start + int(record[pos + nt + nl:pos + nt + nl + np])
            fields[name] = record[idx:idx + size]
        yield record, start, nl, np, fields
        offset += length


def pack_record(record, start, nl, np, fields):
    directory = bytearray()
    payload = bytearray()
    for name, data in fields.items():
        directory.extend(name + f"{len(data):0{nl}d}{len(payload):0{np}d}".encode())
        payload.extend(data)
    return f"{start + len(payload):05}".encode() + record[5:24] + directory + b"\x1e" + payload


def make_scale_cell(original, own_edge):
    """将 RCID 593 改成局部 1:6000 面。独立边对照再复制一份原始空间记录，地理坐标保持一致。"""
    output = bytearray()
    found = False
    edge = b""
    for record, start, nl, np, fields in cell_records(original):
        frid = fields.get(b"FRID", b"")
        vrid = fields.get(b"VRID", b"")
        if len(frid) == 13 and struct.unpack_from("<I", frid, 1)[0] == 593:
            if struct.unpack_from("<H", frid, 7)[0] != 308 or not fields[b"ATTF"].startswith(b"H\x003\x1f"):
                raise ValueError("Unexpected M_QUAL fixture")
            fields[b"FRID"] = frid[:7] + struct.pack("<H", 301) + frid[9:]
            fields[b"ATTF"] = struct.pack("<H", 80) + b"6000\x1f" + fields[b"ATTF"][4:]
            if own_edge:
                fspt = fields[b"FSPT"]
                if struct.unpack_from("<I", fspt, 1)[0] != 1106 or len(fspt) != 9:
                    raise ValueError("Unexpected polygon topology")
                fields[b"FSPT"] = fspt[:1] + struct.pack("<I", 31000) + fspt[5:]
            record = pack_record(record, start, nl, np, fields)
            found = True
        elif own_edge and len(vrid) == 9 and vrid[:5] == b"\x82" + struct.pack("<I", 1106):
            fields[b"VRID"] = vrid[:1] + struct.pack("<I", 31000) + vrid[5:]
            fields[b"0001"] = struct.pack("<H", 31000) + b"\x1e"
            edge = pack_record(record, start, nl, np, fields)
        elif own_edge and len(fields.get(b"DSSI", b"")) == 36:
            dssi = bytearray(fields[b"DSSI"])
            struct.pack_into("<I", dssi, 27, struct.unpack_from("<I", dssi, 27)[0] + 1)
            fields[b"DSSI"] = dssi
            record = pack_record(record, start, nl, np, fields)
        output.extend(record)
    if not found or (own_edge and not edge):
        raise ValueError("Fixture feature/edge not found")
    return bytes(output + edge)


def read_senc(path):
    data = path.read_bytes()
    ids = Counter()
    coverage = Counter()
    scale = None
    offset = 0
    while offset < len(data):
        kind, length = struct.unpack_from("<HI", data, offset)
        if length < 6 or offset + length > len(data):
            raise ValueError("Malformed SENC record")
        if kind == 64:
            ids[struct.unpack_from("<H", data, offset + 6)[0]] += 1
        elif kind in (98, 99):
            coverage[kind] += 1
        elif kind == 7:
            scale, = struct.unpack_from("<I", data, offset + 6)
        offset += length
    return {"M_COVR": ids[302], "M_CSCL": ids[301], "coveragePolygons": coverage[98],
            "noCoveragePolygons": coverage[99], "nativeScale": scale}


def camera_run(exe, plugin, root, label, charts, classes, lat, lon, ppm, meta):
    folder = root / label
    folder.mkdir()
    (folder / "plugins").mkdir()
    shutil.copy(plugin, folder / "plugins")
    out = folder / "capture"
    out.mkdir()
    settings = configure(folder, charts, lat, lon, ppm, 10, False, VERSION, False, class_filter=classes)
    settings = settings.replace("bShowMeta=0", f"bShowMeta={int(meta)}")
    (folder / "opencpn.conf").write_text(settings, encoding="utf-8")
    proc = subprocess.Popen([exe, "-p", "-c", folder, "-D"], cwd=exe.parent,
                            env=dict(os.environ, ENC_CAPTURE_DIR=str(out)))
    try:
        deadline = time.monotonic() + 100
        prev = None
        stable = 0
        requested = False
        request = out / "request"
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"OpenCPN exited {proc.returncode}")
            windows = windows_for_process(proc.pid)
            main = next((h for h, title in windows if title.startswith("OpenCPN 5.14")), None)
            if main:
                ctypes.windll.user32.RedrawWindow(main, None, None, 0x0185)
            if not request.exists():
                senc = list((exe.parent / "SENC").glob("*_US5BALBA.S57"))
                if senc and all((out / (name + ".ppm")).is_file() for name in ("chart", "before", "after")):
                    images = {}
                    for name in ("chart", "before", "after"):
                        with Image.open(out / (name + ".ppm")) as image:
                            images[name] = image.copy()
                    hashes = {name: hashlib.sha256(im.tobytes()).hexdigest() for name, im in images.items()}
                    stable = stable + 1 if hashes == prev else 0
                    prev = hashes
                    minimum, maximum = images["chart"].getextrema()[0]
                    if stable >= 2 and minimum != maximum:
                        if (out / "config.json").is_file():
                            config = json.loads((out / "config.json").read_text(encoding="utf-8"))
                            if bool(config["OpenCPN S52PLIB MetaDisplay"]) != meta:
                                raise RuntimeError(f"{label}: actual MetaDisplay differs")
                            if config["OpenCPN S52PLIB ShowQualityOfData"]:
                                raise RuntimeError(f"{label}: actual category or quality filter differs")
                            rec = read_senc(senc[0])
                            if rec["nativeScale"] != 12000:
                                raise RuntimeError(f"{label}: unexpected SENC header {rec}")
                            return images, dict(camera=json.loads((out / "camera.json").read_text(encoding="utf-8")),
                                                senc=rec, mariner=config, meta=meta,
                                                configuredCategory=77 if classes else 79,
                                                captureConfig=settings.split("[ChartDirectories]")[0], sha256Pixels=hashes)
                        if main and not requested:
                            for _ in range(2):
                                ctypes.windll.user32.SendMessageW(main, 0x0111, 2015, 0)
                            requested = True
                request.touch()
            time.sleep(.6)
        raise RuntimeError(f"{label} timed out, windows={windows}, files={list(out.iterdir())}")
    finally:
        for hwnd, title in windows_for_process(proc.pid):
            if title.startswith("OpenCPN 5.14"):
                ctypes.windll.user32.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.terminate()
            proc.wait(10)


def compare(a, b):
    diff = ImageChops.difference(a, b)
    return {"differentPixels": a.width * a.height - sum(n for n, rgb in diff.getcolors(a.width * a.height)
                                                         if rgb == (0, 0, 0)), "bounds": diff.getbbox()}


def save_chart_frames(output, results, images):
    """同组控制若整图完全相同，共用一份原版 PNG；各进程身份、相机和散列分别保留。"""
    files = {}
    for label in ("coverageOn", "privateMetaOff", "privateMetaOn", "sharedMetaOff", "sharedMetaOn"):
        pixels = results[label]["sha256Pixels"]["chart"]
        if pixels not in files:
            files[pixels] = label + ".png"
            images[label].save(output / files[pixels])
        results[label]["referencePng"] = files[pixels]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("install", "source", "wx-include", "output"):
        parser.add_argument("--" + flag, type=Path, required=True)
    args = parser.parse_args()
    install = args.install.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    fixture = ROOT / "tests/data/updates/US5BALBA.zip"
    with tempfile.TemporaryDirectory(prefix="enc-scale-") as temp:
        work = Path(temp)
        plugin = build_plugin(work, install, args.source.resolve(), args.wx_include.resolve())
        runtime = work / "OpenCPN"
        runtime.mkdir()
        needed = {"s57data", "uidata", "gshhs", "basemap_shp", "ssfndata", "tcdata", "share", "sounds", "filters"}
        for path in install.iterdir():
            if path.is_dir() and path.name in needed:
                shutil.copytree(path, runtime / path.name)
            elif path.is_file() and (path.suffix.lower() in {".dll", ".xml", ".png", ".ico"} or
                                     path.name in {"opencpn.exe", "opencpn-glutil.exe", "curl-ca-bundle.crt"}):
                shutil.copy(path, runtime / path.name)
        charts = work / "charts"
        charts.mkdir()
        with zipfile.ZipFile(fixture) as archive:
            base = archive.read("ENC_ROOT/US5BALBA/US5BALBA.000")
        cell = charts / "US5BALBA.000"
        cell.write_bytes(base)
        with (install / "s57data/s57objectclasses.csv").open(encoding="latin1", newline="") as f:
            object_names = sorted({r["Acronym"].upper() for r in csv.DictReader(f) if len(r["Acronym"]) == 6})
        results = {}
        images = {}
        # 使用局部比例区所在位置与在海图边界内侧的两个独立视口，逐类开关控制其余差异。
        runs = [
            ("sharedMetaOff", 39.2121, -76.58060, 2.6, False, None),
            ("sharedMetaOn", 39.2121, -76.58060, 2.6, True, None),
            ("privateMetaOff", 39.2121, -76.58060, 2.6, False, None),
            ("privateMetaOn", 39.2121, -76.58060, 2.6, True, None),
            ("privateClassOff", 39.2121, -76.58060, 2.6, True, ""),
            ("privateClassOn", 39.2121, -76.58060, 2.6, True, "M_CSCL"),
            ("below", 39.2159234, -76.5779364, 2.4, False, None),
            ("above", 39.2159234, -76.5779364, 2.6, False, None),
            ("coverageOff", 39.2159234, -76.57535, 2.4, True, ""),
            ("coverageOn", 39.2159234, -76.57535, 2.4, True, "M_COVR"),
            ("scaleOff", 39.2121, -76.58060, 2.6, True, ""),
            ("scaleOn", 39.2121, -76.58060, 2.6, True, "M_CSCL"),
            ("scaleMetaOff", 39.2121, -76.58060, 2.6, False, "M_CSCL"),
        ]
        for label, lat, lon, ppm, meta, feature in runs:
            if label in ("scaleOff", "sharedMetaOff"):
                cell.write_bytes(make_scale_cell(base, False))
            elif label == "privateMetaOff":
                cell.write_bytes(make_scale_cell(base, True))
            elif label == "below":
                cell.write_bytes(base)
            # 相同文件名时 OpenCPN 会重用 SENC；每个原版进程都从自己的空缓存开始。
            cache = runtime / "SENC"
            if cache.exists():
                shutil.rmtree(cache)
            class_filter = "" if feature is None else "".join(
                f"viz{name}={int(name == feature)}\n" for name in object_names)
            print("Capturing " + label, flush=True)
            frames, row = camera_run(runtime / "opencpn.exe", plugin, work, label, charts,
                                     class_filter, lat, lon, ppm, meta)
            row["classFilter"] = feature
            row["chartFixture"] = ("privateEdge" if label.startswith("private") else
                                   "sharedEdge" if label.startswith(("scale", "shared")) else "original")
            row["sha256Cell"] = hashlib.sha256(cell.read_bytes()).hexdigest()
            row["nativeToDisplay"] = row["senc"]["nativeScale"] / row["camera"]["scaleDenominator"]
            row["emboss"] = compare(frames["before"], frames["after"])
            results[label] = row
            images[label] = frames["chart"]
            if label == "above":
                if row["emboss"]["bounds"]:
                    for stage in ("before", "after"):
                        frames[stage].crop((0, 0, 600, 120)).save(output / ("overzoom-" + stage + ".png"))
            print(label, row["senc"], row["nativeToDisplay"], row["emboss"], flush=True)
        diffs = {a + "-" + b: compare(images[a], images[b]) for a, b in
                 (("coverageOn", "coverageOff"), ("scaleOn", "scaleOff"), ("scaleMetaOff", "scaleOff"),
                  ("privateMetaOn", "privateMetaOff"), ("privateClassOn", "privateClassOff"), ("sharedMetaOn", "sharedMetaOff"))}
        save_chart_frames(output, results, images)
        report = dict(upstream=COMMIT, cell={"id":"US5BALBA", "edition":6, "update":0},
                      sha256Application=hashlib.sha256((runtime / "opencpn.exe").read_bytes()).hexdigest(),
                      sourceFixture=fixture.name, stageCropRows=128, cases=results, chartDifferences=diffs)
        (output / "scale-reference.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        if not (results["below"]["nativeToDisplay"] < 3.9 < results["above"]["nativeToDisplay"] and
                results["below"]["emboss"]["differentPixels"] == 0 < results["above"]["emboss"]["differentPixels"]):
            raise RuntimeError("Unexpected OverZoom behavior; inspect the output")
        for label, row in results.items():
            expected = 0 if row["chartFixture"] == "original" else 1
            if row["senc"]["M_COVR"] != 1 or row["senc"]["coveragePolygons"] != 1 or row["senc"]["M_CSCL"] != expected:
                raise RuntimeError(f"{label}: SENC did not preserve the expected objects and coverage")
        for name, diff in diffs.items():
            if bool(diff["differentPixels"]) != name.startswith("private"):
                raise RuntimeError(f"{name}: unexpected chart-only difference {diff}")
        print(diffs)


if __name__ == "__main__":
    main()
