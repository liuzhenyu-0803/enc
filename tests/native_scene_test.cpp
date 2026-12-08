// 从 Qt 实窗比较同一宿主相机下两条真实记录的水色、沉船笔迹、空白区及交互。
#include "main_window.h"
#include <enc/qt/native_objects.h>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPushButton>
#include <QWheelEvent>
#include <QtTest>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
// 对照两种图形引擎的覆盖。只允许轮廓附近的少量抗锯齿差异。
struct Comparison {
    int samples = 0;
    int missing = 0;
    QRect bounds;
};

// 各像素在另一幅图的给定邻域内应有同类笔迹。反向检查可检出额外图元。
template<class Matches>
Comparison compareMask(const QImage& image, const QImage& other, QRect region, int tolerance, Matches matches,
                       int channelTolerance = 0)
{
    Comparison out;
    for (int y = region.top(); y <= region.bottom(); ++y) {
        for (int x = region.left(); x <= region.right(); ++x) {
            if (!matches(image.pixel(x,y)))
                continue;
            ++out.samples;
            out.bounds |= QRect(x,y,1,1);
            if (matches(other.pixel(x,y)))
                continue;
            // Qt 的定点与 GPU 的纹理插值在同一位置可能相差一个色阶，刚好跨过墨迹阈值。
            const auto a = image.pixel(x,y), b = other.pixel(x,y);
            if (std::max({std::abs(qRed(a)-qRed(b)), std::abs(qGreen(a)-qGreen(b)),
                          std::abs(qBlue(a)-qBlue(b))}) <= channelTolerance)
                continue;
            const auto neighbors = QRect(x-tolerance,y-tolerance,2*tolerance+1,2*tolerance+1).intersected(other.rect());
            bool found = false;
            for (int j = neighbors.top(); j <= neighbors.bottom() && !found; ++j)
                for (int i = neighbors.left(); i <= neighbors.right() && !found; ++i)
                    found = matches(other.pixel(i,j));
            out.missing += !found;
        }
    }
    return out;
}

// 这些 RGB 来自当前 DAY_BRIGHT 显示库。沉船墨迹包括危险圈和 3.1 米标深。
bool water(QRgb pixel) { return pixel == qRgb(115,182,239); }
bool dark(QRgb pixel) { return std::max({qRed(pixel),qGreen(pixel),qBlue(pixel)}) < 100; }
bool base(QRgb pixel) { return pixel == qRgb(244,246,239); }
// DANGER51 日间图集中部为 RGBA(230,236,245,128)，与水色进行标准透明度合成。
bool wreckFill(QRgb pixel)
{
    return std::abs(qRed(pixel)-173) <= 2 && std::abs(qGreen(pixel)-209) <= 2 &&
           std::abs(qBlue(pixel)-242) <= 2;
}

// 独立计算归一化坐标，以三角形有向边判断测试点是否落入已经编译的水域。
bool insideWater(const enc::qt::NativeObjects& mesh, enc::GeoPoint point)
{
    const double pi = std::acos(-1.);
    const QPointF p = QPointF((point.lon+180.)/360., .5-std::asinh(std::tan(point.lat*pi/180.))/(2*pi)) - mesh.origin;
    const auto side = [&](const auto& a, const auto& b) {
        return (b.x-a.x)*(p.y()-a.y) - (b.y-a.y)*(p.x()-a.x);
    };
    for (std::size_t i = 0; i < mesh.areaVertexCount; i += 3) {
        const auto* v = &mesh.vertices[i];
        const auto ab = side(v[0],v[1]), bc = side(v[1],v[2]), ca = side(v[2],v[0]);
        if ((ab >= 0 && bc >= 0 && ca >= 0) || (ab <= 0 && bc <= 0 && ca <= 0))
            return true;
    }
    return false;
}

// 按下后保留左键状态，把地理锚点真正移到新的屏幕位置。
void drag(QWidget* canvas, QPoint from, QPoint to)
{
    QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, from);
    QMouseEvent move(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &move);
    QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, to);
}

// 由宿主围绕鼠标锚点缩放。
void wheel(QWidget* canvas, QPoint point, int steps)
{
    QWheelEvent event(point, canvas->mapToGlobal(point), {}, QPoint(0,120*steps),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(canvas, &event);
}
}

