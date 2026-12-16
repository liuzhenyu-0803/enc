// PC 海图上的模拟航行控制面板，只使用点选航线，不访问定位设备。
#pragma once

#include <enc/navigation.h>
#include <QElapsedTimer>
#include <QFrame>
#include <QTimer>
#include <memory>
#include <optional>

class QBoxLayout;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class SimulationOverlay;
class RouteCheckPanel;

// 航点按航行顺序保存。编辑时先定起终点，新增途经点插入终点之前。
class SimulationPanel final : public QFrame {
public:
    SimulationPanel(SimulationOverlay* overlay, QWidget* parent);
    // 根据工作区大小布局浮层，不改变地图的逻辑或物理视口。
    void place(int margin);
    // 暂时退出保留草稿，换目录时丢弃旧航线。
    void activate(bool active);
    void clearRoute();
    // 仅在等待用户点选时接收地图坐标。
    void pick(enc::GeoPoint point,QPointF screen);
    // 海图目录或版次变化时撤下过期报告。
    void setCatalog(std::shared_ptr<const enc::Catalog> catalog);
    bool dismissCheck();

private:
    enum class Mode { Edit, Playing, Paused, Finished };
    void undoPoint();
    void preview();
    void togglePlayback();
    void refresh();
    void updateControls();
    void setStatus(const QString& text);
    double seconds() const;

    SimulationOverlay* overlay_;
    RouteCheckPanel* review_;
    QBoxLayout* controls_;
    QLabel *status_, *metrics_;
    QPushButton *undo_, *clear_, *via_, *play_, *stop_, *check_;
    QDoubleSpinBox* speed_;
    QComboBox* rate_;
    std::vector<enc::GeoPoint> route_;
    std::vector<std::size_t> insertionHistory_; // 按添加顺序撤销，支持从任意航段插点。
    std::optional<std::size_t> insertAt_;
    Mode mode_ = Mode::Edit;
    QTimer timer_;
    QElapsedTimer clock_;
    double offsetSeconds_ = 0;
    int multiplier_ = 10;
};
