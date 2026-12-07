// 通过 Qt Demo 实窗测量沿岸与港图切换、跨缝拖动的重绘时间和解码次数。
#include "main_window.h"
#include "viewport_route_timing.h"

#include <QApplication>
#include <QDir>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <iostream>

namespace {
using route_probe::require;

// 计时止于本相机首个完整画布的真实绘图事件返回，避免重复强制绘图或计入等待函数的轮询。
class ProbeApp final : public QApplication {
public:
    using QApplication::QApplication;
    double paintMs = 0, elapsedMs = 0;

    // 在发出输入前设定目标比例尺，载入中与上一个视口的中间帧跳过。
    void begin(int scale)
    {
        scale_ = scale;
        complete_ = false;
        elapsed_.start();
    }

    // 让后台发布与窗口重绘正常运行。每个输入最多等待 30 秒。
    void waitForFrame()
    {
        if (!complete_) {
            QTimer timeout;
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &loop_, &QEventLoop::quit);
            timeout.start(30000);
            loop_.exec();
        }
        require(complete_, "timed out waiting for current chart frame");
    }

    // 与普通 Demo 的消息分派相同，只在首个目标帧两侧读单调时钟。
    bool notify(QObject* target, QEvent* event) override
    {
        if (scale_ == 0 || complete_ || event->type() != QEvent::Paint || target->objectName() != "overlayCanvas")
            return QApplication::notify(target, event);
        if (!status_)
            status_ = target->parent()->findChild<QLabel*>("quiltFrameStatus");
        if (!status_ || !status_->property("pending").isValid() || status_->property("pending").toBool() ||
            std::abs(status_->property("scale").toDouble() - scale_) > 1 ||
            status_->property("cells").toStringList().isEmpty())
            return QApplication::notify(target, event);
        const auto start = elapsed_.nsecsElapsed();
        const bool result = QApplication::notify(target, event);
        const auto end = elapsed_.nsecsElapsed();
        paintMs = (end - start) * 1e-6;
        elapsedMs = end * 1e-6;
        complete_ = true;
        loop_.quit();
        return result;
    }

private:
    int scale_ = 0;
    bool complete_ = false;
    QEventLoop loop_;
    QElapsedTimer elapsed_;
    QPointer<QLabel> status_;
};

// 与真实拖动一致，在移动事件中保留左键按下的状态。
void mouse(QWidget& canvas, QEvent::Type type, QPoint point)
{
    const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    const auto held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent event(type, QPointF(point), QPointF(canvas.mapToGlobal(point)), button, held, Qt::NoModifier);
    QApplication::sendEvent(&canvas, &event);
}

// 一个进程覆盖冷缓存启动、首次进港、回到总览再进港，以及三轮真实拖动。
QJsonObject run(ProbeApp& app, MainWindow& window, const QString& directory)
{
    app.begin(120000);
    window.openDirectory(directory, "mercator-quilt");
    app.waitForFrame();
    auto* status = window.findChild<QLabel*>("quiltFrameStatus");
    auto* canvas = window.findChild<QWidget*>("overlayCanvas");
    auto* overview = window.findChild<QPushButton*>("quiltOverview");
    auto* seam = window.findChild<QPushButton*>("quiltSeam");
    require(canvas && status && overview && seam, "missing quilt scene controls");
    const auto snapshot = [&] {
        return QJsonObject{{"ms", app.elapsedMs},
                           {"cells", QJsonArray::fromStringList(status->property("cells").toStringList())},
                           {"decodes", status->property("decodes").toInt()}, {"hits", status->property("hits").toInt()}};
    };
    const auto changeScale = [&](QPushButton& button, int scale) {
        app.begin(scale);
        button.click();
        app.waitForFrame();
        return snapshot();
    };
    QJsonObject result{{"platform", QApplication::platformName()}, {"width", canvas->width()},
                       {"height", canvas->height()}, {"dpi", canvas->logicalDpiX()}, {"dpr", canvas->devicePixelRatioF()}};
    result["overview"] = snapshot();
    require(result["overview"].toObject()["decodes"].toInt() == 1, "overview decoded extra cells");
    result["seam"] = changeScale(*seam, 20000);
    require(result["seam"].toObject()["decodes"].toInt() == 3, "both harbor cells must be decoded");
    result["return_overview"] = changeScale(*overview, 120000);
    result["return_seam"] = changeScale(*seam, 20000);

    const QPoint center = canvas->rect().center();
    const int distance = canvas->width() / 3;
    QJsonArray rounds;
    for (int round = 0; round < 3; ++round) {
        std::vector<double> drawTimes, settledTimes;
        mouse(*canvas, QEvent::MouseButtonPress, center);
        int from = 0;
        for (int to : {distance, 0, -distance, 0}) {
            for (int step = 1; step <= 16; ++step) {
                const int x = from + (to - from) * step / 16;
                app.begin(20000);
                mouse(*canvas, QEvent::MouseMove, center + QPoint(x, 0));
                app.waitForFrame();
                drawTimes.push_back(app.paintMs);
                settledTimes.push_back(app.elapsedMs);
            }
            from = to;
        }
        mouse(*canvas, QEvent::MouseButtonRelease, center);
        rounds.append(QJsonObject{{"draw_ms", route_probe::distribution(drawTimes)},
                                  {"input_to_ready_repaint_ms", route_probe::distribution(settledTimes)}});
    }
    result["drag"] = rounds;
    result["final_decodes"] = status->property("decodes").toInt();
    require(result["final_decodes"].toInt() == 3, "warm round trip decoded a cell again");
    return result;
}
}

// 指定包含沿岸图和两张港图的交换集目录；每次启动都新建本进程的详图缓存。
int main(int argc, char** argv)
{
    ProbeApp app(argc, argv);
    try {
        require(app.arguments().size() == 2, "usage: mercator_quilt_probe <three-cell fixture directory>");
        MainWindow window;
        window.show();
        QApplication::processEvents();
        const auto result = run(app, window, QDir(app.arguments().at(1)).absolutePath());
        std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
