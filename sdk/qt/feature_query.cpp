// 航标、线、面和测深的屏幕命中与绘图候选共用一个索引和显示次序。
#include "day_portrayal.h"
#include "depth_symbols.h"
#include "nav_parts.h"
#include "nav_flare.h"
#include "lookup_graphics.h"
#include "lookup_text.h"
#include "geo_path.h"
#include <enc/day_chart.h>
#include <enc/light_procedure.h>

#include <QImage>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <set>

namespace enc::qt {
namespace {

// 空心沉船仍可在地理锚点选中，前提是有非透明图集像素落在实际海图覆盖内。
bool bitmapInClip(const HazardBitmap& mark, QPointF anchor, double dpi, double ratio, const QPainterPath& clip)
{
    const auto target = hazardBitmapBounds(mark.bounds96,dpi,ratio).translated(anchor);
    if (target.isEmpty()) return false;
    QTransform toScreen;
    toScreen.translate(target.x(),target.y());
    toScreen.scale(target.width()/mark.image.width(),target.height()/mark.image.height());
    const auto local = toScreen.inverted().map(clip);
    if (local.contains(QRectF(mark.image.rect()))) return true;
    const auto pixels = local.boundingRect().toAlignedRect().intersected(mark.image.rect());
    for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
        for (int x = pixels.left(); x <= pixels.right(); ++x) {
            if (qAlpha(mark.image.pixel(x, y)) && local.intersects(QRectF(x, y, 1, 1)))
                return true;
        }
    }
    return false;
}

// 顶标或灯光可能偏离所属的海图位置。点击锚点仍可选择任何实际伸入可见覆盖的部分。
bool hasVisibleSymbol(const NavSymbol& symbol, const QPointF& anchor, double dpi,
                      const QPainterPath& visibleScreen, const std::set<int>* groups = nullptr,
                      double density = 0, double ratio = 1,double symbolScale=1)
{
    QTransform placement;
    placement.translate(anchor.x(), anchor.y());
    placement.scale(dpi / 96.0, dpi / 96.0);
    const auto localClip = placement.inverted().map(visibleScreen);
    const auto flare = lightFlareTexture(symbol, density*symbolScale, ColorScheme::Day);
    if (flare.active) {
        QTransform position;
        position.translate(anchor.x(),anchor.y());
        position.scale(1./ratio,1./ratio);
        if (position.inverted().map(visibleScreen).intersects(flare.ink)) return true;
    }
    if (!flare.active && localClip.contains(symbol.bounds))
        return true;
    for (const auto& part : symbol.parts) {
        const auto shape=part.textGroup || symbolScale==1 ? part.shape : QTransform::fromScale(symbolScale,symbolScale).map(part.shape);
        if (!(part.lightFlare && flare.active) && part.visible(groups) && localClip.intersects(shape))
            return true;
    }
    return false;
}

// 对可点击的实际轮廓应用最后的视口和接边裁剪，掩膜外的笔迹不能通过余量命中。
bool navHitInClip(const NavSymbol& symbol, const QPointF& anchor, const QPointF& screen, double dpi,
                  double radius, const QPainterPath& visibleScreen, const std::set<int>& groups, double density, double ratio,double symbolScale)
{
    const auto offset = screen - anchor;
    if (!hitNavSymbol(symbol, offset, dpi, radius, &groups,density,ratio,symbolScale))
        return false;
    // 标位本身代表同一位置上的所有可见符号，包含移到支架上方的顶标。
    if (QPointF::dotProduct(offset, offset) <= radius * radius)
        return hasVisibleSymbol(symbol, anchor, dpi, visibleScreen, &groups,density,ratio,symbolScale);
    QPainterPath probe;
    probe.addEllipse(screen, radius, radius);
    return hasVisibleSymbol(symbol, anchor, dpi, visibleScreen.intersected(probe), &groups,density,ratio,symbolScale);
}

// 仅有实际墨迹伸入可见区域时才接受点选。
bool containsInk(const QImage& image)
{
    for (int y = 0; y < image.height(); ++y) {
        const auto* pixels = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(pixels[x]) > 8) return true;
    }
    return false;
}

} // namespace

