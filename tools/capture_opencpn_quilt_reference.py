"""从固定版原生 OpenCPN 的 GL 画布采集拼图状态。运行前单独准备 capture_opencpn_reference_build.py 的 Win32 构建。"""
import argparse
import ctypes
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

from capture_opencpn_reference import ROOT, configure, windows_for_process

PIN = "bd6986a0854d89c662a3d3cab011e629337fcb88"
SOURCE = "gui/src/gl_chart_canvas.cpp"
CELLS = {
    "US3MD1AA": ROOT / "tests/data/quilt/US3MD1AA.zip",
    "US5BALBA": ROOT / "tests/data/updates/US5BALBA.zip",
    "US5BALBB": ROOT / "tests/data/quilt/US5BALBB.zip",
}
WEST = (39.222, -76.580)
SEAM = (39.222, -76.575)
EAST = (39.222, -76.560)
COAST = (39.241, -76.575)
CONTROLS = {
    "west": (39.222, -76.576),
    "east": (39.222, -76.574),
    "north": (39.227, -76.575),
    "westInner": WEST,
    "eastInner": EAST,
    "coast": COAST,
}


def route(missing):
    """在同一进程内平移和缩放，保留参考图历史。缺西港会话从东港启动。"""
    return [
        ("initial", "initial", EAST if missing else WEST, None),
        ("seam", "pan", SEAM, None),
        ("in6k", "zoom", SEAM, 6000),
        ("out20k", "zoom", SEAM, 20000),
        ("out60k", "zoom", SEAM, 60000),
        ("out120k", "zoom", SEAM, 120000),
        ("out180k", "zoom", SEAM, 180000),
        ("coast", "pan", COAST, None),
        ("atCoast20k", "zoom", COAST, 20000),
        ("returnSeam", "pan", SEAM, None),
        ("returnWest", "pan", WEST, None),
        ("returnEast", "pan", EAST, None),
        ("return6k", "zoom", EAST, 6000),
    ]

def digest(path):
    """记录源文件、可执行程序和图包的散列。"""
    return hashlib.sha256(path.read_bytes()).hexdigest()

def observe_executable(reference, repo, temp):
    """校验固定源文件后加入只读探针；复制采集程序，再还原构建目录原来的源码并重新编译。"""
    build_manifest = json.loads((reference / "build.json").read_text(encoding="utf-8"))
    if build_manifest["upstream"] != PIN:
        raise ValueError("Reference build is not OpenCPN 5.14.2")
    exe = reference / "build/Release/opencpn.exe"
    libsrc = reference / "src"
    checked = {}
    for rel in ("gui/src/quilt.cpp","gui/src/chcanv.cpp","gui/src/chartdbs.cpp",SOURCE):
        original = subprocess.check_output(["git","-C",repo,"show",PIN+":"+rel])
        if (libsrc / rel).read_bytes().replace(b"\r\n",b"\n") != original:
            raise ValueError(f"Original source does not match pinned tag: {rel}")
        checked[rel] = hashlib.sha256(original).hexdigest()
    quilt = libsrc / "gui/src/quilt.cpp"
    quilt_saved = quilt.read_bytes()
    file = libsrc / SOURCE
    saved = file.read_bytes()
    text = saved.decode("utf-8").replace("\r\n","\n")
    hook = "m_pcontext, vp, m_pParentCanvas->m_canvasIndex, OVERLAY_OVER_EMBOSS);\n  }"
    entry = "void glChartCanvas::Render() {"
    if text.count(hook)!=1 or text.count(entry)!=1:
        raise ValueError("Unexpected render callback")
    inc = Path(__file__).with_suffix(".inc").resolve()
    instrumented = text.replace(entry,'#include "'+inc.as_posix()+'"\n\n'+entry)
    instrumented = instrumented.replace(hook,hook+"\n  CaptureEncQuilt(m_pParentCanvas);")
    decisions = Path(__file__).with_name("capture_opencpn_quilt_decisions.inc").resolve()
    audit = quilt_saved.decode("utf-8").replace("\r\n","\n")
    entry_quilt = "bool Quilt::Compose(const ViewPort &vp_in) {"
    def insert(anchor, snippet, before=True):
        nonlocal audit
        if audit.count(anchor) != 1:
            raise ValueError(f"Unexpected location in Quilt::Compose: {anchor}")
        audit = audit.replace(anchor, (snippet+"\n"+anchor) if before else (anchor+"\n"+snippet))
    def probe(stage, remaining="-1", tested="-1"):
        return (f'  TraceEncDecision("{stage}", vp_in, m_refchart_dbIndex, m_reference_scale, '
                f'm_lost_refchart_dbIndex, m_pcandidate_array, m_extended_stack_array, {remaining}, {tested});')
    insert(entry_quilt, '#include "'+decisions.as_posix()+'"')
    insert("  //    Get Reference Chart parameters", probe("begin"))
    insert('  // It can happen (in groups switch, or single->quilt mode)', probe("candidateStack"))
    insert("  bool b_has_overlays = false;", probe("selected"))
    insert("  //    Now the rest of the candidates", probe("afterReference","vp_region.Empty()"))
    insert("      if (vp_region.Empty())  // normal stop condition", probe("other","vp_region.Empty()","pqc->dbIndex"))
    insert("  //    Potentially add cm93 to the candidate array", probe("afterInclusion","vp_region.Empty()"))
    command = ["cmake","--build",str(reference/"build"),"--config","Release","--target","opencpn","--parallel","4"]
    try:
        file.write_bytes(instrumented.encode())
        quilt.write_bytes(audit.encode())
        subprocess.run(command,check=True,stdout=subprocess.DEVNULL)
        shutil.copyfile(exe,temp/"opencpn.exe")
    finally:
        file.write_bytes(saved)
        quilt.write_bytes(quilt_saved)
        subprocess.run(command,check=True,stdout=subprocess.DEVNULL)
    return dict(commit=PIN,sources=checked,observerSha256=digest(inc),decisionProbeSha256=digest(decisions),
                executableSha256=digest(temp/"opencpn.exe"),configVersion=build_manifest["configVersion"])

