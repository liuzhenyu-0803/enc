// Qt Demo 主窗口，负责目录选择、后台读取和单元属性展示。
#pragma once

#include "enc/catalog.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QThreadPool>
#include <atomic>
#include <memory>

class QLabel;
class QTreeWidget;
class QAction;
namespace enc::qt { class MapView; }

// 每次打开目录对应一个可取消的任务；界面仅接收最新一次的结果。
class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    void openDirectory(const QString& directory);

private:
    void showCatalog(std::shared_ptr<enc::Catalog> catalog, bool keepManualView);
    void selectCell(int index, bool locate, bool keepManualView = false);
    void requestDayChart(int index);
    void clearDayChart();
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
    QString currentDirectory_;
    QString selectedCellId_;
    std::shared_ptr<enc::Catalog> catalog_;
    std::shared_ptr<std::atomic_bool> cancellation_;
    std::shared_ptr<std::atomic_bool> dayCancellation_;
    int dayIndex_ = -1;
    QThreadPool workers_;
    QElapsedTimer elapsed_;
    bool awaitingFrame_ = false;
    std::size_t residentAfterScan_ = 0;
};
