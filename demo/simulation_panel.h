// PC 航线工作区。草稿和已保存航线均可试播，结束后回到原来的页面。
#pragma once
#include "route_store.h"
#include "simulation_overlay.h"
#include <enc/navigation.h>
#include <QElapsedTimer>
#include <QFrame>
#include <QTimer>
#include <deque>
#include <memory>
#include <optional>

class QBoxLayout;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class RouteCheckPanel;
class RouteLibraryPanel;

// 当前工作区和已保存版本相互独立，切换页面不丢失编辑内容。
class SimulationPanel final : public QFrame {
public:
    SimulationPanel(enc::qt::MapView* map,SimulationOverlay* overlay,QWidget* parent);
    void place(int margin);
    void activate(bool active);
    bool confirmLeave();
    void resetWorkspace();
    void loadExample(enc::GeoPoint start,enc::GeoPoint end,enc::nav::RiskOptions options);
    void pick(enc::GeoPoint point,QPointF screen);
    void setCatalog(std::shared_ptr<const enc::Catalog> catalog);
    bool dismissCheck();
    bool cancelDrag();
    bool cancelPointEdit();

private:
    enum class Mode { Edit, View, Playing, Paused, Finished };
    // 一个历史项对应一次完整的用户操作，自动规划和清空也可以整体撤销。
    struct Geometry {
        enc::Ring points;
        std::vector<bool> generated;
    };
    void buildControls();
    void bindActions();
    void updateControls();
    void setStatus(const QString& text);
    void preview();
    void remember();
    void undoPoint();
    void showUndoNotice(const QString& message);
    void syncRoute(bool needsReview=false);
    void showMetrics(const enc::nav::Sample& info);
    // 仅在图面命中时接管手势，拖动中不写入历史、原航线或航线库。
    struct Drag {
        SimulationOverlay::DragTarget target;
        QPointF press;
        int touchId;
        bool moved=false;
        bool reviewVisible=false;
    };
    bool eventFilter(QObject* object,QEvent* event) override;
    bool canDrag() const;
    bool beginDrag(QPointF pos,int touchId);
    void moveDrag(QPointF pos,bool release);
    void endDrag();
    std::optional<Drag> drag_;
    bool dropMouseRelease_=false;
    // 图面菜单与航点列表共用同一套航点操作。
    void buildPointMenu();
    void openPointMenu(std::size_t index,QPointF anchor);
    bool dismissPointMenu();
    QString pointName(std::size_t index) const;
    QString coordinates(std::size_t index) const;
    void movePoint(std::size_t index);
    void removePoint(std::size_t index);
    std::optional<std::size_t> menuIndex_;
    QFrame* pointMenu_;
    QLabel *pointTitle_, *pointCoordinates_;
    void editPoints();
    bool canUseRoute() const;
    void togglePlayback();
    void refresh();
    double seconds() const;
    // 航线库与编辑会话。
    void bindLibrary();
    void showLibrary();
    void showRoute();
    void loadRoute(const SavedRoute& record);
    bool saveRoute(bool copy);
    bool dirty() const;
    void updateSavedState();

    enc::qt::MapView* map_;
    SimulationOverlay* overlay_;
    RouteCheckPanel* review_;
    RouteStore store_;
    RouteLibraryPanel* library_;
    SavedRoute saved_;
    bool active_=false, inLibrary_=true;
    Mode mode_=Mode::Edit;
    Mode playbackOrigin_=Mode::Edit;

    QBoxLayout *actions_, *info_, *heading_;
    QLabel *status_, *metrics_, *state_, *title_, *replayCheck_;
    QLineEdit* name_;
    QPushButton *back_, *via_, *points_, *check_, *plan_, *fit_;
    QFrame* undoNotice_;
    QLabel* undoMessage_;
    QTimer undoTimer_;
    QPushButton *edit_, *save_, *copy_, *play_, *stop_;
    QDoubleSpinBox* speed_;
    QComboBox* rate_;

    enc::Ring route_;
    std::vector<bool> generated_;
    std::deque<Geometry> history_;
    std::optional<std::size_t> insertAt_, replaceAt_;
    QTimer timer_;
    QElapsedTimer clock_;
    double offsetSeconds_=0;
    int multiplier_=10;
};
