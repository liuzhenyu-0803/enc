"""以相同原版、海图与相机生成独立 SENC，仅改动配置中的 SENC_LOD_Pixels。"""
import argparse
import ctypes
import shutil
import subprocess
import tempfile
import time
from pathlib import Path

from capture_opencpn_reference import configure, windows_for_process

CAMERAS = {"US5BALBA": (39.2159234, -76.5779364, 1.25), "AA5DBASE": (10.00525, 9.84318, 1.6),
           "AA5OTHER": (10.01313, 10.2831, 1.25)}

def capture(runtime, profile, chart, lod):
    """为每次建库使用新配置，等待图幅完整写出后正常关闭本次独立进程。"""
    profile.mkdir()
    text = configure(profile, chart.parent, *CAMERAS[chart.stem], 10, chart.stem.startswith("AA"),
                     "Version 5.14.2-0+37fcbab Build 2026-09-28", True)
    text = text.replace("[Settings]\n", f"[Settings]\nSENC_LOD_Pixels={lod}\n", 1)
    (profile / "opencpn.conf").write_text(text, encoding="utf-8")
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    process = subprocess.Popen([str(runtime / "opencpn.exe"), "-p", "-c", str(profile), "-D"],
                               cwd=runtime, startupinfo=startup)
    try:
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            files = list((runtime / "SENC").glob(f"*_{chart.stem}.S57"))
            if files and files[0].stat().st_size > 1000:
                break
            if process.poll() is not None:
                raise RuntimeError(f"OpenCPN 退出 {process.returncode}")
            time.sleep(.25)
        else:
            raise RuntimeError(f"SENC 未生成 {chart}")
    finally:
        for hwnd, title in windows_for_process(process.pid):
            if title.startswith("OpenCPN 5.14"):
                ctypes.windll.user32.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            process.wait(8)
        except subprocess.TimeoutExpired:
            process.terminate()
            process.wait(5)
    return files[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--cell", type=Path, required=True, help="US5BALBA、AA5DBASE 或 AA5OTHER 的原始 .000 及相邻更新")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    chart = args.cell.resolve(strict=True)
    if chart.stem not in CAMERAS:
        parser.error("没有为这幅海图登记固定验收相机")
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="enc-association-reference-") as name:
        work = Path(name)
        runtime = work / "OpenCPN"
        runtime.mkdir()
        for source in args.install.iterdir():
            if source.is_dir() and source.name in {"s57data", "uidata", "gshhs", "basemap_shp", "ssfndata",
                                                   "tcdata", "share", "sounds", "filters"}:
                shutil.copytree(source, runtime / source.name)
            elif source.is_file() and (source.suffix.lower() in {".dll", ".xml", ".png", ".ico"} or
                                       source.name in {"opencpn.exe", "opencpn-glutil.exe", "curl-ca-bundle.crt"}):
                shutil.copy(source, runtime / source.name)
        for lod in (0, 2):
            path = capture(runtime, work / f"profile-{lod}", chart, lod)
            target = args.output / f"{chart.stem}-lod{lod}.S57"
            if target.exists():
                raise FileExistsError(f"输出已存在 {target}")
            shutil.move(str(path), target)


if __name__ == "__main__":
    main()
