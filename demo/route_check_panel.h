// 航线检查页持有检查输入、异步任务和结果，收起页面不丢弃检查记录。
#pragma once

#include <enc/route_check.h>
#include <QFrame>
#include <QThreadPool>
#include <atomic>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class SimulationOverlay;

// 编辑、换图与取消都会撤销当前快照的发布权，图面和列表复用同一份结果。
class RouteCheckPanel final : public QFrame {
public:
    RouteCheckPanel(SimulationOverlay* overlay,QWidget* parent);
    ~RouteCheckPanel() override;
    // 目录扫描期间传空，更新完成后重新绑定。
    void setCatalog(std::shared_ptr<const enc::Catalog> catalog);
    void setRoute(const std::vector<enc::GeoPoint>& route);
    // 指定下标时选中来自地图的记录。
    void place(int margin);
    void open(int index=-1);
    void dismiss();
    std::function<void(const QString&,bool)> onSummary;
    std::function<void(std::size_t)> onInsert;

private:
    // 参数表单与检查任务。
    void buildParameters(QVBoxLayout* body);
    enc::nav::RiskOptions options() const;
    bool ready() const;
    void updateControls();
    void invalidate(const QString& reason);
    void run();
    void status(const QString& text,const QString& summary,bool warning=false);
    // 结果交互。列表筛选不改变图面记录。
    void buildResults(QVBoxLayout* body);
    void publish(std::shared_ptr<const enc::nav::RiskReport> report);
    void populate();
    void select(int index);
    void revealActions();
    int selected() const;
    void locate();

    SimulationOverlay* overlay_;
    std::shared_ptr<const enc::Catalog> catalog_;
    std::vector<enc::GeoPoint> route_;
    std::shared_ptr<const enc::nav::RiskReport> report_;
    std::shared_ptr<std::atomic_bool> cancellation_;
    QThreadPool worker_;
    QScrollArea* scroll_;
    QPushButton *parameters_, *run_, *locate_, *insert_;
    QWidget *fields_, *results_;
    QDoubleSpinBox *draft_, *allowance_, *corridor_;
    QLabel *status_, *threshold_, *detail_;
    QComboBox* filter_;
    QListWidget* list_;
    bool stale_=false;
};
