// 危险物线面边界的实线和虚线。GL 宽线沿短轴加宽；移动端使用同一组三角形。
#include "frame_profile.h"
#include "hazard_edges.h"
#include "area_fill.h"
#include "chart_strokes.h"
#include "chart_complex_line.h"
#include "../src/senc_coordinates.h"
#include <enc/gl/area_graphics.h>
#include <enc/gl/line_style.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace enc::gl {
namespace {
constexpr double pi=3.14159265358979323846;
// Web Mercator 南向坐标，与图层的北向上相机共享单位。
double south(double latitude) {
    return .5-std::asinh(std::tan(std::clamp(latitude,-85.05112878,85.05112878)*pi/180))/(2*pi);
}
}

HazardEdges::HazardEdges(const DayChart& chart):origin_(senc::cellOrigin(chart)) {
    std::set<int> coast;
    std::set<std::pair<int,int>> starts,ends,direct;
    for (const auto& feature:chart.features) {
        if (feature.object!=DayObject::Coastline) continue;
        for (const auto& line:feature.lineEdges) {
            std::size_t first=0;
            for (const auto& edge:line) {
                if (edge.recordId && edge.end>first+1) {
                    coast.insert(edge.recordId);
                    starts.emplace(edge.startNode,edge.recordId);
                    ends.emplace(edge.recordId,edge.endNode);
                } else if (edge.recordId) direct.emplace(edge.startNode,edge.endNode);
                first=edge.end;
            }
        }
    }
    const auto add=[&](const UnderwaterHazard& item) {
        if (item.geometry==HazardGeometry::Point || item.objectIndex<0) return;
        Boundary boundary{prepareHazard(item),item.objectIndex,item.scaleMinimum,{}};
        boundary.areas=item.areas;
        double lo=1.,hi=0.;
        for (const auto& area:boundary.areas) for (const auto p:area.outer) {
            const auto y=south(p.lat);lo=std::min(lo,y);hi=std::max(hi,y);
        }
        boundary.centerY=(lo+hi)*.5;
        for (const auto& edge:item.edges) {
            for (std::size_t i=1;i<edge.points.size();++i) {
                const auto a=edge.points[i-1],b=edge.points[i];
                const double ax=.5+a.lon/360, bx=ax+std::remainder((b.lon-a.lon)/360,1.);
                if (ax==bx && a.lat==b.lat) continue;
                const bool start=i==1,end=i+1==edge.points.size();
                const bool owned=start && end ? direct.count({edge.startNode,edge.endNode}) :
                    start ? starts.count({edge.startNode,edge.recordId}) : end ? ends.count({edge.recordId,edge.endNode})
                    : coast.count(edge.recordId);
                boundary.parts.push_back({ax,south(a.lat),bx,south(b.lat),edge.reversed && !start && !end,
                                          owned,edge.positionQuality>=2 && edge.positionQuality<=9,start});
            }
        }
        if (!boundary.parts.empty() || !boundary.areas.empty()) boundaries_.push_back(std::move(boundary));
    };
    for (const auto& wreck:chart.wrecks) add(wreck);
    for (const auto& obstruction:chart.obstructions) add(obstruction);
}

