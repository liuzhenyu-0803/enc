// 宿主底图叠加验收窗口。使用普通 Qt 窗口作为相机和绘图表面的所有者。
#pragma once

#include <enc/catalog.h>
#include <enc/qt/chart_overlay.h>
#include <QDialog>
#include <atomic>
#include <memory>

class QCheckBox;
class QThreadPool;
class OverlayCanvas;

// 独立打开单幅港图，复用同一份已编译海图来平移、缩放、隐藏和点选。
class OverlayScene final : public QDialog {
public:
    // 将读取和编译交给窗口工作线程，只在界面线程发布完成的叠加层。
    OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, enc::qt::OverlayProjection projection,
                 QThreadPool& workers, QWidget* parent);
    // 关闭或刷新时取消尚在进行的读取。
    ~OverlayScene() override;
    // 恢复参考锚点及默认比例尺，同时打开海图。
    void resetView();
    // 菜单再次进入同一投影时可以直接复用已有窗口。
    enc::qt::OverlayProjection projection() const { return projection_; }

private:
    enc::qt::OverlayProjection projection_;
    QCheckBox* visible_;
    OverlayCanvas* canvas_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancelled_;
};
