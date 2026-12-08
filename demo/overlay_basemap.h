// PC 验收用的独立底图，从已知经纬度计算宿主控制点、经纬网与相机的比例尺。
#pragma once

#include <enc/catalog.h>
#include <enc/qt/chart_overlay.h>
#include <QColor>
#include <vector>

// 宿主持有投影与对照点，海图 SDK 从 S-57 文件独立生成对应几何。
class OverlayBasemap {
public:
    // 不同验收场景使用自己的地理控制点。
    enum class Marks { Chart, Quilt, Wreck };
    // 单幅场景标记地物，多幅场景标记港图接缝两侧及北部沿岸图。
    OverlayBasemap(enc::qt::OverlayProjection projection, enc::GeoPoint anchor, Marks marks = Marks::Chart);
    // 经度绕地球一周对应的世界宽度。
    double period() const;
    // 限制相机纬度并将中心移回主世界，在日期线两侧保持可拖动。
    QPointF boundedCenter(const QPointF& world) const;
    // 返回各参考场景预设的初始相机位置。
    QPointF initialCenter() const { return initialCenter_; }
    // 按控件有效面积给控制点留边，在空间足够时采用场景的参考比例尺。
    double initialZoom(const QRectF& plot, double scaleDenominator, int dpi) const;
    // 返回给定纬度处每世界单位对应的实地长度，以逻辑像素表示。
    double scaleAt(double worldY, int dpi) const;
    // 在海图之前绘制底色、标位和经纬网，四周留出不被海图覆盖的刻度。
    void paint(QPainter& painter, const QRectF& canvas, const enc::qt::OverlayFrame& frame) const;

private:
    // 一个已经投影的独立地理标位，以及与图例对应的颜色。
    struct Control {
        QPointF world;
        QColor color;
    };
    // 将地理坐标投影到当前宿主的世界坐标。
    QPointF worldPoint(double lon, double lat) const;
    // 与投影配套的反算，支持以真实经纬度标注网格。
    double latitude(double worldY) const;
    double longitude(double worldX) const;
    enc::qt::OverlayProjection projection_;
    bool fitControls_;
    std::vector<Control> controls_;
    QRectF controlsBounds_;
    QPointF initialCenter_;
};
