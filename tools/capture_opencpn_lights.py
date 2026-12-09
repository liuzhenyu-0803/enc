"""编译固定源码的 LIGHTS05/06，对照各灯色、灯质、角度边界及连续同位标注。使用 x86 MSVC。"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from capture_opencpn_hazard_rules import COMMIT
from capture_opencpn_reference import import_library


def extract(source):
    """保留固定版各函数的完整定义，包括 LIGHTS05 的转发及实际用到的 wxString。"""
    names = ("_parseList", "_selSYcol", "_LITDSN01", "LIGHTS06", "LIGHTS05")
    lines = source.splitlines()
    sections = [next(s for s in lines if s.startswith("#define " + name + " ")) for name in ("UNKNOWN", "LISTSIZE")]
    for name in names:
        signature = re.compile(r"^(static )?(wxString|void|int) +\*?" + name + r"\(")
        first = next(i for i, line in enumerate(lines) if signature.match(line) and ";" not in line)
        end = next(i for i in range(first+1, len(lines)) if lines[i] == "}")
        sections.extend(lines[first:end+1])
    return "\n".join(sections) + "\n"


def portable(source):
    """复用原函数，只把静态状态改为实例成员，并安全地返回 UTF-8 字符串。"""
    text = extract(source)
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    text = re.sub(r"^#if 0\n.*?^#endif", "", text, flags=re.S|re.M)
    text = re.sub(r"[ \t]+\n", "\n", text)
    text = re.sub(r"\n\s*\n", "\n", text)
    text = text[:text.index("return LIGHTS06(param);")+len("return LIGHTS06(param);")] + "\n}\n"
    text = text.replace("static void *LIGHTS06", "wxString LIGHTS06").replace("static void *LIGHTS05", "wxString LIGHTS05")
    text = text.replace("    static double lastLat, lastLon;\n", "").replace("    static wxString lastDescription;\n", "")
    text = re.sub(r"  char \*r = \(char \*\)malloc\(lights06.Len\(\) \+ 1\);\s*strcpy\(r, lights06.mb_str\(\)\);\s*return r;",
                  "  return lights06;", text)
    text = text.replace("sprintf(arc_data,", "CPLsnprintf(arc_data, sizeof(arc_data),")
    text = text.replace("return_value[nfirst_grp] = s[0];", "return_value.replace(nfirst_grp, 1, s, 0, s.firstCharBytes());")
    text = text.replace("    strcat(sym, arc_data);\n    wxString ssym(sym, wxConvUTF8);",
                        "    wxString ssym(sym, wxConvUTF8);\n    ssym.Append(arc_data);")
    return source[:source.index("#include")] + text


def cases():
    """先交错不同位置、相同灯质、空灯质，随后覆盖颜色/射程分支与全部 29 种灯质。"""
    for lon, lat, color in ((0,0,3),(0,0,3),(0,0,4),(1,1,None),(1,1,4),(1,1,3),(1,1,4),(1.0000000001,1,4)):
        yield lon, lat, {} if color is None else {"COLOUR": color}
    # S-64 AA5STNDR #27 的 SIGGRP 是无括号的字符 2。
    yield 10.1509944, 10.1443706, dict(COLOUR=1,LITCHR=2,SECTR1=270,SECTR2=0,SIGGRP=2,SIGPER=5)
    n = 0
    for color in (None,*range(1,14),"1,3","3,1","1,4","4,1","3,4","5,6","1,3,4"):
        for start, end, reach in ((None,None,9.99),(None,None,10),(0,0,0),(0,360,6.99),(0,.99,7),
                                  (0,1,14.99),(180,200,15),(270,0,29.99),(350.74,20.36,30),
                                  (175.15,None,None),(None,20,None)):
            n += 1
            yield n/100., 10, dict(COLOUR=color,SECTR1=start,SECTR2=end,VALNMR=reach)
    for cat in (1,5,6,8,9,11,14,16,"9,8","1,9"):
        for reach in (6,15):
            n += 1
            yield n/100., 10, dict(CATLIT=cat,ORIENT="29.5",LITCHR=12,VALNMR=reach,COLOUR="1,3")
    for vis in (None,1,2,3,6,7,8,"1,7"):
        n += 1
        yield n/100., 10, dict(SECTR1=180,SECTR2=181,VALNMR=0,COLOUR=11,LITVIS=vis)
    for code in range(1,30):
        for group in ("(1)","(3)(1)","(10)(2)"):
            n += 1
            yield n/100., 10, dict(LITCHR=code,SIGGRP=group,COLOUR="4,3,1,6",SIGPER="2.34",HEIGHT="8.5",VALNMR=13)
    for group in (None,"(12)(34)(56)","(A)","(3+1)","3","(12345678901234567890)"):
        n += 1
        yield n/100., 10, dict(LITCHR=13,SIGGRP=group,HEIGHT=1e6,VALNMR=1e6,SIGPER=1e6)
    for value in ("1.15","1.25","1.35","1.45","1.55","1.65","1.75","1.85","1.95",
                  "2.5","-2.5","8.499999999999998","8.500000000000002","9.5","10.5"):
        n += 1
        yield n/100., 10, dict(SIGPER=value,HEIGHT=value,VALNMR=value)


def capture_history(exe, env, output):
    """给原程序输入每个视口首次可见的源记录。每条轨迹用独立进程，以原静态初态开始。"""
    lights = {"A":"10 10 COLOUR=3", "B":"10 20 COLOUR=4", "C":"10 10 COLOUR=3"}
    traces = {"pan":["A","C","B"], "wide":["A","B","C"], "shared":["A","C"],
              "redisplay":["A","C","A","C"]}
    with output.open("w",encoding="utf8",newline="\n") as result:
        result.write("sequence\trecord\tinstructions\n")
        for name, sequence in traces.items():
            rows = "\n".join(lights[key] for key in sequence)+"\n"
            raw = subprocess.check_output([exe],input=rows.encode(),env=env).decode("ascii").splitlines()
            if len(raw) != len(sequence):
                raise ValueError("首次可见轨迹的原版记录数不匹配")
            for key,command in zip(sequence,raw):
                result.write(name+"\t"+key+"\t"+command.rstrip("\x1f")+"\n")


def portable_box(repo):
    """保留 LLBBox::Expand 的三种跨日期线坐标表示和源码的相等阈值。"""
    src=subprocess.check_output(["git","-C",repo,"show",COMMIT+":libs/geoprim/src/bbox.cpp"]).decode()
    pos=src.index("void LLBBox::Expand(")
    body=src[pos:src.index("\n}",pos)+2]
    names={"void LLBBox::Expand(const LLBBox& other)":"void expandLightBounds(LightBounds& box,const LightBounds& other)",
           "*this = other":"box = other","wxMin":"std::min","wxMax":"std::max"}
    for name in ("minlat","maxlat","minlon","maxlon","valid"):
        field={"minlat":"south","maxlat":"north","minlon":"west","maxlon":"east","valid":"valid"}[name]
        body=body.replace("other.m_"+name,"other."+field).replace("m_"+name,"box."+field)
    for old,new in names.items():
        body=body.replace(old,new)
    return src[:src.index("// For compilers")]+body+"\n"


def bounds_source(repo):
    """抽取 BBObj 原函数及绘制末尾的坐标写回。宿主只提供固定相机和字体度量输入。"""
    def read(path):
        return subprocess.check_output(["git","-C",repo,"show",COMMIT+":"+path]).decode()

    def function(src, signature):
        start=src.index(signature)
        return src[start:src.index("\n}",start)+2]

    def section(src, first, last):
        start=src.index(first)
        return src[start:src.index(last,start)+len(last)]

    gfx=read("libs/s52plib/src/s52plib.cpp")
    geo=read("libs/geoprim/src/bbox.cpp")
    chart=read("gui/src/s57chart.cpp")
    point=function(read("gui/src/s57obj.cpp"),"bool S57Obj::SetPointGeometry(")
    vec=function(gfx,"bool s52plib::RenderCachedVectorSymbol(")
    if "BBObj" in vec:
        raise ValueError("缓存矢量的框写回逻辑已改变")
    tx=section(gfx,"GetPixPointSingleNoRotate(rect.x, rect.y + rect.height,","rzRules->obj->BBObj.Expand(bbtext);")
    ca=section(gfx,"GetPixPointSingleNoRotate(dr.m_x - rad, dr.m_y + rad,","rzRules->obj->BBObj.Expand(symbox);")
    sy=section(gfx,"GetPixPointSingle(r.m_x - pivot_x, r.m_y - pivot_y + b_height,","&latmax, &lonmax);")
    select=section(gfx,"if (rzRules->obj->Primitive_type == GEO_POINT)\n    rzRules->obj->BBObj.Expand(symbox);",
                        "rzRules->obj->BBObj.Expand(symbox);")
    return "\n".join([function(geo,"void LLBBox::Set("),function(geo,"void LLBBox::Expand("),
        function(chart,"void s57chart::ResetPointBBoxes("),function(gfx,"bool s52plib::ObjectRenderCheckPos("),
        "void S57Obj::initial(){"+section(point,"double bound =","m_lon + bound);")+"}",
        "void s52plib::arc(ObjRazRules* rzRules,Point dr,float rad){double latmin,lonmin,latmax,lonmax;"+ca+"}",
        "void s52plib::text(ObjRazRules* rzRules,Rect rect){double latmin,lonmin,latmax,lonmax;"+tx+"}",
        "void s52plib::bitmap(ObjRazRules* rzRules,Point r,int pivot_x,int pivot_y,int b_width,int b_height){"
        "double latmin,lonmin,latmax,lonmax; LLBBox symbox;"+sy+"symbox.Set(latmin,lonmin,latmax,lonmax);"+select+"}"])


def main():
    """在临时目录编译参照程序，唯一产物是带输入和完整原规则指令的 TSV。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write-source", action="store_true", help="从固定提交重建生产使用的灯光函数")
    for name in ("source", "install", "wx-include", "output"):
        parser.add_argument("--"+name, required=True, type=Path)
    args = parser.parse_args()
    source = subprocess.check_output(["git","-C",args.source,"show",COMMIT+":libs/s52plib/src/s52cnsy.cpp"]).decode()
    target = Path(__file__).resolve().parents[1] / "third_party/opencpn/portrayal/lights.inc"
    if args.write_source:
        target.write_text(portable(source),encoding="utf8",newline="\n")
    elif target.read_text(encoding="utf8") != portable(source):
        raise ValueError("生产使用的灯光函数偏离固定源码")
    box=target.parents[1]/"geoprim/light_bounds.inc"
    if args.write_source:
        box.write_text(portable_box(args.source),encoding="utf8",newline="\n")
    elif box.read_text(encoding="utf8")!=portable_box(args.source):
        raise ValueError("灯的日期线包围框偏离原版 Expand")
    with tempfile.TemporaryDirectory(prefix="enc-light-reference-") as temp:
        work = Path(temp)
        (work/"upstream_lights.inc").write_text(extract(source),encoding="utf8")
        (work/"upstream_light_bounds.inc").write_text(bounds_source(args.source),encoding="utf8")
        (work/"wx").mkdir()
        wx = args.wx_include.resolve()
        shutil.copy(wx/"wx/msw/setup.h",work/"wx/setup.h")
        library = import_library(work,args.install/"wxbase32u_vc14x.dll")
        exe = work/"lights.exe"
        subprocess.run(["cl","/nologo","/EHsc","/utf-8","/MD","/O2","/std:c++17","/DWXUSINGDLL",
                        "/DwxNO_AUTOLIB","/DUNICODE","/D_UNICODE","/D__WXMSW__","/D_CRT_SECURE_NO_WARNINGS",
                        "/I"+str(work),"/I"+str(wx),str(Path(__file__).resolve().with_suffix(".cpp")),
                        "/link","/out:"+str(exe),library],cwd=work,check=True)
        lines = [" ".join((str(lon),str(lat),*(f"{k}={v}" for k,v in attrs.items() if v is not None)))
                 for lon,lat,attrs in cases()]
        env = dict(os.environ,PATH=str(args.install.resolve())+os.pathsep+os.environ["PATH"])
        output = subprocess.check_output([exe],input=("\n".join(lines)+"\n").encode(),env=env).decode("ascii")
        commands = output.splitlines()
        if len(commands) != len(lines):
            raise ValueError("每个输入必须有一串原版指令")
        capture_history(exe,env,args.output.with_name("lights05-history.tsv"))
        bounds=args.output.with_name("lights05-bounds.tsv")
        with bounds.open("w",encoding="utf8",newline="\n") as trace:
            trace.write("shape\tcenter\twidth\tworldPixels\tstyle\teligible\tvalid\twest\tsouth\teast\tnorth\tinstructions\n")
            for shape in ("sector","raster","vector","flare","dateline"):
                trace.write(subprocess.check_output([exe,shape],env=env).decode("ascii").replace("\r\n","\n"))
        with args.output.open("w",encoding="utf8",newline="\n") as result:
            result.write("lon lat attributes\tinstructions\n")
            for line,command in zip(lines,commands):
                result.write(line+"\t"+command.rstrip("\x1f")+"\n")


if __name__ == "__main__":
    main()
