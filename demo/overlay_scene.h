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
class QHBoxLayout;
class QVBoxLayout;
class QLabel;

// 独立打开宿主底图，使用单幅叠加或视口拼图来平移、缩放、隐藏和点选。
class OverlayScene final : public QDialog {
public:
    // 区分同一投影下输入不同的参考场景。
    enum class Kind { Single, Quilt, Native, NativeBase, NativeHazards, NativeChart };
    // 将读取和编译交给窗口工作线程，只在界面线程发布完成的叠加层。
    OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, enc::qt::OverlayProjection projection,
                 QThreadPool& workers, QWidget* parent);
    // 多图幅场景以沿岸总览开场，可直接跳到港图接缝。
    OverlayScene(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale,
                 QThreadPool& workers, QWidget* parent);
    // 只加载真实水深区和沉船的对照图元，由当前宿主逐帧调用原生 GL。
    OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, QThreadPool& workers, QWidget* parent,
                 Kind kind = Kind::Native);
    // 关闭或刷新时取消尚在进行的读取。
    ~OverlayScene() override;
    // 恢复参考锚点及默认比例尺，同时打开海图。
    void resetView();
    // 菜单再次进入同一投影时可以直接复用已有窗口。
    enc::qt::OverlayProjection projection() const { return projection_; }
    Kind kind() const { return kind_; }

private:
    // 统一三个场景的布局、图层开关与要素点选状态。
    OverlayScene(enc::qt::OverlayProjection projection, Kind kind, double scale, QWidget* parent);
    enc::qt::OverlayProjection projection_;
    Kind kind_;
    double initialScale_;
    QVBoxLayout* layout_;
    QHBoxLayout* bar_;
    QLabel* hit_;
    QLabel* legend_;
    QCheckBox* visible_;
    OverlayCanvas* canvas_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancelled_;
};