def copy_runtime(install, runtime):
    """创建一次性便携配置；不会更改已安装程序及用户配置。"""
    for path in install.iterdir():
        if path.is_dir() and path.name in {"s57data","uidata","gshhs","basemap_shp","ssfndata","tcdata","share","sounds","filters"}:
            shutil.copytree(path,runtime/path.name)
        elif path.is_file() and (path.suffix.lower() in {".dll",".xml",".png",".ico"} or
                                  path.name in {"opencpn-glutil.exe","curl-ca-bundle.crt"}):
            shutil.copy(path,runtime/path.name)

def unpack(folder, cells):
    """将指定单元的基图和更新文件放入本次运行的独立海图目录。"""
    for cell in cells:
        dest = folder/cell
        dest.mkdir(parents=True)
        with zipfile.ZipFile(CELLS[cell]) as files:
            members = [n for n in files.namelist() if Path(n).stem==cell and Path(n).suffix[1:].isdigit()]
            for member in members:
                (dest/Path(member).name).write_bytes(files.read(member))
            if not (dest/(cell+".000")).is_file():
                raise ValueError(f"Missing base cell {cell}")

def pulse(process):
    """仅刷新当前采集进程，图面读取发生在 OpenCPN 正常的 GL 绘制回调内。"""
    windows = windows_for_process(process.pid)
    for handle,title in windows:
        if title.startswith("OpenCPN 5.14"):
            ctypes.windll.user32.RedrawWindow(handle,None,None,0x0185)

def wait_until(process, predicate, profile, timeout=35):
    """刷新采集进程直至动作完成；超时后附带原版日志，便于定位。"""
    deadline = time.monotonic()+timeout
    while time.monotonic()<deadline:
        if process.poll() is not None:
            raise RuntimeError(f"OpenCPN exited with {process.returncode}")
        if predicate():
            return
        pulse(process)
        time.sleep(.2)
    log = profile/"opencpn.log"
    tail = log.read_text(encoding="utf-8",errors="replace").splitlines()[-16:] if log.exists() else []
    raise RuntimeError(f"Timed out: {windows_for_process(process.pid)} {tail}")

def request(path, data):
    """原子发布完整请求，原生观察器在 GL 帧结束时处理。"""
    stage = path/"command.tmp"
    stage.write_text(data,encoding="ascii")
    stage.replace(path/"request")

def read_frame(text):
    """原版给出整数屏幕采样点及反投影坐标，保留三种结果：有海图、无归属、屏幕外。"""
    data = {"visible":[],"controls":[]}
    for line in text.splitlines():
        kind,*fields = line.split()
        if kind=="viewport":
            lat,lon,w,h,ppm,scale,density,world,ref=fields
            data.update(centerLat=float(lat),centerLon=float(lon),width=int(w),height=int(h),viewScalePpm=float(ppm),
                        scaleDenominator=float(scale),pixelsPerMm=float(density),worldPixels=float(world),reference=ref)
        elif kind=="visible":
            data["visible"].append(fields[0])
        elif kind=="control":
            name,lat,lon,x,y,actual_lat,actual_lon,owner=fields
            data["controls"].append(dict(id=name,lat=float(lat),lon=float(lon),x=int(x),y=int(y),
                sampleLat=float(actual_lat),sampleLon=float(actual_lon),onScreen=owner!="outside",
                owner=None if owner in {"none","outside"} else owner))
    return data

def sample(process, path, profile):
    """读取同一绘制帧的视口、有效图块和屏幕取点。"""
    frame = path/"frame"
    request(path,"read 0 0 0\n"+"".join(f"{k} {lat} {lon}\n" for k,(lat,lon) in CONTROLS.items()))
    wait_until(process,frame.exists,profile,90)
    parsed=read_frame(frame.read_text(encoding="ascii"))
    frame.unlink()
    return parsed