// 使用与菜单、命令行完全相同的读取与渲染入口。
class NativeSceneTest final : public QObject {
    Q_OBJECT
private slots:
    // 凹水域中的孔、单元排除区与覆盖外均不得被三角形盖住。
    void holesAndCoverage()
    {
        enc::Cell cell;
        cell.coverage = {{{{0,0},{.08,0},{.08,.1},{0,.1}}, {}}};
        cell.exclusions = {{{{.05,.01},{.065,.01},{.065,.03},{.05,.03}}, {}}};
        enc::DayChart chart;
        chart.objects = {{"DEPARE","",373,{}},{"WRECKS","",352,{}}};
        enc::DayFeature waterArea;
        waterArea.objectIndex = 0;
        waterArea.depthMin = 1.8;
        waterArea.depthMax = 3.6;
        waterArea.areas = {{{{0,0},{.1,0},{.1,.05},{.04,.05},{.04,.1},{0,.1}},
                             {{{.01,.01},{.03,.01},{.03,.03},{.01,.03}}}}};
        chart.features.push_back(waterArea);
        enc::Wreck wreck;
        wreck.objectIndex = 1;
        wreck.depth = 3.1;
        wreck.position = {.01,.06};
        chart.wrecks.push_back(wreck);
        const auto mesh = enc::qt::buildNativeObjects(cell,chart,373,352);
        QVERIFY(mesh.areaVertexCount > 0 && mesh.vertices.size() > mesh.areaVertexCount);
        QVERIFY(insideWater(mesh,{.01,.06}));
        QVERIFY(insideWater(mesh,{.07,.04}));
        QVERIFY(!insideWater(mesh,{.02,.02})); // 海图面的内环。
        QVERIFY(!insideWater(mesh,{.06,.02})); // 单元排除区。
        QVERIFY(!insideWater(mesh,{.09,.04})); // 海图面仍延伸到单元覆盖外。
        QVERIFY(!insideWater(mesh,{.07,.07})); // 凹面的缺口。
        // WRECKS02 的 TX('Wk',...) 位于危险物右方且仅属于文字组 21。
        enc::DepthDisplaySettings groups;
        groups.textGroups = {21};
        const auto withLabel = enc::qt::buildNativeObjects(cell,chart,373,352,groups);
        groups.textGroups = {23};
        const auto withoutLabel = enc::qt::buildNativeObjects(cell,chart,373,352,groups);
        const auto rightEdge = [](const enc::qt::NativeObjects& objects) {
            float right = 0;
            for (const auto& vertex : objects.vertices)
                right = std::max(right, vertex.dx);
            return right;
        };
        QCOMPARE(withLabel.areaVertexCount, withoutLabel.areaVertexCount);
        QCOMPARE(rightEdge(mesh), rightEdge(withLabel));
        QVERIFY(rightEdge(withLabel) > rightEdge(withoutLabel) + 4);
    }

