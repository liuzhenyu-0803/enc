// 桌面 S-52 查找表及解释器。载入后只读，可由多张单元共享。
#pragma once

#include <enc/color_scheme.h>
#include <enc/chart_text_settings.h>
#include <enc/feature_info.h>
#include <enc/lookup_rules.h>
#include <QImage>
#include <QPainterPath>
#include <QSet>
#include <QString>
#include <functional>
#include <memory>
#include <optional>

class QPainter;
namespace enc::qt {
struct GlLinePlacement;
namespace lookup { struct Graphic; }
using enc::LookupTable;
// 同一优先级的面填充须先于边线。软件绘制与命中探针可一次执行全部指令。
enum class PaintPass { All, AreaFill, Details, DetailsAndText, Ordered, Labels, PointSymbols };

// 类别按基本、标准、其他、航海员叠加排列，优先级越高越靠近观察者。
struct LookupRule {
    int rcid = 0, priority = 0, category = 2;
    QString instruction;
};

// 从用户提供的 chartsymbols.xml 与同目录三套图集读取，不依赖 GDAL 或外部进程。
class LookupEngine {
public:
    explicit LookupEngine(const QString& dataDirectory);
    ~LookupEngine();
    bool ready() const;
    QString error() const;
    // 先取指定表和对象类，再按属性匹配；诊断时可显式读取未知类图例。
    const enc::LookupRules* sourceRules() const;
    const LookupRule* find(const FeatureInfo& feature, LookupTable table, bool fallback = false) const;
    // 供带专用定位逻辑的灯光复用同一份毫米制矢量笔迹。
    const lookup::Graphic* symbolGraphic(const QString& name) const;
    // 从指定配色图集裁取原始 RGBA 像素，供使用同一资源的宿主图层上传。
    QImage symbolBitmap(const QString& name, ColorScheme scheme) const;
    // GL 使用整张配色图集，使子图四边的线性滤波与同版 OpenCPN 的纹理一致。
    const QImage& symbolAtlas(ColorScheme scheme) const;
    // 真实航标制度边界上的 A/B 字样可以伸出海图；两项均取自当前显示库的线图案。
    double boundaryMarkReach(double pixelsPerMm) const;
    void drawBoundaryMarks(QPainter&, const QPainterPath& edges, const QPainterPath& visibleSource,
                           const QRectF& screen, ColorScheme, double pixelsPerMm) const;
    // 沿所属覆盖外缘补画 LS 虚线的外半幅，保留每段真实起点的相位；也供 CPU 点选重放。
    void drawBoundaryDashes(QPainter&, const QString& command, const QPainterPath& edges,
                            const QPainterPath& owned, ColorScheme, double displayPixelsPerMm) const;
    // 计算 96 DPI 时锚点或几何向外延伸的最大笔迹，用于视口和命中初筛。
    double margin96(const QString& instructions, const FeatureInfo& feature) const;
    QRectF textBounds(const QString& instruction, const FeatureInfo&, QPointF anchor, double dpi,
                      double ratio, const QSet<int>& groups, ChartTextSettings settings = {}) const;
    void drawText(QPainter&, const QString& instructions, const FeatureInfo&, QPointF anchor, const QRectF& clip,
                  double dpi, ColorScheme scheme, const QSet<int>& groups, ChartTextSettings settings) const;
    // 以屏幕逻辑像素作画。可见边仅用于线指令，填充和图案仍使用完整面及其孔洞。
    void draw(QPainter& painter, const QString& instructions, const FeatureInfo& feature,
              const QPainterPath& screenPath, QPointF screenAnchor, const QRectF& screenClip,
              double dpi, ColorScheme scheme, const QSet<int>& textGroups,
              const QPainterPath* visibleEdges = nullptr, double displayPixelsPerMm = 0,
              std::optional<QPointF> patternOrigin = {}, const QPainterPath* glDashEdges = nullptr,
              PaintPass pass = PaintPass::All,const QPainterPath* glSimpleEdges=nullptr,
              const GlLinePlacement* placement=nullptr,double symbolScale=1,bool sourceArea=false,
              double arcWorldPixels=0,double arcDisplayMm=0) const;
private:
    const lookup::Graphic* displayGraphic(const QString& name, bool line) const;
    struct Data;
    std::unique_ptr<Data> data_;
};

// 进程内共享的默认库，首先查 ENC_S52_DATA_DIR。
const LookupEngine& lookupEngine();
// 以源绘制器的链表顺序展开条件过程；空条件才继续执行后续外层指令。
QString expandLookupInstructions(const QString& input, const std::function<QString(QString)>& resolve);
}
