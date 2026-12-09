// 经 Qt Demo 的场景入口检查宿主底图锚点与海图在交互和图层切换后保持对齐。
#include "main_window.h"

#include <QAction>
#include <QCheckBox>
#include <QLabel>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QtTest>
#include <QOpenGLWidget>

namespace {
// 使用逻辑像素采集画布，截图和发送给控件的鼠标位置采用同一单位。
QImage snapshot(QWidget* canvas)
{
    const auto image=canvas->findChild<QOpenGLWidget*>("nativeGlCanvas")->grabFramebuffer();
    return image.scaled(canvas->size(),Qt::IgnoreAspectRatio,Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
}

// 检查底图的红色地理标记确实画在期望的屏幕位置。
bool hasBaseMark(const QImage& image, QPoint center)
{
    const QRect area(center - QPoint(9,9), QSize(19,19));
    int colored = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const auto pixel = image.pixel(x,y);
            if (qRed(pixel) - qGreen(pixel) > 30 && qRed(pixel) - qBlue(pixel) > 30)
                ++colored;
        }
    }
    return colored >= 5;
}

// 保留按下左键时的状态，以正常鼠标事件驱动场景自身的拖动处理。
void drag(QWidget* canvas, QPoint start, QPoint end)
{
    QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, start);
    QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(canvas->mapToGlobal(end)),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &move);
    QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, end);
}
}

// 从目录读取异步发布的真实港图，在用户能操作的控件上检查鼠标、关闭和重开。
class OverlaySceneTest final : public QObject {
    Q_OBJECT
private slots:
    // 控制点从初始屏幕中心随拖动、以鼠标为锚的缩放和窗口尺寸变化移动。
    void cameraAndVisibility()
    {
        MainWindow window;
        window.show();
        auto* menu = window.findChild<QAction*>("overlay-wreck352");
        QVERIFY(menu);
        QVERIFY(MainWindow::referenceSceneIds().contains("overlay-wreck352"));
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "overlay-wreck352");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("overlayCanvas"), 20000);
        auto* canvas = window.findChild<QWidget*>("overlayCanvas");
        auto* status = window.findChild<QLabel*>("nativeFrameStatus");
        QTRY_VERIFY_WITH_TIMEOUT(status && status->property("ready").toBool(),15000);
        auto* scene = window.findChild<QWidget*>("overlayScene");
        auto* visible = window.findChild<QCheckBox*>("overlayVisible");
        auto* hit = window.findChild<QLabel*>("overlayHit");
        QVERIFY(scene && visible && hit && visible->isChecked());
        QVERIFY(canvas->width() > 300 && canvas->height() > 200);

        QVERIFY(!snapshot(canvas).isNull());
        const QString wreck = QStringLiteral("WRECKS #352");
        const QPoint center(canvas->width()/2, canvas->height()/2);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QVERIFY2(hit->text().contains(wreck), qPrintable(hit->text()));
        QTest::mouseClick(visible, Qt::LeftButton);
        QVERIFY(!visible->isChecked());
        QVERIFY(!hit->text().contains(wreck));
        QVERIFY(hasBaseMark(snapshot(canvas), center));
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QVERIFY(!hit->text().contains(wreck));

        const QPoint moved = center + QPoint(96, -56);
        drag(canvas, center, moved);
        const auto panned = snapshot(canvas);
        QVERIFY(hasBaseMark(panned, moved));
        QVERIFY(!hasBaseMark(panned, center));
        QTest::mouseClick(visible, Qt::LeftButton);
        const auto charted = snapshot(canvas);
        QVERIFY(charted.copy(QRect(moved - QPoint(10,10), QSize(21,21))) !=
                panned.copy(QRect(moved - QPoint(10,10), QSize(21,21))));
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, moved);
        QVERIFY2(hit->text().contains(wreck), qPrintable(hit->text()));
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QVERIFY(!hit->text().contains(wreck));

        QTest::mouseClick(visible, Qt::LeftButton);
        QWheelEvent wheel(moved, canvas->mapToGlobal(moved), {}, QPoint(0, 240),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas, &wheel);
        const auto zoomed = snapshot(canvas);
        QVERIFY(zoomed != panned);
        QVERIFY(hasBaseMark(zoomed, moved));
        const QSize previous = canvas->size();
        scene->resize(scene->width() + 64, scene->height() + 40);
        QTRY_VERIFY(canvas->size() != previous);
        const QPoint resized = moved + QPoint((canvas->width()-previous.width())/2,
                                              (canvas->height()-previous.height())/2);
        QVERIFY(hasBaseMark(snapshot(canvas), resized));
        QTest::mouseClick(visible, Qt::LeftButton);
        const auto restored = snapshot(canvas);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, resized);
        QVERIFY2(hit->text().contains(wreck), qPrintable(hit->text()));
        QTest::mouseClick(visible, Qt::LeftButton);
        QTest::mouseClick(visible, Qt::LeftButton);
        QCOMPARE(snapshot(canvas), restored);
    }
};

QTEST_MAIN(OverlaySceneTest)
#include "overlay_scene_test.moc"
