// 桌面 S-52 查找表及解释器。载入后只读，可由多张单元共享。
#pragma once

#include <enc/color_scheme.h>
#include <enc/feature_info.h>
#include <QImage>
#include <QPainterPath>
#include <QSet>
#include <QString>
#include <functional>
#include <memory>

class QPainter;
namespace enc::qt {
namespace lookup { struct Graphic; }
enum class LookupTable { Simplified, Paper, Lines, Plain, Symbolized };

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
    // 先取指定表和对象类，再按编码属性优先次序匹配；可禁用未知类通配回退。
    const LookupRule* find(const FeatureInfo& feature, LookupTable table, bool fallback = true) const;
    // 校验 ENC 内编码的绘制指令，仅允许已知样式及资源，无递归条件过程。
    bool acceptsEncodedInstructions(const QString& instructions) const;
    // 供带专用定位逻辑的灯光复用同一份毫米制矢量笔迹。
    const lookup::Graphic* symbolGraphic(const QString& name) const;
    // 从指定配色图集裁取原始 RGBA 像素，供使用同一资源的宿主图层上传。
    QImage symbolBitmap(const QString& name, ColorScheme scheme) const;
    // 计算 96 DPI 时锚点或几何向外延伸的最大笔迹，用于视口和命中初筛。
    double margin96(const QString& instructions, const FeatureInfo& feature) const;
    // 以屏幕逻辑像素作画。可见边仅用于线指令，填充和图案仍使用完整面及其孔洞。
    void draw(QPainter& painter, const QString& instructions, const FeatureInfo& feature,
              const QPainterPath& screenPath, QPointF screenAnchor, const QRectF& screenClip,
              double dpi, ColorScheme scheme, const QSet<int>& textGroups,
              const QPainterPath* visibleEdges = nullptr) const;
private:
    const lookup::Graphic* displayGraphic(const QString& name, bool line) const;
    struct Data;
    std::unique_ptr<Data> data_;
};

// 进程内共享的默认库，首先查 ENC_S52_DATA_DIR。
const LookupEngine& lookupEngine();
// 按源次序展开条件过程，其前后的独立指令仍保留原位。
QString expandLookupInstructions(const QString& input, const std::function<QString(QString)>& resolve);
}
