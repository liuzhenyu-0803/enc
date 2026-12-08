// 将 chartsymbols.xml 中的 HPGL 笔序转换为无窗口依赖的毫米制路径。
#include "area_graphics_data.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>

namespace enc::gl::hpgl {
namespace {
using Paths=std::vector<std::vector<HpglPoint>>;
// XML 整数量，如 width、distance.min、origin.x 等。
int integer(const CPLXMLNode* node,const char* name) { return std::stoi(CPLGetXMLValue(node,name,"0")); }
// 完整 HPGL 笔迹以相邻 SP/SW/ST 划分批次；保留子路径以区分落笔和抬笔。
std::vector<HpglInk> parse(std::string source,std::string refs,int pivotX,int pivotY,bool pattern) {
    std::map<char,std::string> names;
    for (std::size_t i=0;i+6<=refs.size();i+=6) names[refs[i]]=refs.substr(i+1,5);
    std::vector<HpglInk> output;
    HpglInk pen;
    pen.color=refs.size()>=6?refs.substr(1,5):std::string{};
    HpglPoint cursor{};
    Paths strokes,polygon;
    bool filling=false;
    const auto emit=[&](const Paths& paths,HpglKind kind) {
        auto ink=pen;
        ink.kind=kind;
        for (const auto& part:paths) if (part.size()>1 || kind==HpglKind::Dot) ink.paths.push_back(part);
        if (!ink.paths.empty()) output.push_back(std::move(ink));
    };
    const auto flush=[&] {emit(strokes,HpglKind::Stroke);strokes.clear();};
    std::istringstream commands(source);
    std::string cmd;
    while (std::getline(commands,cmd,';')) {
        if (cmd.empty()) continue;
        const auto verb=cmd.substr(0,2);
        auto arg=cmd.substr(2);
        if (verb=="SP" || verb=="SW" || verb=="ST") {
            flush();
            if (verb=="SP" && !arg.empty()) pen.color=names.at(arg[0]);
            if (verb=="SW") pen.penWidth=std::max(1,std::stoi(arg));
            if (verb=="ST") pen.transparency=std::clamp(std::stoi(arg),0,4);
        } else if (verb=="PM") {
            flush(); filling=arg=="0";
            if (filling) polygon={{cursor}};
            else if (!polygon.empty() && !polygon.back().empty()) polygon.back().push_back(polygon.back().front());
        } else if (verb=="FP") emit(polygon,HpglKind::Fill);
        else if (verb=="CI") {
            auto& paths=filling?polygon:strokes;
            const double radius=std::stod(arg)*.01;
            // Qt 对一个椭圆以四段三次 Bezier 表示，小半径用自适应折线近似。
            std::vector<HpglPoint> circle;
            constexpr double pi=3.14159265358979323846;
            int sides=64;
            if (pattern) {
                // OpenCPN 桌面图案在纸面毫米坐标中先把曲线转折线，再取整到设备像素。
                sides=4;
                while (radius*(1-std::cos(pi/sides))>.25 && sides<1024) sides*=2;
            }
            for (int k=0;k<=sides;++k) {
                const double a=2*pi*k/sides;
                circle.push_back({cursor.x+radius*std::cos(a),cursor.y+radius*std::sin(a)});
            }
            paths.push_back(std::move(circle));
        } else if (verb=="PU" || verb=="PD") {
            if (verb=="PD" && arg.empty()) {emit({{cursor}},HpglKind::Dot);continue;}
            std::replace(arg.begin(),arg.end(),',',' ');
            std::istringstream coords(arg);
            auto& paths=filling?polygon:strokes;
            int x,y;
            while(coords>>x>>y) {
                HpglPoint point{(x-pivotX)*.01,(y-pivotY)*.01};
                if (verb=="PU") paths.push_back({point});
                else {
                    if (paths.empty() || paths.back().empty() || paths.back().back().x!=cursor.x ||
                        paths.back().back().y!=cursor.y) paths.push_back({cursor});
                    paths.back().push_back(point);
                }
                cursor=point;
            }
        } else throw std::runtime_error("Unsupported HPGL operation "+verb);
    }
    flush();
    return output;
}
// 根据原始笔画的覆盖区合并 A 和 B 各自的横跨中心线的笔迹。
void boundaryLetters(LineGraphic& graphic,double height) {
    struct Bounds { double l,t,r,b; std::size_t index; };
    std::vector<Bounds> parts;
    for (std::size_t i=0;i<graphic.ink.size();++i) {
        const auto& ink=graphic.ink[i];
        const auto first=ink.paths.front().front();
        Bounds box{first.x,first.y,first.x,first.y,i};
        for (const auto& path:ink.paths) for (const auto pt:path) {
            box.l=std::min(box.l,pt.x);box.t=std::min(box.t,pt.y);
            box.r=std::max(box.r,pt.x);box.b=std::max(box.b,pt.y);
        }
        const double radius=ink.kind==HpglKind::Fill?0.:ink.penWidth*.15;
        box.l-=radius;box.t-=radius;box.r+=radius;box.b+=radius;
        parts.push_back(box);
    }
    std::stable_sort(parts.begin(),parts.end(),[](const auto& a,const auto& b){return a.l<b.l;});
    for (std::size_t begin=0;begin<parts.size();) {
        auto b=parts[begin];
        std::size_t end=begin+1;
        while(end<parts.size() && parts[end].l<=b.r) {
            const auto p=parts[end++];
            b.r=std::max(b.r,p.r);b.t=std::min(b.t,p.t);b.b=std::max(b.b,p.b);
        }
        if (b.t<0 && b.b>0 && b.b-b.t>height*.5)
            for (auto j=begin;j<end;++j) graphic.ink[parts[j].index].boundaryMarkX=(b.l+b.r)*.5;
        begin=end;
    }
}
}

std::vector<HpglInk> compileHpgl(const CPLXMLNode* node) {
    const auto* v=CPLGetXMLNode(node,"vector");
    if (!v) return {};
    const auto* hp=CPLGetXMLValue(v,"HPGL",CPLGetXMLValue(node,"HPGL",""));
    return parse(hp,CPLGetXMLValue(node,"color-ref",""),integer(v,"pivot.x"),integer(v,"pivot.y"),false);
}

LineGraphic pointAsLine(const CPLXMLNode* node) {
    const auto* vector=CPLGetXMLNode(node,"vector");
    const auto* bitmap=CPLGetXMLNode(node,"bitmap");
    const auto prefer=std::string_view(CPLGetXMLValue(node,"prefer-bitmap","yes"));
    const auto* geometry=vector && (!bitmap || prefer=="no" || prefer=="false") ? vector : bitmap;
    if (!geometry) return {};
    const auto px=integer(geometry,"pivot.x"),py=integer(geometry,"pivot.y");
    const auto period=integer(geometry,"width")+integer(geometry,"origin.x")-px;
    const auto* hp=CPLGetXMLValue(node,"vector.HPGL",CPLGetXMLValue(node,"HPGL",""));
    LineGraphic result{period*.01,parse(hp,CPLGetXMLValue(node,"color-ref",""),px,py,false)};
    // QUESMRK1 的点位图框与 HPGL 笔迹相距约 16 mm。离屏起点仍可能在视口内留下笔迹。
    for (const auto& ink:result.ink) for (const auto& path:ink.paths) for (const auto& point:path)
        result.reachMm=std::max(result.reachMm,std::hypot(point.x,point.y)+ink.penWidth*.15);
    return result;
}

Graphic read(const CPLXMLNode* node,bool pattern) {
    Graphic out;
    const auto* v=CPLGetXMLNode(node,"vector"),*bitmap=CPLGetXMLNode(node,"bitmap");
    const auto* hp=CPLGetXMLValue(node,"vector.HPGL",CPLGetXMLValue(node,"HPGL",""));
    if (bitmap && (!v || !*hp || std::string_view(CPLGetXMLValue(node,"definition",""))=="R")) {
        out.atlasX=integer(bitmap,"graphics-location.x");out.atlasY=integer(bitmap,"graphics-location.y");
        out.atlasW=integer(bitmap,"width");out.atlasH=integer(bitmap,"height");
        return out;
    }
    if (!v || !*hp) throw std::runtime_error("Missing HPGL graphic");
    const int px=integer(v,"pivot.x"),py=integer(v,"pivot.y");
    out.left=integer(v,"origin.x")-px;out.top=integer(v,"origin.y")-py;
    out.right=out.left+integer(v,"width");out.bottom=out.top+integer(v,"height");
    out.spacing=integer(v,"distance.min");
    out.line.periodMm=.01*out.right;
    out.line.ink=parse(hp,CPLGetXMLValue(node,"color-ref",""),px,py,pattern);
    if (pattern) {
        out.left=std::min(0,out.left);out.top=std::min(0,out.top);
        out.right=std::max(0,out.right);out.bottom=std::max(0,out.bottom);
    } else if (std::string_view(CPLGetXMLValue(node,"name",""))=="MARSYS51")
        boundaryLetters(out.line,(out.bottom-out.top)*.01);
    return out;
}
}