void DayPortrayal::addNavigation(const DayChart& chart, double longitude, OverlayProjection projection)
{
    const auto start = items_.size();
    for (std::size_t i=0; i<chart.navPoints.size(); ++i) {
        const auto& point=chart.navPoints[i];
        if (!std::isfinite(point.position.lon) || !std::isfinite(point.position.lat) ||
            point.objectIndex < 0 || static_cast<std::size_t>(point.objectIndex) >= objects_.size())
            continue;
        const auto& object = objects_[point.objectIndex];
        if (object.objectClass != "LIGHTS" && lookupEngine().ready()) continue;
        // 此处仅编译静态形状及可能的灯质外框；正文行号由当前视口的首次可见缓存决定。
        auto symbol = compileNavSymbol(object);
        if (!symbol.lightDescriptionCommand.isEmpty() && lookupEngine().find(object,LookupTable::Simplified)) {
            symbol.parts.erase(std::remove_if(symbol.parts.begin(),symbol.parts.end(),
                [](const auto& part){ return part.textGroup == 23; }),symbol.parts.end());
            // 灯质由独立 TX 绘制，视口索引只需保留此符号自身还可见的笔迹。
            symbol.bounds = {};
            for (const auto& part : symbol.parts)
                symbol.bounds = symbol.bounds.united(part.shape.boundingRect());
        }
        if (symbol.parts.empty())
            continue;
        const auto& box = symbol.bounds;
        flareExtentHpgl_ = std::max(flareExtentHpgl_, lightFlareHpglExtent(symbol));
        navReach96_ = std::max({navReach96_, std::abs(box.left()), std::abs(box.right()),
                                std::abs(box.top()), std::abs(box.bottom())});
        Item item;
        item.style = Style::Navigation;
        item.objectIndex = point.objectIndex;
        item.scaleMinimum = point.scaleMinimum;
        item.symbolIndex = static_cast<int>(navSymbols_.size());
        item.bounds = QRectF(geo::projectAnchor(point.position, longitude, projection), QSizeF(0, 0));
        navSymbols_.push_back(std::move(symbol));
        items_.push_back(std::move(item));
    }
    // 同优先级且同位时让灯光叠在基础标记上，其余航标保持源记录的相对顺序。
    std::stable_partition(items_.begin() + start, items_.end(), [this](const Item& item) {
        return objects_[item.objectIndex].objectClass != "LIGHTS";
    });
}

DepthContourStyle DayPortrayal::Item::contourStyle(double requested, std::optional<double> selected) const
{
    return depthContourStyle({depth, upper, depthAreaLine, style == Style::DashedContour, contourQuality}, requested, selected);
}

int DayPortrayal::priorityOf(const Item& item, const DepthDisplaySettings& settings, std::optional<double> selected) const
{
    if (item.style == Style::Lookup) return lookupMode(item,settings).priority;
    if (item.style == Style::Navigation) return navSymbols_[item.symbolIndex].priority;
    if (item.style == Style::Hazard) return hazardStyle(hazards_[item.symbolIndex].rules, settings).priority;
    if (item.style <= Style::Land) return DepthAreaStyle::priority;
    if (item.style == Style::Sounding) return 6;
    if (item.style == Style::Contour || item.style == Style::DashedContour)
        return item.contourStyle(settings.safetyContour, selected).priority();
    return 7;
}

