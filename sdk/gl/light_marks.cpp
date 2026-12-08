// SPDX-License-Identifier: GPL-2.0-or-later
// 依据固定版 LIGHTS06 选择普通灯芒、特殊点符号、全周灯圈或扇区灯弧，再按源次序生成灯质。
#include "light_parts.h"
#include "frame_profile.h"
#include "../src/senc_coordinates.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace enc::gl {
namespace {
// 选择上游实际编码的单色与白红、白绿双色。短程灯及扇区的黄色集合在原程序中不同。
const char* colorName(const std::vector<int>& colors,bool sector)
{
    const auto has=[&](int key){return std::find(colors.begin(),colors.end(),key)!=colors.end();};
    if (colors.size()==1) {
        if(has(3)) return "LITRD";
        if(has(4)) return "LITGN";
        if(has(1) || has(6) || has(sector?11:9)) return "LITYW";
    }
    if (colors.size()==2 && has(1)) {
        if (has(3)) return "LITRD";
        if (has(4)) return "LITGN";
    }
    return "CHMGD";
}
// 真实灯芒纹理从定位点延伸到完整 POT 边界，保留末端半个纹素的环绕采样。
void texturedFlare(PointMark& mark,std::shared_ptr<const SymbolAtlas> image)
{
    if (!image) return;
    const auto vertex=[&](float u,float v)->Vertex {
        return {mark.localX,mark.localY,u*image->width,v*image->height,1,1,1,1,u,v};
    };
    const auto a=vertex(0,0),b=vertex(1,0),c=vertex(0,1),d=vertex(1,1);
    mark.graphics.vertices.insert(mark.graphics.vertices.end(),{a,b,c,c,b,d});
    mark.graphicsAtlas=std::move(image);
}
// 图形优先分支照 LIGHTS06，配置中的点类型仅通过查找表选择。
void populate(PointMark& mark,const FeatureInfo& info,int scamin,const ChartBaseView& view,
              const HazardSymbols& symbols,double dpi,double density,double displayMm)
{
    const auto cat=lights::codes(info,"CATLIT"), colors=lights::codes(info,"COLOUR");
    const auto has=[&](int code){return std::find(cat.begin(),cat.end(),code)!=cat.end();};
    const auto symbol=[&](const char* name){symbols.appendSymbol(mark.graphics.vertices,mark.localX,mark.localY,name,dpi);};
    if (has(8) || has(11)) {symbol("LIGHTS82");return;}
    if (has(9)) {symbol("LIGHTS81");return;}
    const auto first=lights::number(info,"SECTR1"),last=lights::number(info,"SECTR2");
    const double range=lights::number(info,"VALNMR").value_or(9.);
    const bool sectors=first && last;
    double sweep=sectors?*last-*first:0;
    if (sweep<0) sweep+=360.;
    const bool partial=sectors && sweep>=1 && sweep<360;
    const std::string_view color=colorName(colors,partial);
    if (!sectors) {
        // 此标签中 orientstr 的填充被注释，定向与原代码八进制 016 类别均回退问号。
        if(has(1) || has(14)) {symbol("QUESMRK1");return;}
        if(range<10.) {
            const char* name=color=="LITRD"?"LIGHTS11":color=="LITGN"?"LIGHTS12":color=="LITYW"?"LIGHTS13":"LITDEF11";
            texturedFlare(mark,lights::flare(symbols,name,density,135.));
            return;
        }
    }
    double radius=range<=0?20.:range<15?10.:range<30?15.:20.;
    const auto vis=lights::codes(info,"LITVIS");
    const bool faint=partial && std::any_of(vis.begin(),vis.end(),[](int n){return n==3 || n==7 || n==8;});
    if (!partial) {
        if (range<7) radius=3;
        if (color=="LITRD") radius+=1;
        if (color=="LITYW") radius+=2;
        if (color=="CHMGD") radius+=colors.empty() || (colors.size()==1 && colors[0]==12)?3:5;
    }
    lights::arc(mark,symbols,view,density,displayMm,scamin,partial?std::fmod(*first+180,360.):0.,partial?sweep:360.,
                radius,partial?25.:0.,faint?"CHBRN":color.data(),faint);
}
}

