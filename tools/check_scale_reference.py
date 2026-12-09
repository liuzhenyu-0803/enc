"""从归档的 NOAA 原始单元重建私有边测试输入，核对元对象开关两侧的完整画面。"""
import argparse
import configparser
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zipfile

from PIL import Image, ImageChops
from capture_opencpn_scale_reference import make_scale_cell


def main():
    """要求实际捕获的相机、同一源单元的字节和每幅图的每个 RGB 通道均匹配。"""
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("renderer", type=Path)
    cli.add_argument("fixtures", type=Path)
    cli.add_argument("archive", type=Path)
    cli.add_argument("basemap", type=Path)
    cli.add_argument("--native", action="store_true")
    cli.add_argument("--failure-output", type=Path, help="出现差异时保留实际整帧，便于核对文字与其他笔迹")
    args = cli.parse_args()
    report = json.loads((args.fixtures / "scale-reference.json").read_bytes())
    # 同一原版安装和底图，底图文件的 SHA-256 由渲染程序在打开时核对。
    host = json.loads((args.fixtures.parent / "us5balba-352-opencpn-gl.json").read_bytes())["host"]
    cell = report["cell"]
    name = cell["id"] + ".000"
    with zipfile.ZipFile(args.archive) as source:
        base = source.read(f"ENC_ROOT/{cell['id']}/{name}")
    with tempfile.TemporaryDirectory(prefix="enc-scale-replay-") as temporary:
        for scene in ("privateMetaOff", "privateMetaOn", "sharedMetaOff", "sharedMetaOn"):
            row = report["cases"][scene]
            encoded = make_scale_cell(base, scene.startswith("private"))
            work = Path(temporary) / scene
            work.mkdir()
            (work / name).write_bytes(encoded)
            if (hashlib.sha256(encoded).hexdigest() != row["sha256Cell"] or row["classFilter"] is not None
                    or row["configuredCategory"] != 79 or row["senc"]["M_CSCL"] != 1):
                raise ValueError(f"{scene}: 编码输入或显示类别与独立捕获不符")
            profile = configparser.ConfigParser(interpolation=None)
            profile.read_string(row["captureConfig"])
            canvas, state = profile["Canvas/CanvasConfig1"], profile["Settings/GlobalState"]
            mariner, camera = row["mariner"], row["camera"]
            display = dict(
                logicalDpiX=camera["windowDpi"], logicalDpiY=camera["windowDpi"], devicePixelRatio=1,
                samples=0, scheme="DAY_BRIGHT", displayCategory=2,
                safetyContour=state.getfloat("S52_MAR_SAFETY_CONTOUR"), safetyDepth=mariner["OpenCPN S52PLIB Safety Depth"],
                simplifiedPoints=mariner["OpenCPN S52PLIB SymbolStyle"] == ord("L"),
                symbolizedBoundaries=mariner["OpenCPN S52PLIB BoundaryStyle"] == ord("O"),
                showMeta=mariner["OpenCPN S52PLIB MetaDisplay"], showQuality=mariner["OpenCPN S52PLIB ShowQualityOfData"],
                declutterText=mariner["OpenCPN S52PLIB DeclutterText"], textGroups=[-1] if canvas.getboolean("canvasShowENCText") else [],
                showAtonText=canvas.getboolean("canvasENCShowBuoyLabels"), showSoundings=canvas.getboolean("canvasENCShowDepths"),
                showLightDescriptions=canvas.getboolean("canvasENCShowLightDescriptions"), showAnchorInfo=canvas.getboolean("canvasENCShowAnchorInfo"))
            manifest = work / (scene + ".json")
            manifest.write_bytes(json.dumps(dict(host=host, cell=cell, camera=camera, display=display)).encode("utf-8"))
            output = work / (scene + ".png")
            command = [str(args.renderer.resolve()), str(manifest), str(work), str(output), str(args.basemap)]
            subprocess.run(command + (["--native"] if args.native else []), check=True)
            with Image.open(args.fixtures / row.get("referencePng", output.name)) as ref, Image.open(output) as candidate:
                rgb = ref.convert("RGB")
                if hashlib.sha256(rgb.tobytes()).hexdigest() != row["sha256Pixels"]["chart"]:
                    raise ValueError(f"{scene}: 原版 PNG 指纹不符")
                if candidate.size != rgb.size:
                    raise ValueError(f"{scene}: 画布大小不符")
                diff = ImageChops.difference(rgb, candidate.convert("RGB"))
                changed = sum(diff.convert("L", matrix=(255, 255, 255, 0)).histogram()[1:])
                print(f"{scene}: {changed} / {rgb.width * rgb.height} RGB pixels, bounds={diff.getbbox()}", flush=True)
                if changed:
                    if args.failure_output:
                        args.failure_output.mkdir(parents=True, exist_ok=True)
                        saved = args.failure_output / (scene + "-candidate.png")
                        candidate.save(saved)
                        print(f"保留实际整帧 {saved.resolve()}", flush=True)
                    raise SystemExit(1)


if __name__ == "__main__":
    main()