// Qt 地理视图与球面墨卡托视图都先还原真正的地理范围，再走和原生图层相同的规则索引。
void DayPortrayal::prepareLightRules(const QRectF& viewport,const QTransform& transform,double ratio,double dpi,
                                     double scale,const DepthDisplaySettings& settings,bool renderGlSymbols) const
{
    if (!lights_ || !lookupEngine().ready()) return;
    const auto latitude=[this](double y) {
        constexpr double rad=0.01745329251994329577;
        return projection_==OverlayProjection::Geographic ? -y : -std::atan(std::sinh(y*rad))/rad;
    };
    const double worldPixels=std::hypot(transform.m11(),transform.m12())*360.*ratio;
    if (!(worldPixels>0)) return;
    const auto inverse=transform.inverted();
    const auto size=transform.mapRect(viewport).size()*ratio;
    const QPointF halfPixel(.5*std::fmod(std::round(size.width()),2.),.5*std::fmod(std::round(size.height()),2.));
    const auto& groups=settings.navigationTextGroups("LIGHTS");
    const bool descriptions=groups.count(-1) || groups.count(23);
    const double density=settings.displayPixelsPerMm>0?settings.displayPixelsPerMm:dpi*ratio/25.4;
    const double displayMm=settings.displayWidthMm>0?settings.displayWidthMm:worldPixels*viewport.width()/(360.*density);
    const auto measure=[&](const LightRule& rule,GeoPoint point,int,int scamin)->gl::LightDrawnBounds {
        std::optional<RasterSymbolBox> raster;
        if (rule.graphic.symbol && !rule.graphic.flare) {
            const auto* graphic=lookupEngine().symbolGraphic(QString::fromStdString(rule.graphic.name));
            if (graphic && !graphic->raster.isEmpty())
                raster=rasterSymbolBox(graphic->raster.width(),graphic->raster.height(),graphic->rasterPivot.x(),graphic->rasterPivot.y(),dpi*ratio/96.);
        }
        const auto graphic=gl::lightGraphicBounds(rule.graphic,raster ? &*raster : nullptr,worldPixels,scamin,density,displayMm);
        std::optional<gl::LightPixelBox> label;
        if (descriptions && rule.row>=0 && !rule.text.empty()) {
            const auto run=lookupTextImage(QString::fromStdString(rule.text),{10,5,3,2,2,rule.row},Qt::black,dpi,ratio,false);
            const auto& rect=run.collisionBounds;
            if (!rect.isEmpty()) label=gl::LightPixelBox{rect.left()*ratio,rect.top()*ratio,rect.right()*ratio,rect.bottom()*ratio};
        }
        if (!graphic && !label) return {};
        const auto anchor=transform.map(geo::projectAnchor(point,viewport.center().x(),projection_))*ratio-halfPixel;
        const auto geographic=[&](double dx,double dy) {
            const auto q=inverse.map(QPointF(std::trunc(anchor.x()+dx),std::trunc(anchor.y()+dy))/ratio);
            return GeoPoint{q.x(),latitude(q.y())};
        };
        const auto bounds=[&](const std::optional<gl::LightPixelBox>& box)->std::optional<HazardExtent>{
            if (!box) return {};
            const auto lower=geographic(box->left,box->bottom), upper=geographic(box->right,box->top);
            return HazardExtent{lower.lon,lower.lat,upper.lon,upper.lat};
        };
        return {bounds(graphic),bounds(label)};
    };
    lights_->prepareVisible(viewport.center().x(),viewport.width(),latitude(viewport.bottom()),latitude(viewport.top()),
                            worldPixels,scale,settings,*lookupEngine().sourceRules(),measure,renderGlSymbols);
}