def read_decisions(trace):
    """读取 Quilt::Compose 每次候选重建和覆盖判定的原样状态，排查仅在平移历史中出现的选图差异。"""
    groups = []
    for line in trace.splitlines():
        stage,lat,lon,ppm,ref,scale,lost,remaining,tested,ext,*cells = line.split()
        if stage == "begin":
            groups.append(dict(centerLat=float(lat),centerLon=float(lon),viewScalePpm=float(ppm),stages=[]))
        candidates = []
        for record in cells:
            cell,native,included,eclipsed = record.split(",")
            candidates.append(dict(cell=cell,nativeScale=int(native),included=included=="1",eclipsed=eclipsed=="1"))
        groups[-1]["stages"].append(dict(stage=stage,reference=None if ref=="none" else ref,
            referenceScale=int(scale),lostReference=None if lost=="none" else lost,
            remainingEmpty=None if remaining=="-1" else remaining=="1",tested=None if tested=="none" else tested,
            extended=[] if ext=="-" else ext.split(","),candidates=candidates))
    return groups

def capture_route(runtime, root, name, cells, version):
    """逐步重放单次冷启动路线，连续两个完整采样相同后记录。"""
    profile, charts, out = (root/k for k in ("profile","charts","observer"))
    for folder in (profile,charts,out):
        folder.mkdir(parents=True)
    unpack(charts,cells)
    stops = route("US5BALBA" not in cells)
    lat,lon = stops[0][2]
    cfg = configure(profile,charts,lat,lon,.27,10,False,version,False)
    cfg=cfg.replace("FrameWinX=2150","FrameWinX=1024").replace("FrameWinY=1276","FrameWinY=816")
    (profile/"opencpn.conf").write_text(cfg,encoding="utf-8")
    process=subprocess.Popen([str(runtime/"opencpn.exe"),"-p","-c",str(profile),"-D"],cwd=runtime,
                env=dict(os.environ,ENC_QUILT_OBSERVER=str(out)),creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        cases=[]
        offset=0
        for tag,act,(lat,lon),target in stops:
            if act!="initial":
                request(out,f"{act} {lat} {lon} {target or 0}\n")
                wait_until(process,lambda:not (out/"request").exists(),profile)
            last=None
            for _ in range(20):
                observed=sample(process,out,profile)
                at_stop=(abs(observed["centerLat"]-lat)<1e-5 and abs(observed["centerLon"]-lon)<1e-5 and
                         (target is None or abs(observed["scaleDenominator"]/target-1)<.005))
                if at_stop and observed.get("reference") and observed["visible"] and observed==last:
                    break
                last=observed
                time.sleep(.4)
            else:
                raise RuntimeError(f"Viewport did not stabilize: {name}/{tag}")
            observed.update(id=name+"-"+tag,route=name,action=act,targetScale=target,available=cells)
            with (out/"decisions").open("r",encoding="ascii") as traces:
                traces.seek(offset)
                raw=traces.read()
                offset=traces.tell()
            if name=="full" and tag in {"returnSeam","returnWest"}:
                observed["composition"]=read_decisions(raw)
            cases.append(observed)
            print(observed["id"],round(observed["scaleDenominator"]),observed["reference"],observed["visible"],
                {p["id"]:p["owner"] for p in observed["controls"] if p["onScreen"]},flush=True)
        return cases
    finally:
        if process.poll() is None:
            for hwnd,title in windows_for_process(process.pid):
                if title.startswith("OpenCPN 5.14"):
                    ctypes.windll.user32.PostMessageW(hwnd,0x0010,0,0)
            try:
                process.wait(timeout=6)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=10)

def main():
    """以两个全新配置启动固定原版，输出可重放的数值基准。"""
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install",type=Path,required=True)
    parser.add_argument("--source",type=Path,required=True)
    parser.add_argument("--reference-build",type=Path,required=True)
    parser.add_argument("--output",type=Path,required=True)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="enc-quilt-reference-") as t:
        root=Path(t)
        runtime=root/"OpenCPN"
        runtime.mkdir()
        source=observe_executable(args.reference_build.resolve(),args.source.resolve(),runtime)
        copy_runtime(args.install,runtime)
        rows=[]
        for name,cells in (("full",list(CELLS)),("missingWest",["US3MD1AA","US5BALBB"])):
            rows.extend(capture_route(runtime,root/name,name,cells,source["configVersion"]))
        payload=dict(source=source,fixtures={k:digest(v) for k,v in CELLS.items()},cases=rows)
        args.output.parent.mkdir(parents=True,exist_ok=True)
        args.output.write_text(json.dumps(payload,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")

if __name__ == "__main__":
    main()
