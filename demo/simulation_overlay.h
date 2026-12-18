// 模拟航行的透明标绘层，跟随原生海图相机，不接管地图手势。
#pragma once

#include <enc/navigation.h>
#include <enc/route_check.h>
#include <QPainterPath>
#include <QPolygonF>
#include <QTransform>
#include <QWidget>
#include <memory>
#include <optional>
#include <vector>

namespace enc::qt { class MapView; }

// 计划航线与已走航迹共用同一条展开日期线的墨卡托路径。
class SimulationOverlay final : public QWidget {
public:
    // 宿主将此层与地图放在同一原点，菜单和仪表位于其上。
    SimulationOverlay(enc::qt::MapView* map, QWidget* parent);
    // 反投影点击的逻辑像素，使用原生帧缓冲的中心和缩放。
    static enc::GeoPoint coordinateAt(const enc::qt::MapView* map, QPointF screen);
    // 起终点、途经点和航段共用拾取结果。拖标签时保留按下位置到实际标位的偏移。
    struct DragTarget {
        std::size_t index;
        bool insert;
        QPointF offset;
    };
    std::optional<DragTarget> dragTargetAt(QPointF screen) const;
    // 图面菜单所选航点只加选中环，不影响风险报告和正在显示的路径。
    void selectPoint(std::optional<std::size_t> index);
    // 拖动期间只替换显示路径，取消时用原点列和空下标恢复，检查报告仍属于原稿。
    void previewDrag(const enc::Ring& points,std::optional<std::size_t> active);
    // 输入已通过模拟器校验的航线，零或一个点表示仍在选点。
    void setRoute(const std::vector<enc::GeoPoint>& points);
    // 传空恢复预览，回放只改变着色分界与船位。
    void setSample(const std::optional<enc::nav::Sample>& sample);
    // 航线或检查条件变动时清空报告，播放时保留同一份结果。
    void setReport(std::shared_ptr<const enc::nav::RiskReport> report);
    // 单侧距离单位为米，传零时只绘制航线中心线。
    void setCorridor(double meters);
    // 列表与图面共享报告下标，-1 清除高亮。单纯选中不改变相机。
    void selectRisk(int index);
    // 按图标和实际高亮区间拾取，不命中时返回 -1。
    int riskAt(QPointF screen) const;
    // 把问题定位到浮动工具栏以外的可见区域。
    void focusRisk(int index);
    // 规划失败单独标出受阻位置。传空后恢复原航线的检查报告和选择。
    void setConflict(const enc::nav::RiskItem* item);
    void focusConflict();
    // 按当前航线和检查带取景，给右侧规划页与底部仪表留出空间。
    void fitRoute();

protected:
    // 绘制当前视口内的各世界副本。
    void paintEvent(QPaintEvent*) override;

private:
    // 航点与标签的相对位置只在编辑航线时确定，屏幕偏移不随船位或缩放改变。
    struct Waypoint {
        int pathIndex;
        QPointF labelOffset;
    };

    // 风险图形的逻辑像素快照。密集处省略冲突图标，保留实际区间和标位。
    struct RiskShape {
        int index;
        enc::nav::RiskLevel level;
        QPolygonF line;
        QPointF anchor;
        std::optional<QPointF> feature;
        std::optional<QPointF> icon;
    };

    // 按当前视口返回连续世界坐标到屏幕的所有可见副本。
    std::vector<QTransform> projections() const;
    std::vector<QTransform> projections(const QRectF& bounds) const;
    // 仅在航线或单侧距离变动时重建墨卡托世界坐标中的检查带。
    void rebuildCorridor();
    // 复用图面排布，避免船位每帧刷新都做相同的标注避让。
    const std::vector<RiskShape>& riskShapes() const;
    // 从整段航程中截取折线，保留两端之间的球面采样点。
    QPolygonF subPath(double from, double to) const;
    // 仅选中时投影原始面。规划失败时按实际位置显示，不能沿用旧航线的里程。
    const enc::nav::RiskItem* activeRisk() const;
    void rebuildRiskAreas();
    void drawRiskAreas(QPainter& painter) const;
    void drawConflict(QPainter& painter) const;
    QRectF visibleMap() const;
    void focusPosition(enc::GeoPoint point, std::optional<enc::GeoPoint> feature);
    // 区间先画，标记置于其上，原有航点和船位仍在最上层。
    void drawRisks(QPainter& painter) const;

    enc::qt::MapView* map_;
    QPolygonF path_;                    // 世界宽 360，向东和向南为正。
    std::vector<double> distances_;     // 每个采样点距起点的累计米数。
    std::vector<Waypoint> waypoints_;
    std::optional<std::size_t> dragged_;
    std::optional<std::size_t> selectedPoint_;
    std::optional<enc::nav::Sample> sample_;
    double corridorMeters_ = 0;
    QPainterPath corridor_;
    std::shared_ptr<const enc::nav::RiskReport> report_;
    int selectedRisk_ = -1;
    std::optional<enc::nav::RiskItem> conflict_;
    std::vector<QPainterPath> riskAreas_;
    mutable std::optional<std::vector<RiskShape>> riskShapes_;
};