double DayPortrayal::itemScale(const Item& item,const DepthDisplaySettings& settings,double denominator,
                               std::optional<double> selected) const
{
    const bool hasObject=item.objectIndex>=0 && std::size_t(item.objectIndex)<objects_.size();
    if (hasObject && !periods_[item.objectIndex].allows(settings.visibility)) return 0;
    const auto* object=hasObject ? &objects_[item.objectIndex] : nullptr;
    std::string_view kind=object ? std::string_view(object->objectClass) : std::string_view{};
    int tableCategory=0,category=0,priority=1,scamin=item.scaleMinimum;
    bool areaColor=false;
    if (item.style==Style::Lookup) {
        const auto& mode=lookupMode(item,settings);
        if (!mode.rule) return 0;
        tableCategory=category=mode.category;
        priority=mode.rule->priority;
        areaColor=mode.rule->instruction.startsWith("AC(");
        const auto named=lookups_[item.symbolIndex].nameHazardIndex;
        if (named>=0 && hazardStyle(hazards_[named].rules,settings).displayBase) category=0;
    } else if (item.style==Style::Hazard) {
        const auto& rules=hazards_[item.symbolIndex].rules;
        const auto style=hazardStyle(rules,settings);
        tableCategory=style.ignoreScaleMinimum ? 0 : 2;
        category=style.displayBase ? 0 : tableCategory;
        priority=4;
    } else if (item.style==Style::Navigation) {
        if (!object) return 0;
        const auto* rule=lookupEngine().find(*object,settings.simplifiedPoints ? LookupTable::Simplified : LookupTable::Paper);
        tableCategory=category=rule ? rule->category : 1;
        priority=rule ? rule->priority : 8;
    } else if (item.style==Style::Contour || item.style==Style::DashedContour) {
        const auto line=item.contourStyle(settings.safetyContour,selected);
        if (!line.visible) return 0;
        if (kind.empty()) kind=line.areaLine ? "DEPARE" : "DEPCNT";
        tableCategory=2; category=line.safety ? 0 : 2; priority=line.priority();
        if (line.safety) scamin=100000001;
    } else if (item.style==Style::Sounding) {
        kind="SOUNDG"; tableCategory=category=2; priority=6;
    } else if (item.style==Style::Water) {
        if (kind.empty()) kind="DEPARE";
    } else if (item.style==Style::Land) {
        if (kind.empty()) kind="LNDARE";
        areaColor=true;
    } else {
        if (kind.empty()) kind="COALNE";
        priority=7;
    }
    const auto factor=featureScale(settings,kind,tableCategory,priority,category,scamin,denominator,compilationScale_,areaColor);
    // 扇区在同位灯组内统一缩放，不能再用单个点符号的临界比例尺系数缩小。
    if (factor && item.style==Style::Navigation && lights_) {
        const auto* light=lights_->ruleForObject(item.objectIndex);
        if (light && !light->graphic.symbol) return 1.;
    }
    return factor;
}

