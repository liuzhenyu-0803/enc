// Qt Demo 主窗口，负责目录选择、后台读取和单元属性展示。
#pragma once

#include "enc/catalog.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include <optional>

class QLabel;
class QListWidget;
class QVBoxLayout;
class QTreeWidget;
class QAction;
class QToolBar;
class QComboBox;
class QCheckBox;
class QDoubleSpinBox;
class QTabWidget;
class FeatureInspector;
class OverlayScene;
namespace enc::qt { class MapView; class ChartQuilt; }
namespace enc::gl { class ChartQuiltLayer; struct QuiltCacheStats; }

// 每次打开目录对应一个可取消的任务；界面仅接收最新一次的结果。
class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    // 打开目录；可在此目录发布后立即重放一个指定的验收场景。
    void openDirectory(const QString& directory, const QString& scene = {});
    // 命令行与工具栏使用同一组场景标识。
    static QStringList referenceSceneIds();
    // 可从命令行或菜单定位场景；未指定目录时可查找构建内的样本。
    bool replayReferenceScene(const QString& id, bool locateSample = false);

private:
    void showCatalog(std::shared_ptr<enc::Catalog> catalog, std::shared_ptr<const enc::qt::ChartQuilt> quilt,
                     std::shared_ptr<enc::gl::ChartQuiltLayer> native, bool keepManualView);
    void selectCell(int index, bool locate, bool keepManualView = false);
    // 平移、缩放和目录变化时只保留最新视口的请求。
    void requestViewport();
    void startViewport();
    void clearDayChart();
    // 在侧栏安装水深设置，显示当前各图幅实际采用的等深线。
    void addDepthControls(QVBoxLayout* panel);
    void showSafetyContours();
    // 在工具栏加入固定场景菜单，并用正常的视口路径重放选中的场景。
    void addReferenceScenes(QToolBar* bar);
    // 从工具栏按独立开关选择图示表、显示类别和文字组。
    void addDisplayControls(QToolBar* bar);
    // 切换视口或目录后撤下原点击位置的属性。
    void clearFeaturePick();
    void showCacheStats(double scale, const enc::gl::QuiltCacheStats& stats);
    void showErrors();
    void recordFirstFrame();

    enc::qt::MapView* map_;
    QTreeWidget* list_;
    QLabel* details_;
    QLabel* summary_;
    QLabel* directory_;
    QAction* refreshAction_;
    QAction* errorsAction_;
    QAction* dayAction_;
    QLabel* dayStatus_;
    QLabel* viewportStats_;
    QComboBox* schemes_;
    QDoubleSpinBox* contourInput_;
    QDoubleSpinBox* depthInput_;
    QCheckBox* soundings_;
    QListWidget* safetyContours_;
    QTabWidget* sidebar_;
    FeatureInspector* inspector_;
    std::optional<QPointF> pickedPosition_;
    QString currentDirectory_;
    QString pendingScene_;
    bool pendingSceneFromMenu_ = false;
    QPointer<OverlayScene> overlayScene_;
    QString selectedCellId_;
    std::shared_ptr<enc::Catalog> catalog_;
    std::shared_ptr<const enc::qt::ChartQuilt> quilt_;
    std::shared_ptr<enc::gl::ChartQuiltLayer> nativeQuilt_;
    double nativeBuildDensity_=0;
    QString preparedStatus_;
    std::shared_ptr<std::atomic_bool> cancellation_;
    std::shared_ptr<std::atomic_bool> dayCancellation_;
    bool drawing_ = false;
    QThreadPool workers_;
    QThreadPool overlayWorkers_;
    QElapsedTimer elapsed_;
    bool awaitingFrame_ = false;
    std::size_t residentAfterScan_ = 0;
};
