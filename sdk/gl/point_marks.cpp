// 按真实 SENC 标位与制图表行组织点图示、实测水深及要素文字。相机变化时只查询可见纬带。
#include "../src/rule_program.h"
#include "frame_profile.h"
#include "point_instructions.h"
#include "light_parts.h"
#include "../src/s52_source.h"
#include "../src/senc_coordinates.h"
#include "../src/lookup_symbol_angle.h"
#include <enc/area_procedure.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <tuple>

namespace enc::gl {
namespace {
// 视口以归一化 Web Mercator 坐标表示；高纬度截取与地图宿主一致。
std::array<double,2> project(GeoPoint p)
{
    const double lat=std::clamp(p.lat,-85.05112877980659,85.05112877980659);
    return {.5+p.lon/360.,.5-std::asinh(std::tan(lat*senc::radians))/(360*senc::radians)};
}
// OpenCPN 以整个 SENC 几何外包框放置线面上的显示符号和文字，不随可见片段改变。
std::array<double,4> geometryBounds(const ChartGeometry& shape)
{
    const auto anchor=project(shape.anchor);
    std::array<double,2> lo{std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity()},hi{-lo[0],-lo[1]};
    const auto add=[&](const Ring& ring) {
        for (const auto& point:ring) {
            auto xy=project(point);
            xy[0]=anchor[0]+std::remainder(xy[0]-anchor[0],1.);
            for (int i=0;i<2;++i) { lo[i]=std::min(lo[i],xy[i]); hi[i]=std::max(hi[i],xy[i]); }
        }
    };
    for (const auto& area:shape.areas) add(area.outer);
    for (const auto& line:shape.lines) add(line);
    if (lo[0]>hi[0]) return {anchor[0],anchor[1],0,0};
    return {.5*(lo[0]+hi[0]),.5*(lo[1]+hi[1]),.5*(hi[0]-lo[0]),.5*(hi[1]-lo[1])};
}
// 每个线程重用近期规则。清理只在一帧开始时进行，CS 递归不会失效外层引用。
using Programs=std::map<std::string,std::vector<PointCommand>>;
Programs& framePrograms()
{
    static thread_local Programs cache;
    if (cache.size()>2048) cache.clear();
    return cache;
}
// 锚点落在屏外时，仍检查实际笔迹是否延伸进当前视口。
bool withinScreen(const std::vector<Vertex>& vertices,double x,double y,const ChartBaseView& view)
{
    if (vertices.empty()) return false;
    double l=vertices.front().dx,r=l,t=vertices.front().dy,b=t;
    for (const auto& v:vertices) {
        l=std::min(l,double(v.dx)); r=std::max(r,double(v.dx));
        t=std::min(t,double(v.dy)); b=std::max(b,double(v.dy));
    }
    return x+r>0 && x+l<view.width && y+b>0 && y+t<view.height;
}
// RenderMPSArray 使用当前设备字体的字宽与字高计算各个码位的定位点。
void soundingDigit(PointMark& mark,const SoundingFont& font,std::string_view name,const HazardSymbols& symbols,
                   const ChartBaseView& view)
{
    if (!font.atlas || font.atlas->width<=0 || font.atlas->height<=0) return;
    const auto slot=name[6]-'0',digit=name[7]-'0';
    const auto& rect=font.digits.at(digit);
    if (rect.width<=0 || rect.height<=0) return;
    const auto color=symbols.areas().color(name[5]=='G'?"SNDG1":"SNDG2").value();
    const auto box=font.digitBox(slot,digit);
    const int px=-box.left,py=-box.top;
    // 原版先组合屏幕正交矩阵和每个数字的浮点平移，再乘字形四角。保持同一量化次序，
    // 否则线性过滤在恰好跨过 1/256 纹素的位置会改变边缘灰度。
    const auto offset=[&](double screen,double extent,float anchor,int pivot,int corner,int sign) {
        const float step=float(sign*2./extent),translation=float(screen)-float(pivot);
        const float origin=step*float(-extent*.5);
        const float ndc=std::fma(step,float(corner),std::fma(step,translation,origin));
        const float anchorNdc=float(sign*2.*view.worldPixels/extent)*anchor;
        return float((double(ndc)-anchorNdc)/step);
    };
    const auto v=[&](int dx,int dy) -> Vertex {
        return {mark.localX,mark.localY,offset(mark.graphics.screenX,view.width,mark.localX,px,dx,1),
                offset(mark.graphics.screenY,view.height,mark.localY,py,dy,-1),color[0]/256.f,color[1]/256.f,color[2]/256.f,1,
                float(rect.left+dx)/font.atlas->width,float(rect.top+dy)/font.atlas->height};
    };
    const auto tl=v(0,0),tr=v(rect.width,0),bl=v(0,rect.height),br=v(rect.width,rect.height);
    mark.soundingVertices.insert(mark.soundingVertices.end(),{tl,tr,bl,bl,tr,br});
}

}

// 把完整单元的符号、文字定位点及测深拆点一次性加入纬度索引。
PointMarks::PointMarks(const DayChart& chart) : compilationScale_(chart.compilationScale),objects_(chart.objects)
{
    periods_.reserve(objects_.size());
    for (const auto& object:objects_) periods_.push_back(FeaturePeriod::from(object));
    const auto origin=senc::cellOrigin(chart);
    const double north=origin?senc::northing(origin->lat):0;
    const auto displayPoint=[&](GeoPoint p) {
        if (!origin) return project(p);
        const auto xy=senc::projectedPoint(p,*origin,north);
        return std::array<double,2>{.5+xy.first/360.,.5+xy.second/360.};
    };
    const auto valid=[&](int index){return index>=0 && std::size_t(index)<objects_.size();};
    std::set<std::pair<double,double>> floating;
    for (const auto& nav:chart.navPoints)
        if (valid(nav.objectIndex) && objects_[nav.objectIndex].objectClass.rfind("BOY",0)==0)
            floating.emplace(nav.position.lon,nav.position.lat);
    for (const auto& g:chart.lookupFeatures)
        if (valid(g.objectIndex) && (objects_[g.objectIndex].objectClass=="LITFLT" || objects_[g.objectIndex].objectClass=="LITVES"))
            floating.emplace(g.anchor.lon,g.anchor.lat);
    for (const auto& g:chart.lookupFeatures) {
        if (!valid(g.objectIndex)) continue;
        const auto p=displayPoint(g.anchor);
        const auto box=g.primitive==1?std::array<double,4>{p[0],p[1],0,0}:geometryBounds(g);
        if (!std::isfinite(box[0]) || !std::isfinite(box[1])) continue;
        // 线面以整幅几何包围框的墨卡托中心放置注记，点要素直接保留源经纬度。
        const auto anchor=g.primitive==1 ? g.anchor :
            GeoPoint{(box[0]-.5)*360.,std::atan(std::sinh((.5-box[1])*360.*senc::radians))/senc::radians};
        entries_.push_back({box[0],box[1],anchor,g.objectIndex,g.scaleMinimum,g.positionQuality,g.primitive,
                            floating.count({g.anchor.lon,g.anchor.lat})!=0,false,false,{},box[2],box[3]});
    }
    for (const auto& nav:chart.navPoints) {
        if (!valid(nav.objectIndex)) continue;
        const auto xy=displayPoint(nav.position);
        if (std::isfinite(xy[0]) && std::isfinite(xy[1]))
            entries_.push_back({xy[0],xy[1],nav.position,nav.objectIndex,nav.scaleMinimum,0,1,
                               floating.count({nav.position.lon,nav.position.lat})!=0});
    }
    for (const auto& h:chart.obstructions) {
        if (!valid(h.objectIndex) || objects_[h.objectIndex].attribute("OBJNAM").empty()) continue;
        const auto center=h.sourceExtent ? senc::hazardCenter(*h.sourceExtent,h.geometry) : h.position;
        const auto anchor=h.sourceExtent && h.geometry==HazardGeometry::Line ? senc::sourceHazardCenter(*h.sourceExtent) : center;
        const auto xy=displayPoint(center);
        const auto rules=prepareHazard(h);
        const int primitive=rules.geometry==HazardGeometry::Point ? 1 : rules.geometry==HazardGeometry::Area ? 3 : 2;
        entries_.push_back({xy[0],xy[1],anchor,h.objectIndex,h.scaleMinimum,h.positionQuality,primitive});
        entries_.back().nameIndex=int(namedHazards_.size());
        namedHazards_.push_back(rules);
    }
    const auto has=[](const std::vector<int>& values,int n){return std::find(values.begin(),values.end(),n)!=values.end();};
    for (const auto& s:chart.soundings) {
        if (!valid(s.objectIndex)) continue;
        const bool swept=has(s.technique,6),unreliable=(s.positionQuality>=2 && s.positionQuality<=9) ||
            has(s.status,18) || has(s.quality,3) || has(s.quality,4) || has(s.quality,5) || has(s.quality,8) || has(s.quality,9);
        for (const auto& p:s.points) {
            const auto xy=displayPoint(p.position);
            if (std::isfinite(xy[0]) && std::isfinite(xy[1]) && std::isfinite(p.depth))
                entries_.push_back({xy[0],xy[1],p.position,s.objectIndex,s.scaleMinimum,s.positionQuality,1,false,swept,unreliable,p.depth});
        }
    }
    // 用当前单元的文字长度保守扩大空间查询；离屏标签可伸入相邻屏幕。
    std::size_t maxChars=1;
    for (const auto& obj:objects_) {
        if (obj.objectClass=="NEWOBJ") {
            for (const auto& cmd:parsePointCommands(s52::symbolInstructions(obj))) {
                if (cmd.op!="CA") continue;
                if (const auto arc=lights::parseArc(cmd.args)) {
                    arcReachMm_=std::max(arcReachMm_,std::max(arc->radiusMm,arc->legsMm)+.5*arc->width);
                    arcBorderPixels_=std::max(arcBorderPixels_,.5*arc->outlineWidth+2.);
                }
            }
        }
        maxChars=std::max(maxChars,obj.name.size());
        for (const auto& attr:obj.attributes) maxChars=std::max(maxChars,attr.second.size());
    }
    textReach96_=32.+20.*maxChars;
    std::stable_sort(entries_.begin(),entries_.end(),[](const Entry& a,const Entry& b){return a.y<b.y;});
}

// 相机和显示设置只决定候选区、查找表选择以及此帧实际提交的图示。
std::vector<PointMark> PointMarks::layout(const ChartBaseView& view,const DepthDisplaySettings& display,
                                          double dpi,const HazardSymbols& symbols,const SoundingFont* font) const
{
    profile::Timer frameTimer(profile::Points);
    if (!std::isfinite(view.centerX) || !std::isfinite(view.centerY) ||
        !(view.width>0 && view.height>0 && view.worldPixels>=1 && dpi>0 && view.scaleDenominator>0) ||
        !std::isfinite(view.width+view.height+view.worldPixels+dpi+view.scaleDenominator))
        throw std::invalid_argument("Invalid point portrayal viewport");
    if (font) {
        if (!font->atlas || font->atlas->width<=0 || font->atlas->height<=0 ||
            font->atlas->rgba.size()!=std::size_t(font->atlas->width)*font->atlas->height*4 ||
            !(font->dipFactor>0 && font->dipFactor<=16)) throw std::invalid_argument("Invalid sounding atlas");
        for (const auto& g:font->digits)
            if (g.width<=0 || g.height<=0 || g.left<0 || g.top<0 ||
                g.left>font->atlas->width-g.width || g.top>font->atlas->height-g.height)
                throw std::invalid_argument("Invalid sounding digit rectangle");
    }
    const double density=display.displayPixelsPerMm>0 ? display.displayPixelsPerMm : dpi/25.4;
    const double displayMm=display.displayWidthMm>0 ? display.displayWidthMm : view.width/density;
    const double reach=std::max(arcReachMm_*density+arcBorderPixels_,
        (display.textGroups.empty()?symbols.reach96():std::max(textReach96_,symbols.reach96()))*dpi/96.)+1;
    const double rx=(view.width*.5+reach)/view.worldPixels,ry=(view.height*.5+reach)/view.worldPixels;
    if (!std::isfinite(rx) || rx>std::numeric_limits<int>::max()) throw std::length_error("Unrepresentable point viewport");
    std::vector<PointMark> out;
    auto& cache=framePrograms();
    const auto commands=[&](const std::string& program)->const std::vector<PointCommand>& {
        const auto it=cache.find(program);
        if (it!=cache.end()) return it->second;
        return cache.emplace(program,parsePointCommands(program)).first->second;
    };
    auto it=std::lower_bound(entries_.begin(),entries_.end(),view.centerY-ry,[](const Entry& e,double y){return e.y<y;});
    for (;it!=entries_.end() && it->y<=view.centerY+ry;++it) {
        const auto& info=objects_[it->id];
        if (info.objectClass=="LIGHTS") continue; // 灯光专用过程同时决定同位扇区、灯芒与灯质文字。
        const double nx=std::remainder(it->x-view.centerX,1.),dy=it->y-view.centerY;
        if (std::abs(nx)>rx || !display.showsAnchorClass(info.objectClass)) continue;
        const auto table=it->primitive==2?LookupTable::Lines:it->primitive==3 ?
            (display.symbolizedBoundaries?LookupTable::Symbolized:LookupTable::Plain) :
            (display.simplifiedPoints?LookupTable::Simplified:LookupTable::Paper);
        const auto* rule=symbols.rules().find(info,table);
        if (!rule) continue;
        int category=rule->category;
        if (it->nameIndex>=0) {
            if (rule->instruction.find("CS(OBSTRN04)")==std::string::npos || display.textGroups.empty()) continue;
            const auto style=hazardStyle(namedHazards_[it->nameIndex],display);
            if (style.displayBase) category=0;

        }
        if (!periods_[it->id].allows(display.visibility)) continue;
        const auto scale=featureScale(display,info.objectClass,rule->category,rule->priority,category,it->scamin,
                                      view.scaleDenominator,compilationScale_,rule->instruction.rfind("AC(",0)==0);
        if (!scale) continue;
        for (double copy=std::ceil(-rx-nx);copy<=std::floor(rx-nx);++copy) {
            // SOUNDG 走 GetDoublePixFromLLROT：奇数尺寸时比其余 s52plib 图示多半个物理像素。
            const double halfX=view.width*.5,halfY=view.height*.5;
            const double dx=nx+copy+(it->depth ? (halfX-std::floor(halfX))/view.worldPixels : 0.);
            const double localY=dy+(it->depth ? (halfY-std::floor(halfY))/view.worldPixels : 0.);
            PointMark mark;
            mark.localX=float(dx); mark.localY=float(localY); mark.primitive=it->primitive;
            auto& object=mark.graphics;
            object.anchor=it->anchor;
            object.objectIndex=it->id; object.order=info.drawOrder(); object.priority=rule->priority;
            object.screenX=halfX+dx*view.worldPixels; object.screenY=halfY+localY*view.worldPixels;
            const auto append=[&](const std::string& name,double angle=0.) {
                if (it->primitive==3 && !symbols.fitsArea(name,dpi*scale,view,object.screenX,object.screenY,it->halfWidth,it->halfHeight)) return;
                symbols.appendSymbol(object.vertices,mark.localX,mark.localY,name,dpi*scale,angle);
            };
            const auto& groups=it->primitive==1?display.navigationTextGroups(info.objectClass):display.textGroups;
            const auto execute=[&](const PointCommand& cmd) {
                if (cmd.op=="CA") {
                    if (const auto arc=lights::parseArc(cmd.args))
                        lights::arc(mark,symbols,view,density,displayMm,it->scamin,*arc);
                }
                if (cmd.op=="SY" && !cmd.args.empty()) append(cmd.args[0],lookupSymbolAngle(info,cmd.args.size()>1 ? std::string_view(cmd.args[1]) : std::string_view{}));
                if ((cmd.op=="TX" || cmd.op=="TE") && !groups.empty()) {
                    auto label=pointText(cmd,info,display.text);
                    if (label && (groups.count(-1) || groups.count(label->group))) mark.labels.push_back(std::move(*label));
                }
            };
            if (it->nameIndex>=0) {
                for (const auto& cmd:commands(s52::obstructionName())) execute(cmd);
            } else if (it->depth) {
                mark.soundingDepth=it->depth;
                mark.soundingPosition=std::array<double,2>{it->x,it->y};
                for (const auto& n:soundingSymbolNames(*it->depth,display.safetyDepth,it->swept,it->unreliable,display.depthUnit)) {
                    if (n.size()==8 && n[6]>='0' && n[6]<='5' && n[7]>='0' && n[7]<='9') {
                        if (font) soundingDigit(mark,*font,n,symbols,view);
                    } else append(n);
                }
            } else {
                const auto& program=rule->instruction;
                if (program.find("CS(")==std::string::npos) {
                    for (const auto& cmd:commands(program)) execute(cmd);
                } else {
                    const auto resolved=s52::expandRuleSource(program,[&](std::string_view id) {
                        auto code=pointCondition(id,info,it->primitive,it->quality,it->floating);
                        if (!code) code=chartAreaProcedure(id,info,display,object.priority,it->primitive,it->quality);
                        return code.value_or("");
                    });
                    for (const auto& cmd:commands(resolved)) execute(cmd);
                }
            }
            if (!mark.labels.empty() || withinScreen(object.vertices,object.screenX,object.screenY,view) ||
                withinScreen(mark.soundingVertices,object.screenX,object.screenY,view)) out.push_back(std::move(mark));
        }
    }
    std::stable_sort(out.begin(),out.end(),[](const auto& a,const auto& b) {
        return std::make_tuple(a.graphics.priority,-a.primitive,a.graphics.order,a.graphics.objectIndex) <
               std::make_tuple(b.graphics.priority,-b.primitive,b.graphics.order,b.graphics.objectIndex);
    });
    return out;
}
}