std::vector<DayPortrayal::Candidate> DayPortrayal::visibleItems(const QRectF& target,
    const QTransform& projection, const DepthDisplaySettings& settings, double displayScale, double dpi, double ratio,
    bool openGl, ChartPass pass) const
{
    std::vector<Candidate> candidates;
    const auto query = [&](std::optional<std::size_t> root, double pixelMargin, double queryScale) {
        if (!root)
            return;
        const auto screen = projection.mapRect(target).adjusted(-pixelMargin, -pixelMargin, pixelMargin, pixelMargin);
        const auto visible = projection.inverted().mapRect(screen);
        const auto& bounds = nodes_[*root].bounds;
        const int firstCopy = static_cast<int>(std::ceil((visible.left() - bounds.right()) / geo::period));
        const int lastCopy = static_cast<int>(std::floor((visible.right() - bounds.left()) / geo::period));
        for (int copy = firstCopy; copy <= lastCopy; ++copy)
            queryNode(*root, visible.translated(-copy * geo::period, 0), copy, queryScale, candidates);
    };
    if (pass != ChartPass::Text) query(geometryRoot_, 4.0 * dpi / 25.4, 0);
    if (pass != ChartPass::Text && settings.showSoundings)
        query(soundingsRoot_, soundingMarginMm * dpi / 25.4, settings.visibility.useScamin ? displayScale : 0);
    const auto targetScreen = projection.mapRect(target).adjusted(-1, -1, 1, 1);
    const auto selected = effectiveSafetyContour(settings.safetyContour,settings.deepContour);
    // 分类、最小比例尺、条件提升与日期在空间树给出候选后一起判断。
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        return !itemScale(item,settings,displayScale,selected);
    }), candidates.end());
    // 先按最大笔迹范围搜索，再以当前安全设置下的危险物符号收紧边界。
    const auto firstHazard = candidates.size();
    double hazardReach = hazardMarginMm * dpi / 25.4;
    if (hazardRoot_ && (settings.textGroups.count(-1) || settings.textGroups.count(21))) {
        const auto box = wreckLabel(dpi,1,ColorScheme::Day,false).bounds;
        hazardReach = std::max({hazardReach,std::abs(box.left()),std::abs(box.right()),
                                std::abs(box.top()),std::abs(box.bottom())});
    }
    query(hazardRoot_, hazardReach + 1.0, 0);
    candidates.erase(std::remove_if(candidates.begin() + firstHazard, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if (!itemScale(item,settings,displayScale,selected))
            return true;
        return !visibleHazard(item, entry.second, projection, targetScreen, settings, displayScale, dpi);
    }), candidates.end());
    const auto navStart = candidates.size();
    const double density=settings.displayPixelsPerMm > 0 ? settings.displayPixelsPerMm : dpi*ratio/25.4;
    const double flareDensity = openGl ? density : 0.;
    const double navReach = navReach96_ * std::max(dpi,flareDensity*25.4/ratio) / 96.0;
    // 同位重叠扇区的半径可能超过单灯静态轮廓，预筛时也纳入最外层弧。
    const double arcReach=lights_ ? std::max(32.,lights_->maxArcRadiusMm()+5.)*density/ratio : 0.;
    query(navigationRoot_, std::max({navReach,arcReach,lightFlarePixelExtent(flareExtentHpgl_,flareDensity)/ratio})+2.,0);
    // 搜索半径由最长名称决定，再用每个符号的实际屏幕范围剔除短名称的远处锚点。
    candidates.erase(std::remove_if(candidates.begin() + navStart, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if (!itemScale(item,settings,displayScale,selected)) return true;
        if (lights_ && lookupEngine().ready() && objects_[item.objectIndex].objectClass=="LIGHTS" && !lights_->ruleForObject(item.objectIndex))
            return true;
        const auto anchor = projection.map(item.bounds.topLeft() + QPointF(entry.second * geo::period, 0));
        // 标位已在窗口内时直接保留，避免预筛和绘制各构建一次灯弧。
        if (targetScreen.contains(anchor)) return false;
        NavSymbol rotated;
        const auto& symbol=displayNavSymbol(item,settings,openGl,rotated,projection,dpi,ratio);
        auto bounds = QTransform::fromScale(dpi / 96., dpi / 96.).mapRect(symbol.bounds);
        const auto flare = lightFlareTexture(symbol,flareDensity,ColorScheme::Day);
        if (flare.active) bounds = bounds.united(QTransform::fromScale(1./ratio,1./ratio).mapRect(flare.ink.boundingRect()));
        bounds.translate(anchor);
        return !targetScreen.intersects(bounds);
    }), candidates.end());
    const auto lookupStart = candidates.size();
    const double lookupDpi=std::max(dpi,settings.displayPixelsPerMm*25.4/ratio);
    query(lookupRoot_, lookupReach96_ * lookupDpi / 96. + 2, 0);
    candidates.erase(std::remove_if(candidates.begin() + lookupStart, candidates.end(), [&](const Candidate& entry) {
        const auto& item = items_[entry.first];
        if ((pass == ChartPass::Text && !item.textOnly) || (pass == ChartPass::Graphics && item.textOnly)) return true;
        const auto& mode = lookupMode(item, settings);
        if (item.textOnly && lookups_[item.symbolIndex].primitive == 1 &&
            !settings.showsPointText(objects_[item.objectIndex].objectClass)) return true;
        const bool empty = item.textOnly ? currentText(item,mode).isEmpty() || settings.textGroups.empty() : mode.commands.isEmpty();
        if (empty || !itemScale(item,settings,displayScale,selected)) return true;
        const auto bounds = projection.mapRect(item.bounds.translated(entry.second * geo::period, 0));
        const double margin = (item.textOnly ? mode.textMargin96 : mode.margin96) * lookupDpi / 96. + 1.;
        return !bounds.adjusted(-margin, -margin, margin, margin).intersects(targetScreen);
    }), candidates.end());
    // OpenCPN 将 SENC 要素追加到同优先级、同几何类的规则链，同位灯与系泊浮标也遵循源顺序。
    std::sort(candidates.begin(), candidates.end(), [&](const Candidate& a, const Candidate& b) {
        const int left = priorityOf(items_[a.first],settings,selected), right = priorityOf(items_[b.first],settings,selected);
        if (left != right) return left < right;
        const auto rank = [&](const Candidate& c) {
            const auto& item=items_[c.first];
            const auto source=item.objectIndex>=0 ? objects_[item.objectIndex].drawOrder() : std::int64_t{-1};
            const auto primitive=item.style==Style::Lookup ? lookups_[item.symbolIndex].primitive :
                item.style==Style::Hazard ? (hazards_[item.symbolIndex].rules.geometry==HazardGeometry::Area ? 3 :
                    hazards_[item.symbolIndex].rules.geometry==HazardGeometry::Line ? 2 : 1) :
                item.style<=Style::Land ? 3 : item.style==Style::Navigation || item.style==Style::Sounding ? 1 : 2;
            return std::make_tuple(openGl ? 0 : -primitive,source,c);
        };
        return rank(a)<rank(b);
    });
    return candidates;
}

