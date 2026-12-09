"""在同一台 Windows 主机交替运行桌面 GL 和 ANGLE ES，汇总原生图层路线。"""
import argparse
import json
import subprocess
from pathlib import Path
from statistics import median

from measure_viewport_route import runtime_environment


def middle(rows):
    """对同一时间或内存字段取各独立进程的中位数。"""
    if isinstance(rows[0], dict):
        return {key: middle([row[key] for row in rows]) for key in rows[0]}
    return median(rows)


def main():
    """记录相同相机及实际图形后端，首帧和缩放帧的像素指纹须在各轮可复现。"""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "manifest", "directory"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--rounds", type=int, default=3, help="每个后端独立新进程的轮数")
    parser.add_argument("--quilt-directory",type=Path,help="同时重放三幅 NOAA 海图的越界、缩放与平移路线")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    command = [args.build / "Release/native_route_probe.exe", args.manifest, args.directory]
    env = runtime_environment(args.build)
    runs = {"desktop": [], "angle": []}
    quilts = {"desktop": [], "angle": []}
    for i in range(args.rounds):
        for backend in (("angle", "desktop") if i % 2 else ("desktop", "angle")):
            flags=["--es"] if backend == "angle" else []
            host_env=dict(env, QT_OPENGL=backend, QT_ANGLE_PLATFORM="d3d11")
            result = subprocess.run(command + flags, env=host_env,
                                    stdout=subprocess.PIPE, timeout=180, check=True)
            sample = json.loads(result.stdout)
            previous = runs[backend]
            if previous and any(sample[key] != previous[0][key] for key in
                                ("renderer", "gl", "first_frame", "zoomed_frame")):
                raise RuntimeError(f"{backend} 图形设备或相机途经帧在复跑时变化")
            previous.append(sample)
            if args.quilt_directory:
                program=args.build / "Release/native_quilt_probe.exe"
                quilt=subprocess.run([program,args.quilt_directory,*flags],env=host_env,stdout=subprocess.PIPE,
                                     timeout=240,check=True)
                quilts[backend].append(json.loads(quilt.stdout))
    report = {}
    for backend, values in runs.items():
        record = {k: values[0][k] for k in ("cell", "edition", "update", "renderer", "gl", "width", "height",
                                             "safety_contour", "safety_depth", "first_frame", "zoomed_frame")}
        record["rounds"] = args.rounds
        for k in ("startup_ms", "stationary", "pan_zoom_return", "peak_working_set_mib"):
            record[k] = middle([r[k] for r in values])
        record["open_datasets_after_each_run"] = [r["open_datasets_at_end"] for r in values]
        if quilts[backend]:
            rows=quilts[backend]
            detail={key:middle([r[key] for r in rows]) for key in
                    ("prepare_ms","submit_ms","complete_ms","peak_working_set_mib","cache_bytes","cached_sources",
                     "cached_layers","compiled_layers","cache_evictions","glyph_cache")}
            detail["stops_ms"]=[median(seq) for seq in zip(*(r["stops_ms"] for r in rows))]
            # 旧探针只有整段时间；新探针的四次停靠分别归集，不与 64 帧连续平移混合。
            if all("stop_details" in r for r in rows):
                detail["stop_details"]=[middle(stops) for stops in zip(*(r["stop_details"] for r in rows))]
            for key in ("window","dpi","moving_frames","decodes","renderer","gl","source_datasets_at_end"):
                if any(r[key]!=rows[0][key] for r in rows):
                    raise RuntimeError(f"{backend} 拼图路线复测条件不一致 {key}")
                detail[key]=rows[0][key]
            record["quilt"]=detail
        report[backend] = record
    print(json.dumps(report, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
