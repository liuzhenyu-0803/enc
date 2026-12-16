// 模拟航行的透明标绘层，跟随原生海图相机，不接管地图手势。
#pragma once

#include <enc/navigation.h>
#include <QPolygonF>
#include <QWidget>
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
    // 输入已通过模拟器校验的航线，零或一个点表示仍在选点。
    void setRoute(const std::vector<enc::GeoPoint>& points);
    // 传空恢复预览，回放只改变着色分界与船位。
    void setSample(const std::optional<enc::nav::Sample>& sample);

protected:
    // 绘制当前视口内的各世界副本。
    void paintEvent(QPaintEvent*) override;

private:
    // 航点与标签的相对位置只在编辑航线时确定，屏幕偏移不随船位或缩放改变。
    struct Waypoint {
        int pathIndex;
        QPointF labelOffset;
    };

    enc::qt::MapView* map_;
    QPolygonF path_;                    // 世界宽 360，向东和向南为正。
    std::vector<double> distances_;     // 每个采样点距起点的累计米数。
    std::vector<Waypoint> waypoints_;
    std::optional<enc::nav::Sample> sample_;
};
