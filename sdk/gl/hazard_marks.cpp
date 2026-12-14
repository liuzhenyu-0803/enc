// 把危险物的条件规则转换为可提交到宿主 GL 的点符号和标深；点选复用相同三角形与透明纹素。
#include "frame_profile.h"
#include <enc/gl/hazard_marks.h>
#include "../src/senc_coordinates.h"
#include <enc/chart_palette.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace enc::gl {
namespace {
constexpr double pi = 3.14159265358979323846;

// 向既有图集提交真实源矩形的两个三角形，保留其四邻纹素参与线性过滤。
void quad(std::vector<Vertex>& target,float x,float y,double l,double t,double w,double h,
          const RasterSymbolBox& src,const SymbolAtlas& atlas)
{
    if (w <= 0 || h <= 0) return;
    const auto vertex = [&](bool right,bool bottom) -> Vertex {
        return {x,y,float(l+(right?w:0)),float(t+(bottom?h:0)),1,1,1,1,
                float(src.left+(right?src.width:0))/atlas.width,float(src.top+(bottom?src.height:0))/atlas.height};
    };
    const auto tl=vertex(false,false),tr=vertex(true,false),bl=vertex(false,true),br=vertex(true,true);
    // 上游 GL_TRIANGLE_STRIP 的共同对角为右上至左下，图集插值在相同的三角形内进行。
    target.insert(target.end(),{tl,tr,bl,bl,tr,br});
}

// 标深 HPGL 的 SW 实线带圆端，分解为三角形以支持宿主 OpenGL ES 的最小线宽。
void stroke(std::vector<Vertex>& target,float x,float y,double x1,double y1,double x2,double y2,
            double width,const std::array<std::uint8_t,3>& rgb)
{
    const double angle=std::atan2(y2-y1,x2-x1),r=width*.5;
    const auto vertex=[&](double px,double py)->Vertex {
        return {x,y,float(px),float(py),rgb[0]/255.f,rgb[1]/255.f,rgb[2]/255.f,1};
    };
    const double nx=-r*std::sin(angle), ny=r*std::cos(angle);
    const auto a=vertex(x1+nx,y1+ny),b=vertex(x2+nx,y2+ny),c=vertex(x2-nx,y2-ny),d=vertex(x1-nx,y1-ny);
    target.insert(target.end(),{a,b,c,a,c,d});
    for(int end=0;end<2;++end) {
        const double xx=end?x2:x1,yy=end?y2:y1,base=angle+(end?-.5:.5)*pi;
        const auto center=vertex(xx,yy);
        for (int i=0;i<8;++i) {
            const double first=base+i*pi/8.,last=base+(i+1)*pi/8.;
            target.insert(target.end(),{center,vertex(xx+r*std::cos(first),yy+r*std::sin(first)),
                                        vertex(xx+r*std::cos(last),yy+r*std::sin(last))});
        }
    }
}

// 双线性透明度与 GL_LINEAR 相同；RGBA8 上不可见的透明区域不能命中。
double coverage(const SymbolAtlas& atlas,double u,double v)
{
    if (atlas.width<=0 || atlas.height<=0 || atlas.rgba.size()!=std::size_t(atlas.width)*atlas.height*4) return 0;
    const double sx=u*atlas.width-.5,sy=v*atlas.height-.5;
    const int x=int(std::floor(sx)),y=int(std::floor(sy));
    const auto texel=[&](int p,int length) {
        if (!atlas.repeat) return std::clamp(p,0,length-1);
        const int wrapped=p%length;
        return wrapped<0 ? wrapped+length : wrapped;
    };
    const auto alpha=[&](int px,int py) {
        return atlas.rgba[(std::size_t(texel(py,atlas.height))*atlas.width+texel(px,atlas.width))*4+3];
    };
    const double fx=sx-x,fy=sy-y;
    return (1-fy)*((1-fx)*alpha(x,y)+fx*alpha(x+1,y))+fy*((1-fx)*alpha(x,y+1)+fx*alpha(x+1,y+1));
}

// 符号和实际绘出文字共用逐三角形重心与纹素覆盖判定。
bool ink(const std::vector<Vertex>& vertices,double x,double y,const SymbolAtlas& atlas)
{
    for (std::size_t i=0;i+2<vertices.size();i+=3) {
        const auto &a=vertices[i],&b=vertices[i+1],&c=vertices[i+2];
        const double bx=b.dx-a.dx,by=b.dy-a.dy,cx=c.dx-a.dx,cy=c.dy-a.dy,denom=bx*cy-by*cx;
        if (std::abs(denom)<1.e-12) continue;
        const double dx=x-a.dx,dy=y-a.dy,p=(dx*cy-dy*cx)/denom,q=(bx*dy-by*dx)/denom;
        if (p<0 || q<0 || p+q>1) continue;
        const double alpha=a.a+p*(b.a-a.a)+q*(c.a-a.a);
        const double texel=a.u<0 ? 255 : coverage(atlas,a.u+p*(b.u-a.u)+q*(c.u-a.u),a.v+p*(b.v-a.v)+q*(c.v-a.v));
        if (alpha*texel>=.5) return true;
    }
    return false;
}

// 符号锚点可以位于视口之外，只要有笔迹可能伸入，仍送交 GPU 裁剪。
bool intersects(const std::vector<Vertex>& vertices,double x,double y,const ChartBaseView& view)
{
    if (vertices.empty()) return false;
    float left=vertices.front().dx,right=left,top=vertices.front().dy,bottom=top;
    for (const auto& v:vertices) {
        left=std::min(left,v.dx); right=std::max(right,v.dx);
        top=std::min(top,v.dy); bottom=std::max(bottom,v.dy);
    }
    return x+right>0 && x+left<view.width && y+bottom>0 && y+top<view.height;
}

// 外部构建的 DayChart 也可从面外围或线段计算连续范围；解析器额外保留被掩蔽的线段范围。
std::optional<HazardExtent> extentOf(const UnderwaterHazard& item) {
    if (item.sourceExtent) return item.sourceExtent;
    std::optional<HazardExtent> extent;
    const auto add=[&](GeoPoint p) {
        p.lon=item.position.lon+std::remainder(p.lon-item.position.lon,360.);
        if (!extent) extent=HazardExtent{p.lon,p.lat,p.lon,p.lat};
        else {
            extent->west=std::min(extent->west,p.lon); extent->east=std::max(extent->east,p.lon);
            extent->south=std::min(extent->south,p.lat); extent->north=std::max(extent->north,p.lat);
        }
    };
    for(const auto& area:item.areas) for(auto p:area.outer) add(p);
    for(const auto& edge:item.edges) for(auto p:edge.points) add(p);
    return extent;
}
}

