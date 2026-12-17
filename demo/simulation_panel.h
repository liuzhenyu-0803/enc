// PC 海图上的模拟航行控制面板，支持手工指定航点和采用离线候选航线。
#pragma once

#include <enc/navigation.h>
#include <enc/route_check.h>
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
    // 仅显式打开的规划参考场景可在空草稿上预填一组演示输入。
    void loadExample(enc::GeoPoint start,enc::GeoPoint end,enc::nav::RiskOptions options);
    // 仅在等待用户点选时接收地图坐标。
    void pick(enc::GeoPoint point,QPointF screen);
    // 海图目录或版次变化时撤下过期报告。
    void setCatalog(std::shared_ptr<const enc::Catalog> catalog);
    bool dismissCheck();

private:
    enum class Mode { Edit, Playing, Paused, Finished };
    void undoPoint();
    void syncRoute();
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
    QPushButton *undo_, *clear_, *via_, *play_, *stop_, *check_, *plan_;
    QDoubleSpinBox* speed_;
    QComboBox* rate_;
    std::vector<enc::GeoPoint> route_;
    // 普通加点仅保存插入位置，采用候选才需要保留整条旧航线。
    struct Change {
        std::size_t index;
        enc::Ring previous;
        std::vector<bool> generated;
    };
    std::vector<Change> history_;
    std::vector<bool> generated_;
    std::optional<std::size_t> insertAt_;
    Mode mode_ = Mode::Edit;
    QTimer timer_;
    QElapsedTimer clock_;
    double offsetSeconds_ = 0;
    int multiplier_ = 10;
};
