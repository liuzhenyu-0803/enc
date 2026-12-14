// 单个海图单元的绘制命令和二维包围盒索引，供 Qt 视口在三套配色之间复用。
#pragma once
#include "../src/senc_edge_priorities.h"

#include <enc/color_scheme.h>
#include <enc/depth_display.h>
#include <enc/gl/light_marks.h>
#include <enc/depth_portrayal.h>
#include <enc/qt/feature_hit.h>
#include <enc/qt/chart_pass.h>
#include <enc/qt/overlay_projection.h>
#include "nav_symbols.h"
#include "hazard_portrayal.h"
#include "lookup_engine.h"
#include "senc_lines.h"
#include <QPainterPath>
#include <limits>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

class QPainter;
namespace enc { struct DayChart; }

namespace enc::qt {

// 绘制指令由 SDK 持有，解码数据释放后仍可重绘。
class DayPortrayal {
public:
    // 编译与显示设置无关的几何和属性，以覆盖区域的经度为参照。
    DayPortrayal(const DayChart& chart, double longitude, OverlayProjection projection = OverlayProjection::Geographic,
                 std::shared_ptr<gl::LightRulesCache> lights = {});
    // 返回本单元确有几何的等深线中等于请求或紧邻其深侧的值。
    std::optional<double> effectiveSafetyContour(double requested, double deepContour = 30.) const;
    // 返回实际提交的候选图元数，含伸入视口的线宽、图案与日期线副本。
    std::size_t paint(QPainter& painter, const QPainterPath& coverage, const QRectF& viewport,
                      const DepthDisplaySettings& settings = {}, double displayScale = 0,
                      ColorScheme scheme = ColorScheme::Day,
                      const std::function<void(QPainter&)>& priorityThree = {}, bool basePainted = false,
                      ChartPass pass = ChartPass::All) const;
    // 逻辑屏幕坐标命中，掩膜及视口为世界坐标。按自上而下的绘制次序返回原始对象。
    std::vector<FeatureHit> hitTest(const QPointF& screen, const QTransform& projection,
                                    const QPainterPath& coverage, const QRectF& viewport,
                                    const DepthDisplaySettings& settings, double displayScale, double dpi,
                                    double ratio = 1., bool openGl = false, bool priorityThree = false) const;
    // 编译得到的独立面、线和点的数量。
    std::size_t itemCount() const { return items_.size(); }
    bool hasBoundaryMarks() const { return !boundaryItems_.empty(); }
    // 访问外缘航标制度字样和 GL 航道边线，遵守当前查找表、掩蔽边、日期线与 SCAMIN。
    void visitBoundaryEdges(const QTransform&,const QRectF& expandedScreen,const DepthDisplaySettings&,double scale,
                            bool gl, const std::function<void(const FeatureInfo&,const QPainterPath&,const QString*)>&) const;
    // 估算常驻绘图路径和索引占用，用于单元缓存的字节预算。
    std::size_t estimatedBytes() const;
    // 保存本单元内部 M_CSCL 的局部编图比例尺与地理范围。
    const auto& scaleOverrides() const { return scaleOverrides_; }

private:
    std::vector<std::size_t> boundaryItems_;
    // 独立几何片段的样式；缺测水深区有底色、图案和边线三部分。
    enum class Style { Water, Land, Coast, DashedCoast, RadarCoast, LowAccuracyCoast,
                       Contour, DashedContour, Sounding, Navigation, Hazard, Lookup };

    // 单段线或一个含内环的面。索引保留原始绘制顺序的下标。
    struct Item {
        QPainterPath path;
        QRectF bounds;
        Style style;
        double depth = std::numeric_limits<double>::quiet_NaN(); // 点深、等深值或水深区浅端
        double upper = std::numeric_limits<double>::quiet_NaN(); // 水深区深端
        int scaleMinimum = 0;
        bool swept = false, unreliable = false;
        bool depthAreaLine = false;
        int objectIndex = -1;
        int symbolIndex = -1;
        bool textOnly = false;
        int sencLine = -1; // 此项对应的、可按显示密度重新选点的原始空间边。
        int contourQuality = 0; // 原始 QUAPOS 决定线条是否可见。
        // 已编译的常规等深线保存其源数据，再交回无 Qt 规则计算当前图示。
        DepthContourStyle contourStyle(double requested, std::optional<double> selected) const;
    };

