"""在同一台 Windows PC 上交错重放两个后端的冷索引与复用索引路线。"""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


def runtime_environment(build):
    """沿用这份构建实际选用的 Qt、GDAL 和投影数据，避免系统路径混用。"""
    cache = {}
    for line in (build / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        key, separator, value = line.partition("=")
        if separator and ":" in key and not key.startswith(("#", "//")):
            cache[key.split(":", 1)[0]] = value
    qt = Path(cache["Qt5Core_DIR"]).parents[2]
    gdal = Path(cache["GDAL_DIR"]).parents[2]
    env = os.environ.copy()
    env.update(
        PATH=os.pathsep.join((str(qt / "bin"), str(gdal / "bin"), env["PATH"])),
        OSGEO4W_ROOT=str(gdal),
        GDAL_DATA=cache["enc_gdal_data"],
        S57_CSV=cache["enc_gdal_data"],
        PROJ_DATA=cache["enc_proj_data"],
        PROJ_LIB=cache["enc_proj_data"],
        QT_QPA_PLATFORM="windows",
    )
    return env


def main():
    """每次运行使用新进程；同一后端的一对进程仅共享磁盘上的目录索引。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="带有 Release 探针和三图 fixtures 的 CMake 构建目录")
    parser.add_argument("--rounds", type=int, default=3, help="每种后端的冷/复用成对测量轮数")
    parser.add_argument("--profile", action="store_true", help="为每个停靠点记录分段计时，单独用于归因")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds 必须为正数")
    build = args.build.resolve()
    program = build / "Release" / "viewport_route_probe.exe"
    env = runtime_environment(build)
    with tempfile.TemporaryDirectory(prefix="enc-viewport-") as temp:
        for number in range(1, args.rounds + 1):
            backends = ["raster", "gpu"] if number % 2 else ["gpu", "raster"]
            for reuse in (False, True):
                # 反向运行复用轮，避免某一后端总在同一时段采样。
                for backend in (reversed(backends) if reuse else backends):
                    index = Path(temp) / f"{number}-{backend}"
                    index.mkdir(exist_ok=True)
                    command = [program, build / "fixtures", "--index", index]
                    if backend == "gpu":
                        command.append("--gpu")
                    if args.profile:
                        command.append("--profile")
                    result = subprocess.run(command, env=env, stdout=subprocess.PIPE,
                                            timeout=180, check=True)
                    run = json.loads(result.stdout)
                    expected = (3, 0) if reuse else (0, 3)
                    if (run["index_reused"], run["index_rebuilt"]) != expected:
                        raise RuntimeError(f"第 {number} 轮 {backend} 的目录索引计数异常")
                    print(json.dumps({"round": number, "index": "reused" if reuse else "cold",
                                      "result": run}, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    main()