// 投影先保留双精度，直到每个锚点扣除当前相机中心后才写入 GPU 浮点坐标。
HazardMarks::HazardMarks(const DayChart& chart):compilationScale_(chart.compilationScale)
{
    const auto origin=senc::cellOrigin(chart);
    const double north=origin ? senc::northing(origin->lat) : 0;
    const auto add=[&](const UnderwaterHazard& item) {
        if (item.objectIndex<0 ||
            std::size_t(item.objectIndex)>=chart.objects.size() || !std::isfinite(item.position.lon) ||
            !std::isfinite(item.position.lat)) return;
        const double lat=std::clamp(item.position.lat,-85.05112877980659,85.05112877980659)*pi/180.;
        auto xy=origin ? senc::projectedPoint(item.position,*origin,north) :
            std::make_pair(item.position.lon,-std::asinh(std::tan(lat))/senc::radians);
        auto rules=prepareHazard(item);
        auto anchor=item.position;
        double halfWidth=0,halfHeight=0;
        if (rules.geometry!=HazardGeometry::Point) {
            auto e=extentOf(item);
            if (!e) return;
            const auto center=senc::hazardCenter(*e,rules.geometry);
            anchor=rules.geometry==HazardGeometry::Line ? senc::sourceHazardCenter(*e) : center;
            const double south=senc::northing(e->south)/(senc::radius*senc::radians);
            const double top=senc::northing(e->north)/(senc::radius*senc::radians);
            xy={center.lon,-senc::northing(center.lat)/(senc::radius*senc::radians)};
            halfWidth=(e->east-e->west)/720.; halfHeight=(top-south)/720.;
            if (origin) {
                // GetDoublePointPixSingle 仍以 float 米接收线面中心。
                xy=senc::projectedPoint(center,*origin,north);
            }
        }
        points_.push_back({.5+xy.first/360.,.5+xy.second/360.,halfWidth,halfHeight,anchor,
                           item.objectIndex,item.scaleMinimum,chart.objects[item.objectIndex].drawOrder(),std::move(rules),
                           FeaturePeriod::from(chart.objects[item.objectIndex])});
    };
    for (const auto& wreck:chart.wrecks) add(wreck);
    for (const auto& obstruction:chart.obstructions) add(obstruction);
    std::stable_sort(points_.begin(),points_.end(),[](const Point& a,const Point& b){return a.y<b.y;});
}

