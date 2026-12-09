// 显示已发布图幅的真实接边、局部编图比例尺及过比例提示。
#pragma once
#include <enc/color_scheme.h>
#include <enc/qt/overlay_projection.h>
#include <QImage>
#include <QPainterPath>
#include <QTransform>
#include <vector>

class QPainter;
namespace enc { struct DayChart; }
namespace enc::qt {
class DayPortrayal;
using ScaleAreas = std::vector<std::pair<int,QPainterPath>>;
// 将 M_CSCL 的 CSCALE 及地理范围保存在已解码的单元中。
ScaleAreas compilationScaleAreas(const DayChart& chart, double longitude, OverlayProjection projection);

// mask 取本帧最终获得的面积，已对齐至视口的连续经度。
struct CoverageSource {
    int index, scale, usage;
    QPainterPath mask;
    const DayPortrayal* chart;
};

// 图幅归属改变时构建一次，平移、调色和实时缩放只做裁剪与重绘。
class CoveragePortrayal {
public:
    explicit CoveragePortrayal(const std::vector<CoverageSource>& sources);
    // 当前真实视口内可见的最详细编图比例尺，单图跨日期线时由调用方还原至同一副本。
    int finestScale(const QRectF& viewport) const;
    // 在本图优先级 3 绘制实际共有的用途边界及符合阈值的较粗区域。
    void draw(QPainter& painter, int index, const QTransform& transform, const QRectF& screen,
              double displayScale, int finest, double dpi, ColorScheme scheme) const;
    // 基本显示中的 NODTA 底和倍率指示。
    static void noData(QPainter& painter, const QRectF& screen, double dpi, ColorScheme scheme);
    static void indication(QPainter& painter, const QRectF& screen, double displayScale, int finest,
                           ColorScheme scheme);
    // 原版画布最后叠加的过比例浮雕，位置为不含工具栏的画布左上角。
    static void overzoom(QPainter& painter, QPoint origin, ColorScheme scheme);
    // 与软件对照共用同一份原版提示字形，窗口纹理由各宿主提交。
    static QImage overzoomImage(double screenDpi,ColorScheme scheme);
    // 实际共有的边，仅包含线段，点接触和裁切外框均无输出。
    const QPainterPath& boundary(int index) const;
private:
    struct Region { int cell, scale, usage; QPainterPath area, finerBoundary; };
    std::vector<Region> regions_;
    std::vector<std::pair<int,QPainterPath>> boundaries_;
};
}