LightMarks::LightMarks(const DayChart& chart)
{
    const auto origin=senc::cellOrigin(chart);
    const double north=origin?senc::northing(origin->lat):0;
    for (const auto& nav:chart.navPoints) {
        if(nav.objectIndex<0 || std::size_t(nav.objectIndex)>=chart.objects.size()) continue;
        const auto& info=chart.objects[nav.objectIndex];
        if(info.objectClass!="LIGHTS") continue;
        const auto xy=origin?senc::projectedPoint(nav.position,*origin,north):
            std::make_pair(nav.position.lon,-senc::northing(nav.position.lat)/(senc::radius*senc::radians));
        if (!std::isfinite(xy.first+xy.second)) continue;
        auto desc=lights::description(info);
        maxTextWidth96_=std::max(maxTextWidth96_,double(desc.size())*20.);
        lights_.push_back({info,nav.objectIndex,nav.scaleMinimum,0,.5+xy.first/360.,.5+xy.second/360.,std::move(desc)});
    }
    // 同一位置连续的扇区共用第一条灯质基线，下一个不同描述使用下一行；同描述不叠印。
    std::stable_sort(lights_.begin(),lights_.end(),[](const Light& a,const Light& b){return a.info.drawOrder()<b.info.drawOrder();});
    for (std::size_t i=1;i<lights_.size();++i) {
        auto& current=lights_[i]; const auto& prev=lights_[i-1];
        if (prev.x==current.x && prev.y==current.y) current.row=current.description==prev.description?-1:1;
    }
    std::stable_sort(lights_.begin(),lights_.end(),[](const Light& a,const Light& b){return a.y<b.y;});
}
std::vector<PointMark> LightMarks::layout(const ChartBaseView& view,const DepthDisplaySettings& settings,
                                         double dpi,const HazardSymbols& symbols) const
{
    profile::Timer lightTimer(profile::Lights);
    if(!(dpi>0 && view.width>0 && view.height>0 && view.worldPixels>=1 && view.scaleDenominator>0) ||
       !std::isfinite(view.centerX+view.centerY+view.width+view.height+view.worldPixels+view.scaleDenominator+dpi))
        throw std::invalid_argument("Invalid light camera");
    const double density=settings.displayPixelsPerMm>0?settings.displayPixelsPerMm:dpi/25.4;
    const double displayMm=settings.displayWidthMm>0?settings.displayWidthMm:view.width/density;
    // 密度较大时，原版灯芒缓冲的远边可以明显超出灯芒笔画。
    const double reach=std::max({512.*std::pow(density/10.,2),32.*density,maxTextWidth96_*dpi/96.});
    const double rx=(view.width*.5+reach)/view.worldPixels,ry=(view.height*.5+reach)/view.worldPixels;
    const auto table=settings.simplifiedPoints?LookupTable::Simplified:LookupTable::Paper;
    const auto& groups=settings.navigationTextGroups("LIGHTS");
    std::vector<PointMark> out;
    auto it=std::lower_bound(lights_.begin(),lights_.end(),view.centerY-ry,[](const Light& light,double y){return light.y<y;});
    for(;it!=lights_.end() && it->y<=view.centerY+ry;++it) {
        const auto* rule=symbols.rules().find(it->info,table);
        if(!rule || rule->category>settings.displayCategory || (rule->category && it->scamin>0 && view.scaleDenominator>it->scamin)) continue;
        const double nx=std::remainder(it->x-view.centerX,1.),dy=it->y-view.centerY;
        for(double copy=std::ceil(-rx-nx);copy<=std::floor(rx-nx);++copy) {
            PointMark mark;
            mark.localX=float(nx+copy); mark.localY=float(dy);
            auto& obj=mark.graphics;
            obj.objectIndex=it->index;obj.order=it->info.drawOrder();obj.priority=rule->priority;
            obj.screenX=view.width*.5+(nx+copy)*view.worldPixels;obj.screenY=view.height*.5+dy*view.worldPixels;
            populate(mark,it->info,it->scamin,view,symbols,dpi,density,displayMm);
            if (it->row>=0 && !it->description.empty() && (groups.count(-1) || groups.count(23)))
                mark.labels.push_back({it->description,"CHBLK",10,5,3,2,2,it->row,23});
            if (!obj.vertices.empty() || !mark.labels.empty()) out.push_back(std::move(mark));
        }
    }
    return out;
}
}