void HazardSymbols::appendSymbol(std::vector<Vertex>& output,float x,float y,const std::string& instruction,
                                double dpi,double rotation) const
{
    const auto name=instruction.substr(0,8);
    if (name.empty()) return;
    const double mm=dpi/25.4;
    const auto lines=strokes_.find(name);
    if (lines!=strokes_.end()) {
        const auto color=colorRgb(scheme(),name.compare(0,6,"SOUNDS")==0 ? ChartColor::SNDG2 : ChartColor::SNDG1);
        for (const auto& p:lines->second) stroke(output,x,y,p.x1*mm,p.y1*mm,p.x2*mm,p.y2*mm,p.width*mm,color);
        return;
    }
    const auto vector=vectors_.find(name);
    if (vector!=vectors_.end()) {
        const double angle=rotation*pi/180.,c=std::cos(angle)*mm,s=std::sin(angle)*mm;
        for (auto v:vector->second) {
            const double dx=c*v.dx-s*v.dy,dy=s*v.dx+c*v.dy;
            v.x=x; v.y=y; v.dx=float(dx); v.dy=float(dy);
            output.push_back(v);
        }
        return;
    }
    auto* glyph=find(name);
    if (!glyph) glyph=find("QUESMRK1");
    if (glyph->pivotX==std::numeric_limits<int>::min() || glyph->pivotY==std::numeric_limits<int>::min()) return;
    const auto box=rasterSymbolBox(glyph->source.width,glyph->source.height,glyph->pivotX,glyph->pivotY,dpi/96.);
    quad(output,x,y,box.left,box.top,box.width,box.height,glyph->source,atlas());
}

// RenderRasterSymbol 先截取整像素的图块四角，再由 IntersectIn 严格检查源面积范围。
bool HazardSymbols::fitsArea(const std::string& instruction,double dpi,const ChartBaseView& view,double screenX,double screenY,
                             double halfWidth,double halfHeight) const
{
    const auto name=instruction.substr(0,8);
    if (name.empty()) return false;
    if (vectors_.count(name) || strokes_.count(name)) return true;
    auto* bitmap=find(name);
    if (!bitmap) bitmap=find("QUESMRK1");
    if (bitmap->pivotX==std::numeric_limits<int>::min() || bitmap->pivotY==std::numeric_limits<int>::min()) return false;
    const auto box=rasterSymbolBox(bitmap->source.width,bitmap->source.height,bitmap->pivotX,bitmap->pivotY,dpi/96.);
    const double w=halfWidth*view.worldPixels,h=halfHeight*view.worldPixels;
    const double cx=screenX+std::fmod(view.width*.5,1.),cy=screenY+std::fmod(view.height*.5,1.);
    return rasterSymbolFitsArea(box,screenX,screenY,cx-w,cy-h,cx+w,cy+h);
}