    // 两种显示模式共享几何，水深条件在航海员改变设置时求值。
    struct LookupMode {
        const LookupRule* rule = nullptr;
        QString commands;
        QString text,interleaved;
        int priority = 0, category = 2;
        bool depthDependent = false;
        bool hasAreaFill = false, hasDetails = false;
        double margin96 = 0, textMargin96 = 0;
    };
    struct CompiledLookup {
        int nameHazardIndex=-1; // 具名碍航物的注记沿用本体的类别提升及比例尺。
        QPointF anchor;
        std::optional<QPointF> patternAnchor;
        QPainterPath edges;
        struct SharedEdge { QPainterPath path, dash; int id; bool reversed; };
        std::vector<SharedEdge> sharedEdges;
        QPainterPath dashEdges;
        std::vector<int> sencEdges;
        bool hasDashEdges = false;
        LookupMode normal, alternate;
        int primitive = 0, quality = 0;
        bool separateBoundary = false;
    };
    void addLookups(const DayChart& chart, double longitude, OverlayProjection projection,
                    const std::optional<GeoPoint>& patternCenter);
    const LookupMode& lookupMode(const Item&, const DepthDisplaySettings&) const;
    // 灯质指令由当前宿主首次可见时的条件结果选择，图面、避让、点选使用同一行。
    const QString& currentText(const Item&,const LookupMode&) const;
    void prepareLightRules(const QRectF& viewport,const QTransform&,double ratio,double dpi,double scale,
                           const DepthDisplaySettings&,bool renderGlSymbols=false) const;
    // 候选筛选、绘制和点选共用同位灯组在本帧的实际尺寸。
    const NavSymbol& displayNavSymbol(const Item&,const DepthDisplaySettings&,bool gl,NavSymbol& result,
                                      const QTransform&,double dpi,double ratio) const;
    QString lookupCommands(const Item&, const LookupMode&, const DepthDisplaySettings&) const;
    void drawLookup(QPainter&, const Item&, const QTransform&, const QRectF&, const QPainterPath& visibleScreen,
                    const DepthDisplaySettings&, double dpi, ColorScheme, PaintPass pass,double symbolScale=1,const QString* selectedText=nullptr) const;
    // 同一视口内的面内标位供绘制与点选共用。
    QPointF lookupAnchor(const Item&, const QTransform&) const;

