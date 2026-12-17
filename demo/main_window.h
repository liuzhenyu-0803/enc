// Qt Demo 主窗口，负责目录选择、后台读取和单元属性展示。
#pragma once

#include "enc/catalog.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <memory>
#include <optional>
#include <tuple>

class QLabel;
class QListWidget;
class QVBoxLayout;
class QTreeWidget;
class QAction;
class QPushButton;
class ChartWorkspace;
class SimulationPanel;
class QComboBox;
class QCheckBox;
class QDoubleSpinBox;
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
    // 命令行诊断使用固定的场景标识。
    static QStringList referenceSceneIds();
    // 从命令行或验收调用定位场景；未指定目录时可查找构建内的样本。
    bool replayReferenceScene(const QString& id, bool locateSample = false);
protected:
    // 退出前给当前航线保留保存或取消关闭的机会。
    void closeEvent(QCloseEvent* event) override;

private:
    // 按源文件路径、长度和文件时间记录目录状态。此阶段不打开海图内容。
    struct CatalogSources {
        bool exists=false;
        QMap<QString,std::tuple<qint64,QDateTime,QDateTime,QDateTime>> files;
        bool operator==(const CatalogSources& other) const {
            return exists==other.exists && files==other.files;
        }
    };
    void loadDirectory(const QString& path, const QString& scene, bool automatic);
    void checkCatalogChanges();
    static CatalogSources readCatalogSources(const QString& path,const std::atomic_bool& cancelled);
    void showCatalog(std::shared_ptr<enc::Catalog> catalog, std::shared_ptr<const enc::qt::ChartQuilt> quilt,
                     std::shared_ptr<enc::gl::ChartQuiltLayer> native, bool keepManualView);
    void selectCell(int index);
    void locateSelectedCell();
    // 平移、缩放和目录变化时只保留最新视口的请求。
    void requestViewport();
    void startViewport();
    void clearDayChart();
    // 在侧栏安装水深设置，显示当前各图幅实际采用的等深线。
    void addDepthControls(QVBoxLayout* panel);
    void showSafetyContours();
    // 产品界面和程序化验收入口共用原生视口。
    void buildInterface();
    void installReferenceActions();
    void addDisplayControls(QVBoxLayout* panel);
    void chooseDirectory();
    void showPanel(QWidget* panel);
    void showMapNotice(const QString& text);
    void showPosition(QPointF position);
    void updateScale();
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
    QAction* errorsAction_;
    QAction* dayAction_;
    QLabel* dayStatus_;
    QLabel* viewportStats_;
    QComboBox* schemes_;
    QDoubleSpinBox* contourInput_;
    QDoubleSpinBox* depthInput_;
    QCheckBox* soundings_;
    QListWidget* safetyContours_;
    ChartWorkspace* workspace_;
    QWidget* catalogPanel_;
    QWidget* settingsPanel_;
    QWidget* inspectionPanel_;
    QWidget* emptyChartPanel_;
    QPushButton* catalogButton_;
    QPushButton* locateCellButton_;
    QPushButton* settingsButton_;
    QPushButton* simulationButton_;
    SimulationPanel* simulation_;
    QLabel* catalogTitle_;
    QLabel* emptyChartMessage_;
    QLabel* positionLabel_;
    QLabel* scaleLabel_;
    FeatureInspector* inspector_;
    std::optional<QPointF> pickedPosition_;
    QString currentDirectory_;
    QString pendingScene_;
    bool pendingSceneFromMenu_ = false;
    QPointer<OverlayScene> overlayScene_;
    QString selectedCellId_;
    QString locatedCellId_;
    std::shared_ptr<enc::Catalog> catalog_;
    std::shared_ptr<const enc::qt::ChartQuilt> quilt_;
    std::shared_ptr<enc::gl::ChartQuiltLayer> nativeQuilt_;
    double nativeBuildDensity_=0;
    QString preparedStatus_;
    QTimer catalogMonitor_;
    CatalogSources catalogSources_;
    std::optional<CatalogSources> pendingCatalogSources_;
    bool readingCatalog_=false;
    bool checkingCatalog_=false;
    std::shared_ptr<std::atomic_bool> cancellation_;
    std::shared_ptr<std::atomic_bool> dayCancellation_;
    bool drawing_ = false;
    QThreadPool workers_;
    QThreadPool overlayWorkers_;
    QElapsedTimer elapsed_;
    bool awaitingFrame_ = false;
    std::size_t residentAfterScan_ = 0;
};