void HazardEdges::append(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,
                         const DepthDisplaySettings& display,double dpi,const ChartPalette& palette,const HazardSymbols& symbols) const {
    profile::Timer frameTimer(profile::HazardEdges);
    const double density=display.displayPixelsPerMm>0 ? display.displayPixelsPerMm : dpi/25.4;
    for (const auto& edge:boundaries_) {
        const auto style=hazardStyle(edge.rules,display);
        if ((display.displayCategory<2 && !style.displayBase) ||
            (!style.ignoreScaleMinimum && edge.scamin>0 && v.scaleDenominator>edge.scamin)) continue;
        if (!style.showBoundary) continue;
        if (style.fill) appendChartArea(mesh,base,v,edge.areas,edge.object,style.priority,
            palette[std::size_t(*style.fill)],1,{},origin_,edge.centerY);
        if (style.foulPattern) {
            auto tile=symbols.areas().tile("FOULAR01",density,symbols.atlas());
            if (tile) appendChartArea(mesh,base,v,edge.areas,edge.object,style.priority,{255,255,255},1,tile,origin_,edge.centerY);
        }
        const int primitive=edge.rules.geometry==HazardGeometry::Area ? 3 : 2;
        const auto* low=symbols.areas().line(style.lowAccuracyEdgeColor(edge.rules.geometry)==ChartColor::CHGRD ? "LOWACC31" : "LOWACC41");
        const auto* boundary=style.symbolizedBoundary ? symbols.areas().line("NAVARE51") :
            edge.rules.kind==HazardKind::Wreck && style.lowAccuracy ? low : nullptr;
        if (boundary || (style.useEdgeQuality && low)) {
            std::vector<ScreenPoint> path;
            const LineGraphic* selected=nullptr;
            const auto flush=[&] {
                if (selected && path.size()>1)
                    appendComplexPath(mesh,base,v,symbols.areas(),*selected,path,density,edge.object,style.priority,primitive);
                path.clear();
            };
            for (const auto& seg:edge.parts) {
                const auto* graphic=boundary ? boundary : seg.lowQuality && style.useEdgeQuality ? low : nullptr;
                if (seg.coastOwned && style.priority<7) graphic=nullptr;
                if (seg.begin || graphic!=selected) flush();
                selected=graphic;
                if (!graphic) continue;
                const auto turn=std::round(v.centerX-(seg.ax+seg.bx)*.5);
                const ScreenPoint a{v.width*.5+(seg.ax+turn-v.centerX)*v.worldPixels,v.height*.5+(seg.ay-v.centerY)*v.worldPixels};
                const ScreenPoint b{v.width*.5+(seg.bx+turn-v.centerX)*v.worldPixels,v.height*.5+(seg.by-v.centerY)*v.worldPixels};
                if (path.empty()) path.push_back(a);
                path.push_back(b);
            }
            flush();
        }
        if (boundary) continue;
        const auto& rgb=palette[static_cast<std::size_t>(style.boundaryColor)];
        const double half=std::round(cartographicLineWidth(style.boundaryWidth,density))*.5;
        const bool dashed=style.boundaryStyle==StrokePattern::Dashes;
        const double cycle=style.boundaryStyle==StrokePattern::Solid ? 0 : density*(dashed?3:1);
        StrokeList strokes;
        for (const auto& seg:edge.parts) {
            if ((seg.coastOwned && style.priority<7) || (seg.lowQuality && style.useEdgeQuality)) continue;
            double ay=(seg.ay-v.centerY)*v.worldPixels,by=(seg.by-v.centerY)*v.worldPixels;
            if (std::min(ay,by)>v.height*.5+half || std::max(ay,by)<-v.height*.5-half) continue;
            const auto turns=std::ceil(v.centerX-std::max(seg.ax,seg.bx)-(v.width*.5+half)/v.worldPixels);
            const auto last=std::floor(v.centerX-std::min(seg.ax,seg.bx)+(v.width*.5+half)/v.worldPixels);
            for (double turn=turns;turn<=last;++turn) {
                double ax=(seg.ax-v.centerX+turn)*v.worldPixels,bx=(seg.bx-v.centerX+turn)*v.worldPixels;
                ScreenPoint a{ax+v.width*.5,ay+v.height*.5},b{bx+v.width*.5,by+v.height*.5};
                if (seg.reversed && cycle) std::swap(a,b);
                stroke(strokes,v,a,b,cartographicLineWidth(style.boundaryWidth,density),rgb,cycle,dashed?.66:.5);
            }
        }
        emitInk(mesh,base,v,strokes,edge.object,style.priority,edge.rules.geometry==HazardGeometry::Area ? 3 : 2);
    }
}
}
