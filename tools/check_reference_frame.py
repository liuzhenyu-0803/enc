"""用固定来源、字体与图形设备复放海图，默认按完整画面逐像素验收。"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from compare_chart_frames import compare, read_frame


def main():
    """校验基准、交换集与 GL 环境，逐像素比较独立生成的 SDK 完整画面。"""
    args = argparse.ArgumentParser(description=__doc__)
    for name in ("renderer", "manifest", "archive", "directory", "basemap"):
        args.add_argument(name, type=Path)
    args.add_argument("--native", action="store_true", help="通过宿主的原生 GL 图层复放")
    args.add_argument("--output", type=Path, help="保存 SDK 原图和差异图的新目录")
    args.add_argument("--probe", type=int, nargs=4, action="append", default=[],
                      metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"), help="同时报告指定窗口的差异数")
    args.add_argument("--require-probes-only", action="store_true", help="单独验收指定窗口，每个窗口都须零差异")
    opts = args.parse_args()
    if opts.require_probes_only and not opts.probe:
        args.error("--require-probes-only requires --probe")
    try:
        meta = json.loads(opts.manifest.read_text(encoding="utf-8"))
        source = meta["reference"]
        # 新基准还从原程序读取实际启用的配色；旧清单保留其原始身份。
        expected_scheme = {"DAY_BRIGHT": 1, "DUSK": 2, "NIGHT": 3}[meta["display"]["scheme"]]
        if meta["camera"].get("appColorScheme", 1) != expected_scheme:
            raise ValueError("Manifest color scheme differs from the running OpenCPN capture")
        if ("marinerSymbolStyle" in meta["camera"] and
                meta["camera"]["marinerSymbolStyle"] != ord("L" if meta["display"]["simplifiedPoints"] else "R")):
            raise ValueError("Manifest point table differs from the running OpenCPN capture")
        symbols = Path(os.environ.get("ENC_S52_DATA_DIR", opts.basemap.parent.parent / "s57data"))
        for name, digest in source["sha256SymbolFiles"].items():
            if hashlib.sha256((symbols / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"Portrayal resource differs from the reference capture: {name}")
        ref = opts.manifest.parent / source["file"]
        for file, field in [(ref, "sha256Png")] + ([(opts.archive, "sha256Fixture")] if "sha256Fixture" in source else []):
            if hashlib.sha256(file.read_bytes()).hexdigest() != source[field]:
                raise ValueError(f"Reference identity mismatch: {file}")
        cell = meta["cell"]["id"]
        if "sha256Fixture" in source:
            with zipfile.ZipFile(opts.archive) as fixture:
                for entry in fixture.infolist():
                    name = Path(entry.filename).name
                    if name.startswith(cell + ".") and name[len(cell)+1:].isdigit():
                        if (opts.directory/name).read_bytes() != fixture.read(entry):
                            raise ValueError(f"ENC differs from captured exchange set: {name}")
        else:
            # 原版 S-64 录制直接来自已解包交换集，须核验同一单元及每一级数字扩展名。
            files = source["sha256CellFiles"]
            if not files or opts.archive.name != cell + ".000" or opts.archive.resolve() != (opts.directory/opts.archive.name).resolve():
                raise ValueError("Expected reference base cell in the exchange directory")
            chain = {p.name for p in opts.directory.glob(cell + ".*") if p.suffix[1:].isdigit()}
            if chain != set(files) or opts.archive.name not in files:
                raise ValueError(f"Captured ENC update chain differs: {sorted(chain)}")
            for name, digest in files.items():
                if hashlib.sha256((opts.directory/name).read_bytes()).hexdigest() != digest:
                    raise ValueError(f"ENC file differs from captured source: {name}")
        reference = read_frame(ref)
        if hashlib.sha256(reference.tobytes()).hexdigest() != source["sha256Rgb"]:
            raise ValueError("Reference RGB does not match capture")
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp)
            if opts.output:
                output = opts.output
                output.mkdir(parents=True, exist_ok=False)
            actual = output / "sdk.png"
            run = subprocess.run([opts.renderer, opts.manifest, opts.directory, actual, opts.basemap] + (["--native"] if opts.native else []),
                                 env={**os.environ, "ENC_S52_DATA_DIR": str(symbols.resolve())},
                                 capture_output=True, text=True, errors="replace")
            if run.returncode:
                raise ValueError(run.stderr.strip() or "SDK render failed")
            device = meta["camera"]
            print(run.stdout.strip(), flush=True)
            if not run.stdout.startswith(f'{device["renderer"]}, {device["glVersion"]}, '):
                raise ValueError("GPU or driver differs from the reference capture")
            if "colorBits" in device:
                prefix = "Framebuffer color bits "
                bits = next((json.loads(line[len(prefix):]) for line in run.stdout.splitlines()
                             if line.startswith(prefix)), None)
                if bits != device["colorBits"]:
                    raise ValueError(f"Output framebuffer channel depths differ: {bits} vs {device['colorBits']}")
            prefix = "Windows font smoothing "
            settings = next((line[len(prefix):] for line in run.stdout.splitlines() if line.startswith(prefix)), None)
            if settings is not None:
                recorded = device.get("windowsFontSmoothing")
                label = "Reference"
                recapture = source.get("recapture")
                if recorded is None and recapture is not None:
                    if recapture["independentLaunches"] < 2 or any(
                        recapture[key] != source[key] for key in ("sha256Rgb", "sha256Png")
                    ):
                        raise ValueError("Recapture identity differs from the verified reference frame")
                    recorded = recapture["windowsFontSmoothing"]
                    label = f'Reference recapture ({recapture["date"]})'
                print(label + " Windows font smoothing " + (
                    json.dumps(recorded, separators=(",", ":")) if recorded is not None else "not recorded"
                ), flush=True)
                if recorded is not None and json.loads(settings) != recorded:
                    print("Windows font smoothing settings differ between capture and replay", flush=True)
            return compare(reference, read_frame(actual), output/"difference.png" if opts.output else None,
                           opts.probe, require_probes_only=opts.require_probes_only)
    except (OSError, ValueError, KeyError) as error:
        print(error, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