std::vector<HazardMark> HazardMarks::layout(const ChartBaseView& view,const DepthDisplaySettings& settings,
                                          double dpi,const HazardSymbols& symbols,const WreckLabelImage* label) const
{
    profile::Timer frameTimer(profile::HazardMarks);
    if (!(view.width>0 && view.height>0 && view.worldPixels>0 && dpi>0 && view.scaleDenominator>0) ||
        !std::isfinite(view.width+view.height+view.worldPixels+dpi+view.scaleDenominator) ||
        !std::isfinite(view.centerX) || !std::isfinite(view.centerY))
        throw std::invalid_argument("Invalid hazard mark camera or DPI");
    if (label && (label->image.width<=0 || label->image.height<=0 ||
        (!label->texture && label->image.rgba.size()!=std::size_t(label->image.width)*label->image.height*4) ||
        !std::isfinite(label->left) || !std::isfinite(label->top)))
        throw std::invalid_argument("Invalid Wk glyph image");
    const double scale=dpi/96.;
    double reach=symbols.reach96_*scale+1;
    if (label) reach=std::max({reach,std::abs(label->left),std::abs(label->top),
                              std::abs(label->left+label->image.width),std::abs(label->top+label->image.height)});
    const double halfX=(view.width*.5+reach)/view.worldPixels,halfY=(view.height*.5+reach)/view.worldPixels;
    if (!std::isfinite(halfX) || halfX>std::numeric_limits<int>::max() || reach>std::numeric_limits<int>::max())
        throw std::length_error("Unrepresentable hazard viewport");
    auto it=std::lower_bound(points_.begin(),points_.end(),view.centerY-halfY,[](const Point& point,double y){return point.y<y;});
    std::vector<HazardMark> result;
    for (;it!=points_.end() && it->y<=view.centerY+halfY;++it) {
        const double nearest=std::remainder(it->x-view.centerX,1.);
        if (std::abs(nearest)>halfX) continue;
        const auto style=hazardStyle(it->rules,settings);
        if (!it->period.allows(settings.visibility)) continue;
        const auto objectScale=featureScale(settings,hazardObjectClass(it->rules.kind),style.ignoreScaleMinimum ? 0 : 2,
            4,style.displayBase ? 0 : 2,it->scamin,view.scaleDenominator,compilationScale_);
        if (!objectScale) continue;
        const double localY=it->y-view.centerY;
        for (double copy=std::ceil(-halfX-nearest);copy<=std::floor(halfX-nearest);++copy) {
            const double localX=nearest+copy;
            HazardMark mark;
            mark.anchor=it->anchor;
            mark.objectIndex=it->object; mark.priority=style.priority; mark.order=it->order;
            mark.primitive=it->rules.geometry==HazardGeometry::Area?3:it->rules.geometry==HazardGeometry::Line?2:1;
            mark.screenX=view.width*.5+localX*view.worldPixels;
            mark.screenY=view.height*.5+localY*view.worldPixels;
            const float x=float(localX),y=float(localY);
            const auto append=[&](const std::string& name) {
                if (mark.primitive==3 && !symbols.fitsArea(name,dpi*objectScale,view,mark.screenX,mark.screenY,it->halfWidth,it->halfHeight)) return;
                symbols.appendSymbol(mark.vertices,x,y,name,dpi*objectScale);
            };
            append(hazardSymbolName(style.glyph));
            if (style.showSafeClearance) append(hazardSymbolName(HazardGlyph::WRECKS07));
            const bool qualityBeforeDepth=it->rules.kind==HazardKind::Wreck && mark.primitive==3;
            if (qualityBeforeDepth && style.lowAccuracy) append(hazardSymbolName(style.qualityGlyph));
            if (style.showDepth && it->rules.depth)
                for (const auto& name:soundingSymbolNames(*it->rules.depth,settings.safetyDepth,it->rules.swept,it->rules.unreliable,settings.depthUnit)) append(name);
            if (!qualityBeforeDepth && style.lowAccuracy) append(hazardSymbolName(style.qualityGlyph));
            mark.wantsWreckLabel=style.showWreckLabel && (settings.textGroups.count(-1) || settings.textGroups.count(21));
            if (mark.wantsWreckLabel && label) {
                const auto& image=label->image;
                quad(mark.labelVertices,x,y,label->left,label->top,image.width,image.height,{0,0,image.width,image.height},image);
            }
            if (intersects(mark.vertices,mark.screenX,mark.screenY,view) ||
                intersects(mark.labelVertices,mark.screenX,mark.screenY,view)) result.push_back(std::move(mark));
        }
    }
    std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b) {
        return std::make_tuple(-a.primitive,a.priority,a.order,a.objectIndex)<std::make_tuple(-b.primitive,b.priority,b.order,b.objectIndex);
    });
    return result;
}

bool HazardMark::containsLabel(double px,double py,const WreckLabelImage& label) const
{
    if (!std::isfinite(px) || !std::isfinite(py) || labelVertices.empty()) return false;
    const auto texture=label.texture ? label.texture() : nullptr;
    return ink(labelVertices,px-screenX,py-screenY,texture ? *texture : label.image);
}

bool HazardMark::contains(double px,double py,const HazardSymbols& symbols,const WreckLabelImage* label) const
{
    if (!std::isfinite(px) || !std::isfinite(py)) return false;
    const double x=px-screenX,y=py-screenY;
    return (label && containsLabel(px,py,*label)) || ink(vertices,x,y,symbols.atlas());
}
}