    // 内部节点引用左右子树，叶节点持有次序表中的一段连续图元。
    struct Node {
        QRectF bounds;
        std::size_t first = 0, count = 0;
        std::size_t left = 0, right = 0;
        int largestScaleMinimum = 0; // 子树中最大 SCAMIN，含不受限图元则为零。
    };
    // 单元解码后保留锚点、未掩蔽边和决定危险物图示的水深条件。
    struct CompiledHazard {
        // 只有含反向内部线段的边才另存 GL 虚线路径，原路径用于普通边界和定位质量符号。
        struct Edge {
            QPainterPath path;
            QPainterPath glDashPath;
            // 岸线已占用的内部边可与危险物反向共享，端点连接线分别判优。
            std::optional<QPainterPath> afterCoast;
            int id=0; bool reversed=false;
        };
        HazardRules rules;
        QPointF anchor;
        std::vector<Edge> edges;
        std::optional<QPointF> patternAnchor;
    };
    // 沿较长的轴将图元按中心的中位数划分，保存两维边界以便裁剪整个子树。
    std::size_t buildNode(std::size_t first, std::size_t count);
    // 同时纳入两轴相交的片段，水平线、垂直线与边界接触均算命中。
    void queryNode(std::size_t index, const QRectF& area, int copy, double displayScale,
                   std::vector<std::pair<std::size_t, int>>& result) const;
    // 绘制与点选共用空间索引、日期线副本、比例尺筛选和优先级。
    using Candidate = std::pair<std::size_t, int>;
    struct TextSelection {
        QString commands;
        std::set<int> groups;
    };
    using TextLayout = std::map<Candidate,TextSelection>;
    // 绘制和反向点选共用可见指令次序。宿主图层在 hostAt 前插入一次。
    struct PaintStep { Candidate id; PaintPass pass; };
    struct PaintOrder { std::vector<PaintStep> steps; std::size_t hostAt; };
    std::vector<Candidate> orderedLabels(const std::vector<Candidate>&, const DepthDisplaySettings&) const;
    PaintOrder paintOrder(const std::vector<Candidate>&, const std::vector<Candidate>& labels,
                          const DepthDisplaySettings&, std::optional<double> selected, bool gl, bool host) const;
    TextLayout placeLabels(const std::vector<Candidate>& candidates, const QTransform& projection,
                           const DepthDisplaySettings& settings, double dpi, double ratio) const;
    std::vector<Candidate> visibleItems(const QRectF& target, const QTransform& projection,
                                        const DepthDisplaySettings& settings, double displayScale, double dpi,
                                        double ratio, bool openGl, ChartPass pass = ChartPass::All) const;
    // 接边叠绘、海图图元及点选均使用同一显示优先级。
    int priorityOf(const Item&, const DepthDisplaySettings&, std::optional<double> selected) const;
    // 使用同一绘图命令处理视口和点选窗口；投影已包含本次日期线副本的位移。
    void drawItem(QPainter& painter, const Item& item, const QTransform& transform, const QRectF& screen,
                  const DepthDisplaySettings& settings, std::optional<double> selected, double dpi,
                  ColorScheme scheme, const QPainterPath& visibleScreen, const TextSelection* text = nullptr,
                  PaintPass pass = PaintPass::All, bool glHit = false,double symbolScale=1) const;
    // 编译可见航标及同位灯光、顶标的符号，再按显示优先级排列。
    void addNavigation(const DayChart& chart, double longitude, OverlayProjection projection);
    // 预编译危险物几何和水域关系；用户设置变化时只需重新选择样式。
    void addHazards(const DayChart& chart, double longitude, OverlayProjection projection,
                    const std::optional<GeoPoint>& patternCenter);
    // 以选中的符号外框、线与面边和当前条件下的 SCAMIN 精筛危险物候选。
    bool visibleHazard(const Item& item, int copy, const QTransform& projection, const QRectF& targetScreen,
                      const DepthDisplaySettings& settings, double displayScale, double dpi) const;
    // 在同一投影上叠画面、可见边和定长符号，供地图与点选共用。
    void drawHazard(QPainter& painter, const Item& item, const QTransform& transform, const QRectF& screen,
                   const DepthDisplaySettings& settings, double dpi, ColorScheme scheme, PaintPass pass, bool glHit,double symbolScale=1) const;
    // 沿单条低精度空间边绘制 LOWACC21 或同形的 LOWACC41。
    static void drawLowAccuracy(QPainter& painter, const QPainterPath& shape, QRectF screen,
                                double mm, ColorScheme scheme, ChartColor color);
    std::vector<Item> items_;
    std::unique_ptr<SencLines> sencLines_;
    std::vector<std::size_t> order_;
    std::vector<Node> nodes_;
    std::optional<std::size_t> geometryRoot_, soundingsRoot_, navigationRoot_, hazardRoot_, lookupRoot_;
    std::vector<double> contourLevels_;
    int compilationScale_ = 0;
    std::vector<FeaturePeriod> periods_;
    senc::EdgePriorityIndex edgePriorities_;
    std::shared_ptr<const senc::EdgePriorities> edgeOwners(const DepthDisplaySettings&) const;
    static QPainterPath visibleEdgePath(const QPainterPath&,unsigned mask,bool reverseDash=false);
    QPainterPath lookupEdges(const CompiledLookup&,const LookupMode&,const DepthDisplaySettings&,bool dash=false) const;
    double itemScale(const Item&, const DepthDisplaySettings&, double, std::optional<double>) const;
    std::vector<FeatureInfo> objects_;
    OverlayProjection projection_;
    std::unique_ptr<gl::LightMarks> lights_;
    std::vector<NavSymbol> navSymbols_;
    std::vector<CompiledHazard> hazards_;
    std::vector<CompiledLookup> lookups_;
    std::vector<std::pair<int,QPainterPath>> scaleOverrides_;
    double lookupReach96_ = 0;
    double navReach96_ = 0;
    double flareExtentHpgl_ = 0;
};

} // namespace enc::qt