std::vector<FeatureHit> DayPortrayal::hitTest(const QPointF& screen, const QTransform& projection,
    const QPainterPath& coverage, const QRectF& viewport, const DepthDisplaySettings& requested,
    double displayScale, double dpi, double ratio, bool openGl, bool priorityThree) const
{
    bool invertible = false;
    const auto inverse = projection.inverted(&invertible);
    auto settings=requested;
    if (settings.displayWidthMm<=0 && ratio>0 && dpi>0) {
        const double density=settings.displayPixelsPerMm>0 ? settings.displayPixelsPerMm : dpi*ratio/25.4;
        settings.displayWidthMm=projection.mapRect(viewport).width()*ratio/density;
    }
    const auto world = inverse.map(screen);
    const bool inCoverage = coverage.contains(world);
    if (!invertible || !viewport.contains(world) || dpi <= 0 ||
        !std::isfinite(ratio) || ratio <= 0 || ratio > 16)
        return {};
    // 窄线、数字和符号留三个逻辑像素的点击余量，面内查询始终取点击点本身。
    constexpr int radius = 3;
    const QRect pickBox(QPoint(static_cast<int>(std::floor(screen.x())) - radius,
                               static_cast<int>(std::floor(screen.y())) - radius),
                        QSize(2 * radius + 1, 2 * radius + 1));
    prepareLightRules(viewport,projection,ratio,dpi,displayScale,settings);
    const auto candidates = visibleItems(inverse.mapRect(QRectF(pickBox)), projection, settings, displayScale, dpi,ratio,openGl);
    TextLayout labels;
    if (settings.declutterText && !settings.textGroups.empty()) {
        const auto all = visibleItems(viewport.intersected(coverage.boundingRect()),projection,settings,displayScale,dpi,ratio,openGl);
        labels = placeLabels(orderedLabels(all,settings),projection,settings,dpi,ratio);
    }
    QPainterPath viewBox;
    viewBox.addRect(viewport);
    const auto visibleScreen = projection.map(coverage.intersected(viewBox));
    const auto selected = effectiveSafetyContour(settings.safetyContour,settings.deepContour);
    QImage ink((QSizeF(pickBox.size())*ratio).toSize(),QImage::Format_ARGB32_Premultiplied);
    ink.setDevicePixelRatio(ratio);
    ink.setDotsPerMeterX(qRound(dpi / .0254));
    ink.setDotsPerMeterY(qRound(dpi / .0254));
    std::vector<FeatureHit> hits;
    std::set<int> returned;
    const auto ordered = openGl ? orderedLabels(candidates,settings) : std::vector<Candidate>{};
    const auto order = paintOrder(candidates,ordered,settings,selected,openGl,priorityThree);
    for (auto it = order.steps.rbegin(); it != order.steps.rend(); ++it) {
        const auto& item = items_[it->id.first];
        const auto entry = labels.find(it->pass==PaintPass::Ordered ? Candidate{it->id.first+1,it->id.second} : it->id);
        const auto* text = entry == labels.end() ? nullptr : &entry->second;
        if (item.objectIndex < 0 || static_cast<std::size_t>(item.objectIndex) >= objects_.size() ||
            returned.count(item.objectIndex))
            continue;
        const double offset = it->id.second * geo::period;
        if (item.style == Style::Sounding) {
            if (!coverage.contains(item.bounds.topLeft()+QPointF(offset,0))) continue;
        } else if (!inCoverage) continue;
        auto placement = item.style == Style::Sounding ? soundingTransform(projection,viewport,ratio) : projection;
        placement.translate(offset, 0);
        const auto symbolScale=settings.visibility.zoomModifier>0 ? itemScale(item,settings,displayScale,selected) : 1.;
        bool matched = false;
        if (item.style <= Style::Land) {
            matched = item.path.contains(world - QPointF(offset, 0));
        } else if (item.style == Style::Navigation && it->pass != PaintPass::Labels) {
            static const std::set<int> noText;
            const auto& allowed = text ? text->groups : settings.navigationTextGroups(objects_[item.objectIndex].objectClass);
            NavSymbol rotated;
            matched = navHitInClip(displayNavSymbol(item,settings,openGl,rotated,placement,dpi,ratio), placement.map(item.bounds.topLeft()),
                                   screen, dpi, radius, visibleScreen,
                                   it->pass == PaintPass::Details ? noText : allowed,
                                   openGl ? (settings.displayPixelsPerMm > 0 ? settings.displayPixelsPerMm : dpi*ratio/25.4) : 0.,ratio,symbolScale);
        } else {
            // 空心点符号及面中央的符号可在标位点选，但须确有笔迹伸入有效覆盖。
            const bool marks = it->pass == PaintPass::All || it->pass == PaintPass::Details || it->pass == PaintPass::DetailsAndText || it->pass==PaintPass::Ordered;
            if (marks && item.style == Style::Hazard) {
                const auto& hazard = hazards_[item.symbolIndex];
                const auto anchor = placement.map(hazard.anchor);
                const auto offsetFromAnchor = screen - anchor;
                if (QPointF::dotProduct(offsetFromAnchor, offsetFromAnchor) <= radius * radius) {
                    const auto style = hazardStyle(hazard.rules, settings);
                    if (const auto* bitmap = hazardBitmap(style.glyph, ColorScheme::Day))
                        matched = bitmapInClip(*bitmap, anchor, dpi*symbolScale, ratio, visibleScreen);
                }
            }
            // 重放同一绘制命令到点击小窗，得到虚线间隙、实际字形、定位质量图案和裁剪后的墨迹。
            if (marks && item.style == Style::Lookup && !item.textOnly) {
                const auto& mode = lookupMode(item, settings);
                const auto anchor = lookupAnchor(item, placement);
                const auto delta = anchor - screen;
                if (QPointF::dotProduct(delta, delta) <= radius * radius && mode.commands.contains("SY(")) {
                    // 只重放 SY，避免把标位周围不相干的边线或填色当成符号墨迹。
                    const int reach = int(std::ceil(mode.margin96 * dpi / 96.));
                    const auto box = pickBox.adjusted(-reach,-reach,reach,reach)
                                       .intersected(visibleScreen.boundingRect().toAlignedRect());
                    QImage mark(box.size(), QImage::Format_ARGB32_Premultiplied);
                    if (!mark.isNull()) {
                        mark.fill(Qt::transparent);
                        QPainter painter(&mark);
                        painter.translate(-box.topLeft());
                        painter.setClipPath(visibleScreen);
                        drawLookup(painter,item,placement,box,visibleScreen,settings,dpi,ColorScheme::Day,
                                   PaintPass::PointSymbols,symbolScale);
                        painter.end();
                        matched = containsInk(mark);
                    }
                }
            }
            if (!matched) {
                ink.fill(Qt::transparent);
                QPainter painter(&ink);
                painter.translate(-pickBox.topLeft());
                if (item.style == Style::Sounding) painter.setClipRect(projection.mapRect(viewport));
                else painter.setClipPath(visibleScreen);
                drawItem(painter,item,placement,pickBox,settings,selected,dpi,ColorScheme::Day,visibleScreen,text,it->pass,openGl,symbolScale);
                painter.end();
                matched = containsInk(ink);
            }
        }
        if (matched) {
            FeatureHit hit;
            hit.feature = objects_[item.objectIndex];
            if (item.style == Style::Sounding)
                hit.soundingDepth = item.depth;
            returned.insert(item.objectIndex);
            hits.push_back(std::move(hit));
        }
    }
    return hits;
}

} // namespace enc::qt