    void realChartAndCamera()
    {
        MainWindow window;
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "native-gl-wreck352");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QOpenGLWidget*>("nativeGlCanvas"), 20000);
        auto* gl = window.findChild<QOpenGLWidget*>("nativeGlCanvas");
        auto* canvas = window.findChild<QWidget*>("overlayCanvas");
        auto* backend = window.findChild<QComboBox*>("nativeBackend");
        auto* status = window.findChild<QLabel*>("nativeFrameStatus");
        auto* visible = window.findChild<QCheckBox*>("overlayVisible");
        auto* reset = window.findChild<QPushButton*>("nativeReset");
        auto* hit = window.findChild<QLabel*>("overlayHit");
        QVERIFY(canvas && status && backend && visible && reset && hit);
        QTRY_VERIFY_WITH_TIMEOUT(status->property("ready").toBool() || !status->property("error").toString().isEmpty(), 10000);
        if (!gl->isValid() && QGuiApplication::platformName() == "offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL widget; run in a desktop session or Xvfb.");
        QVERIFY2(status->property("ready").toBool(), qPrintable(status->text()));
        const auto requested = qgetenv("ENC_EXPECT_GL_API");
        if (!requested.isEmpty())
            QCOMPARE(gl->context()->isOpenGLES(), requested == "es");
        qInfo() << status->text() << gl->size() << "logicalDpi" << gl->logicalDpiX() << "DPR" << gl->devicePixelRatioF();
        const double dpr = gl->devicePixelRatioF();
        const QPoint center(gl->width()/2,gl->height()/2);
        const QPoint shifted = center + QPoint(96,-36);
        const int neighborhood = std::max(1,qRound(dpr));
        QSize originalMark;
        const auto check = [&](QPoint anchor, bool initial) {
            const auto native = gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
            backend->setCurrentIndex(1);
            QApplication::processEvents();
            const auto qt = canvas->grab().toImage().convertToFormat(QImage::Format_RGB32);
            backend->setCurrentIndex(0);
            QApplication::processEvents();
            QVERIFY(!native.isNull());
            QCOMPARE(native.size(), qt.size());
            const int border = qCeil(25*dpr);
            const auto plot = qt.rect().adjusted(border,border,-border,-border);
            const auto a = compareMask(qt,native,plot,neighborhood,water);
            const auto b = compareMask(native,qt,plot,neighborhood,water);
            const auto clear = compareMask(qt,native,plot,neighborhood,base);
            QVERIFY(a.samples > 500 && b.samples > 500 && clear.samples > 500);
            QCOMPARE(a.missing, 0);
            QCOMPARE(b.missing, 0);
            QCOMPARE(clear.missing, 0);
            const auto px = QPointF(anchor)*dpr;
            const int margin = qCeil(8 * gl->logicalDpiX()/25.4 * dpr);
            const auto mark = QRect(px.toPoint()-QPoint(margin,margin),QSize(2*margin+1,2*margin+1)).intersected(plot);
            const auto forward = compareMask(qt,native,mark,neighborhood,dark,2);
            const auto reverse = compareMask(native,qt,mark,neighborhood,dark,2);
            qInfo() << "water_px" << a.samples << "clear_px" << clear.samples
                    << "wreck_qt_gl_px" << forward.samples << reverse.samples
                    << "missing_qt_gl" << forward.missing << reverse.missing << "bounds" << reverse.bounds;
            QVERIFY(forward.samples > 20 && reverse.samples > 20);
            QCOMPARE(forward.missing, 0);
            QCOMPARE(reverse.missing, 0);
            // 源图的 pivot 为 (16,10)，左侧 (4..8,6..14) 平坦区应在锚点左方。
            const double step = gl->logicalDpiX() / 96. * dpr;
            const auto interior = QRectF(px + QPointF(-12,-4) * step,
                                         QSizeF(5*step,9*step)).toAlignedRect().intersected(mark);
            const auto qtFill = compareMask(qt,native,interior,neighborhood,wreckFill);
            const auto glFill = compareMask(native,qt,interior,neighborhood,wreckFill);
            QVERIFY(qtFill.samples > 8 && glFill.samples > 8);
            QCOMPARE(qtFill.missing,0);
            QCOMPARE(glFill.missing,0);
            if (initial)
                originalMark = reverse.bounds.size();
            else {
                QVERIFY(std::abs(reverse.bounds.width()-originalMark.width()) <= 2*neighborhood);
                QVERIFY(std::abs(reverse.bounds.height()-originalMark.height()) <= 2*neighborhood);
            }
            QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, anchor);
            QVERIFY2(hit->text().contains("WRECKS #352") && hit->text().contains("DEPARE #373"), qPrintable(hit->text()));
        };
        check(center,true);
        drag(canvas,center,shifted);
        check(shifted,false);
        wheel(canvas,shifted,1);
        check(shifted,false);
        visible->click();
        const auto empty = gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(compareMask(empty,empty,empty.rect(),0,water).samples, 0);
        QCOMPARE(compareMask(empty,empty,empty.rect(),0,dark).samples, 0);
        visible->click();
        reset->click();
        wheel(canvas,center,-4);
        const auto overview = gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(compareMask(overview,overview,overview.rect(),0,dark).samples, 0);
        QVERIFY(compareMask(overview,overview,overview.rect(),0,water).samples > 500);
    }
};

QTEST_MAIN(NativeSceneTest)
#include "native_scene_test.moc"
