// 空间边只在设备显示密度变化时重新简化。投影保留原 SENC 的 float 米取整。
#include "base_strokes.h"
#include "frame_profile.h"
#include "chart_complex_line.h"
#include "../src/senc_coordinates.h"
#include "../src/senc_edge_order.h"
#include <enc/gl/line_style.h>
#include <algorithm>
#include <cmath>
namespace enc::gl {
BaseStrokes::BaseStrokes(const DayChart& chart):compilationScale_(chart.compilationScale),origin_(senc::cellOrigin(chart)) {
    const double north=origin_ ? senc::northing(origin_->lat) : 0;
    const auto add=[&](const Ring& ring,const DayFeature& f,std::vector<LineEdgeEnd> topology) {
        if (ring.size()<2) return;
        Part p{f.objectIndex,f.scaleMinimum,f.coastCategory,f.radarConspicuous,f.positionQuality,
               f.object==DayObject::Coastline,prepareDepthContour(f),std::move(topology)};
        if (p.object>=0 && std::size_t(p.object)<chart.objects.size()) p.period=FeaturePeriod::from(chart.objects[p.object]);
        const auto center=.5+ring.front().lon/360.;
        p.minX=p.minY=1.e30;p.maxX=p.maxY=-1.e30;
        for (const auto pos:ring) {
            const auto y=senc::northing(pos.lat);
            ScreenPoint coord{center+std::remainder(.5+pos.lon/360.-center,1.),.5-y/(360*senc::radius*senc::radians)};
            if (origin_ && !p.topology.empty()) {
                const double mx=std::remainder(pos.lon-origin_->lon,360.)*senc::radians*senc::radius;
                const double my=y-north;
                p.meters.push_back({mx,my});
                coord={.5+(origin_->lon+float(mx)/(senc::radius*senc::radians))/360.,
                       .5-(north+float(my))/(360*senc::radius*senc::radians)};
            }
            p.world.push_back(coord);
            p.minX=std::min(p.minX,coord.x);p.maxX=std::max(p.maxX,coord.x);
            p.minY=std::min(p.minY,coord.y);p.maxY=std::max(p.maxY,coord.y);
        }
        parts_.push_back(std::move(p));
    };
    for (const auto& f:chart.features) {
        if (f.object!=DayObject::Coastline && f.object!=DayObject::DepthContour) continue;
        for (std::size_t i=0;i<f.lines.size();++i)
            add(f.lines[i],f,i<f.lineEdges.size()?f.lineEdges[i]:std::vector<LineEdgeEnd>{});
    }
    levels_ = chartContourLevels(chart);
}
void BaseStrokes::append(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,
                         const DepthDisplaySettings& settings,double dpi,const ChartPalette& palette,const AreaGraphics& graphics,const senc::ConnectorDirections& connectors,bool connectorsChanged,const senc::EdgePriorities& owners) {
    if (connectorsChanged) density_=0;
    const double density=settings.displayPixelsPerMm>0 ? settings.displayPixelsPerMm : dpi/25.4;
    profile::Timer strokeTimer(profile::BaseStrokes);
    if (density_!=density) {
        const double tolerance=compilationScale_*.25/(1000*density);
        for (auto& part:parts_) {
            part.segments.clear();
            if (part.meters.empty()) {
                for (std::size_t i=1;i<part.world.size();++i) part.segments.emplace_back(i-1,i);
                continue;
            }
            std::size_t first=0;
            for (const auto& edge:part.topology) {
                if (edge.end<=first || edge.end>=part.world.size()) break;
                senc::edgeRuns(first,edge,senc::connectorReversed(connectors,edge.recordId,edge.reversed),tolerance,[&](auto i){auto p=part.meters[i];return std::make_pair(p.x,p.y);},
                    [&](const auto& indices){for (std::size_t i=1;i<indices.size();++i) part.segments.emplace_back(indices[i-1],indices[i]);});
                first=edge.end;
            }
        }
        density_=density;
    }
    const auto chosen=selectSafetyContour(levels_,settings.safetyContour,settings.deepContour);
    const double xMargin=(v.width*.5+4*density)/v.worldPixels,yMargin=(v.height*.5+4*density)/v.worldPixels;
    for (const auto& p:parts_) {
        if (p.maxY<v.centerY-yMargin || p.minY>v.centerY+yMargin) continue;
        const auto contour=p.isCoast ? DepthContourStyle{}:depthContourStyle(p.contour,settings.safetyContour,chosen);
        if (!contour.visible) continue;
        const bool safety=!p.isCoast && contour.safety;
        if (!p.period.allows(settings.visibility) ||
            !featureScale(settings,p.isCoast ? "COALNE" : contour.areaLine ? "DEPARE" : "DEPCNT",p.isCoast ? 0 : 2,
                          p.isCoast ? 7 : contour.priority(),p.isCoast || safety ? 0 : 2,
                          safety ? 100000001 : p.scamin,v.scaleDenominator,compilationScale_)) continue;
        const bool dashCoast=p.coast==6 || p.coast==7 || p.coast==8 || p.coast==10;
        const bool inaccurate=p.isCoast && !dashCoast && p.quality>=2 && p.quality<=9;
        const int priority=p.isCoast ? 7 : contour.priority();
        const auto segmentVisible=[&](std::size_t a,std::size_t b) {
            if (p.topology.empty() || owners.owners.empty()) return true;
            const auto it=std::lower_bound(p.topology.begin(),p.topology.end(),std::max(a,b),
                [](const LineEdgeEnd& edge,auto vertex){return edge.end<vertex;});
            if (it==p.topology.end()) return true;
            const auto start=it==p.topology.begin()?0:(it-1)->end;
            const auto bits=owners.mask(it->recordId,it->reversed,priority);
            return bool(bits & (a==start ? senc::Start : b==it->end ? senc::End : senc::Middle));
        };
        for (double turn=std::ceil(v.centerX-xMargin-p.maxX);turn<=std::floor(v.centerX+xMargin-p.minX);++turn) {
            const auto at=[&](std::size_t i){return ScreenPoint{v.width*.5+(p.world[i].x+turn-v.centerX)*v.worldPixels,
                v.height*.5+(p.world[i].y-v.centerY)*v.worldPixels};};
            if (inaccurate) {
                if (const auto* style=graphics.line("LOWACC21")) {
                    std::vector<ScreenPoint> path;
                    for (std::size_t j=1;j<p.world.size();++j) {
                        if (!segmentVisible(j-1,j)) {
                            if (path.size()>1) appendComplexPath(mesh,base,v,graphics,*style,path,density,p.object,7,2);
                            path.clear();continue;
                        }
                        if (path.empty()) path.push_back(at(j-1));
                        path.push_back(at(j));
                    }
                    appendComplexPath(mesh,base,v,graphics,*style,path,density,p.object,7,2);
                }
                continue;
            }
            const auto draw=[&](ChartColor color,double width,bool dash) {
                StrokeList ink;
                for (const auto& idx:p.segments) if (segmentVisible(idx.first,idx.second))
                    stroke(ink,v,at(idx.first),at(idx.second),cartographicLineWidth(width,density),palette[std::size_t(color)],dash?3*density:0,.66,1,
                           p.meters.empty() || turn!=std::round(v.centerX-(p.minX+p.maxX)*.5)?nullptr:&p.meters[idx.first],
                           p.meters.empty()?nullptr:&p.meters[idx.second]);
                emitInk(mesh,base,v,ink,p.object,p.isCoast?7:contour.priority(),2);
            };
            if (p.isCoast) {
                if (!dashCoast && p.radar==1) draw(ChartColor::CHMGF,3,false);
                draw(ChartColor::CSTLN,1,dashCoast);
            } else draw(contour.color(),contour.width(),contour.lowAccuracy);
        }
    }
}
}
