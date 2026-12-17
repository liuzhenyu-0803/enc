// 航线检查页持有检查输入、异步任务和结果，收起页面不丢弃检查记录。
#pragma once

#include <enc/auto_route.h>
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
class QTimer;
class QVBoxLayout;
class SimulationOverlay;

// 编辑、换图与取消都会撤销当前快照的发布权，图面和列表复用同一份结果。
class RouteCheckPanel final : public QFrame {
public:
    RouteCheckPanel(SimulationOverlay* overlay,QWidget* parent);
    ~RouteCheckPanel() override;
    // 目录扫描期间传空，更新完成后重新绑定。
    void setCatalog(std::shared_ptr<const enc::Catalog> catalog);
    void setRoute(const enc::Ring& route,const enc::Ring& required,bool needsReview=false);
    // 切换航线时只还原输入参数，不沿用旧报告或候选。
    void restoreOptions(enc::nav::RiskOptions options);
    enc::nav::RiskOptions options() const;
    // 指定下标时选中来自地图的记录。
    void place(int margin);
    void open(int index=-1);
    void openPlan(std::optional<enc::nav::RiskOptions> example={});
    void setSpeed(double knots);
    bool planning() const { return planning_; }
    bool hasCandidate() const { return !!candidate_; }
    void dismiss();
    std::function<void(const QString&,bool)> onSummary;
    std::function<void(std::size_t)> onInsert;
    std::function<void()> onPreview;
    std::function<void()> onPlanningChanged;
    std::function<void(const enc::nav::RoutePlan&)> onApply;

private:
    // 参数表单与检查任务。
    void buildParameters(QVBoxLayout* body);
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

    // 自动规划与人工检查共用船况。预览始终可撤回，与已采用航线分开。
    void buildPlanning(QVBoxLayout* body,QVBoxLayout* frame);
    void updatePlanning();
    void resetPlan();
    void runPlan();
    void applyPlan();
    void showProgress();
    void describeCandidate();
    struct PlanningTask;
    std::shared_ptr<PlanningTask> task_;
    std::shared_ptr<const enc::nav::RoutePlan> candidate_;
    enc::Ring required_;
    bool planning_=false;
    QLabel *title_, *planStatus_, *planDetail_;
    QPushButton *planRun_, *apply_, *discard_, *compare_, *fit_;
    double knots_=0;
    QTimer* progress_;

    SimulationOverlay* overlay_;
    std::shared_ptr<const enc::Catalog> catalog_;
    enc::Ring route_;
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
