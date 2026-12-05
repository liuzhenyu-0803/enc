// Qt Demo 主窗口，负责目录选择、后台读取和单元属性展示。
#pragma once

#include "enc/catalog.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include <optional>

class QLabel;
class QListWidget;
class QVBoxLayout;
class QTreeWidget;
class QAction;
class QTabWidget;
class FeatureInspector;
namespace enc::qt { class MapView; class ChartCache; class ChartQuilt; struct ChartCacheStats; }

// 每次打开目录对应一个可取消的任务；界面仅接收最新一次的结果。
class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    void openDirectory(const QString& directory);

private:
    void showCatalog(std::shared_ptr<enc::Catalog> catalog, std::shared_ptr<const enc::qt::ChartQuilt> quilt,
                     bool keepManualView);
    void selectCell(int index, bool locate, bool keepManualView = false);
    // 平移、缩放和目录变化时只保留最新视口的请求。
    void requestViewport();
    void startViewport();
    void clearDayChart();
    // 在侧栏安装水深设置，显示当前各图幅实际采用的等深线。
    void addDepthControls(QVBoxLayout* panel);
    void showSafetyContours();
    // 切换视口或目录后撤下原点击位置的属性。
    void clearFeaturePick();
    void showCacheStats(double scale, const enc::qt::ChartCacheStats& stats);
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
    QListWidget* safetyContours_;
    QTabWidget* sidebar_;
    FeatureInspector* inspector_;
    std::optional<QPointF> pickedPosition_;
    QString currentDirectory_;
    QString selectedCellId_;
    std::shared_ptr<enc::Catalog> catalog_;
    std::shared_ptr<const enc::qt::ChartQuilt> quilt_;
    std::shared_ptr<enc::qt::ChartCache> chartCache_;
    std::shared_ptr<std::atomic_bool> cancellation_;
    std::shared_ptr<std::atomic_bool> dayCancellation_;
    bool drawing_ = false;
    QThreadPool workers_;
    QElapsedTimer elapsed_;
    bool awaitingFrame_ = false;
    std::size_t residentAfterScan_ = 0;
};
