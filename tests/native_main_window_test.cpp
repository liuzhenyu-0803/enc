// 普通主窗口打开三幅 NOAA 图，在实际提交的 OpenGL 帧上验证选图、像素和鼠标点选。
#include "main_window.h"
#include "feature_inspector.h"
#include "../tools/reference_scene_settings.h"
#include "../tools/windows_font_smoothing.h"
#include <enc/qt/map_view.h>
#include <enc/chart_palette.h>
#include <enc/gl/chart_base.h>
#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QOpenGLFunctions>
#include <QScreen>
#include <QJsonDocument>
#include <QLabel>
#include <QOpenGLWidget>
#include <QMouseEvent>
#include <QProcess>
#include <QPointer>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QToolBar>
#include <QWheelEvent>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <optional>

namespace {
using enc::qt::MapView;
constexpr double pi=3.14159265358979323846;
const QString west="US5BALBA", east="US5BALBB", coast="US3MD1AA";

// 从真正通过 GL 提交的画布状态读取可见集合；后备绘图即使能画出相似的帧也不能通过。
bool published(QOpenGLWidget* gl, QStringList expected)
{
    if (!gl || !gl->property("nativeReady").toBool() || !gl->property("nativeError").toString().isEmpty()) return false;
    auto cells=gl->property("nativeCells").toStringList();
    expected.sort(); cells.sort();
    return cells==expected;
}

// 读取已提交的窗口默认附件，使用与原版采集器相同的八位 RGBA 读回以及 Y 翻转。
QImage readColor(QOpenGLWidget& gl, QJsonArray* bits = nullptr)
{
    gl.makeCurrent();
    auto* f=gl.context()->functions();
    const auto ratio=gl.devicePixelRatioF();
    QImage pixels(qRound(gl.width()*ratio),qRound(gl.height()*ratio),QImage::Format_RGBA8888);
    f->glBindFramebuffer(GL_FRAMEBUFFER,gl.defaultFramebufferObject());
    if (bits) {
        for (const auto name:{GL_FRAMEBUFFER_ATTACHMENT_RED_SIZE,GL_FRAMEBUFFER_ATTACHMENT_GREEN_SIZE,
                             GL_FRAMEBUFFER_ATTACHMENT_BLUE_SIZE,GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE}) {
            GLint depth=0;
            f->glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,name,&depth);
            bits->append(depth);
        }
    }
    f->glReadPixels(0,0,pixels.width(),pixels.height(),GL_RGBA,GL_UNSIGNED_BYTE,pixels.bits());
    const auto error=f->glGetError();
    gl.doneCurrent();
    return error==GL_NO_ERROR ? pixels.mirrored(false,true).convertToFormat(QImage::Format_RGB32) : QImage{};
}

// 在帧缓冲取足量属于有效水深色的像素；纯黑、无数据色和加载时清屏都不会满足条件。
bool hasWater(const QImage& image,enc::ColorScheme scheme)
{
    int count=0;
    for (int y=0;y<image.height();y+=8) for (int x=0;x<image.width();x+=8) {
        const auto pixel=image.pixel(x,y);
        for (auto color:{enc::ChartColor::DEPVS,enc::ChartColor::DEPMS,enc::ChartColor::DEPMD,enc::ChartColor::DEPDW}) {
            const auto rgb=enc::colorRgb(scheme,color);
            if (rgb==enc::colorRgb(scheme,enc::ChartColor::NODTA)) continue;
            if (std::max({std::abs(qRed(pixel)-rgb[0]),std::abs(qGreen(pixel)-rgb[1]),std::abs(qBlue(pixel)-rgb[2])})<=1) {
                if (++count==20) return true;
                break;
            }
        }
    }
    return false;
}

// 点选的是已经提交到屏幕的西港 #352，不把任意同类沉船或水深背景当成成功。
bool wreckAt(const MapView& map,QPoint screen)
{
    const auto hits=map.featuresAt(screen);
    return std::any_of(hits.begin(),hits.end(),[](const auto& h) {
        return h.cellId=="US5BALBA" && h.feature.objectClass=="WRECKS" && h.feature.recordId==352;
    });
}

// 原版 JSON 已保存渲染时的物理密度、中心、视口和每投影米像素数，不能从成图拟合。
QJsonObject referenceMetadata()
{
    QFile file(QFINDTESTDATA("data/portrayal-reference/us5balba-352-opencpn-gl.json"));
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot open original camera capture");
    const auto root=QJsonDocument::fromJson(file.readAll()).object();
    if (root.value("cell").toObject().value("id").toString()!=west) throw std::runtime_error("Invalid reference cell");
    return root;
}

// 记录精确不同的像素，以及超出一次 8 位颜色量化的像素，两种指标分别报告。
struct Residual {
    int exact=0, aboveOne=0, maximum=0;
};

Residual residual(const QImage& reference, const QImage& actual, QRect area)
{
    Residual out;
    for (int y=area.top();y<=area.bottom();++y) for (int x=area.left();x<=area.right();++x) {
        const auto a=reference.pixel(x,y), b=actual.pixel(x,y);
        const int d=std::max({std::abs(qRed(a)-qRed(b)),std::abs(qGreen(a)-qGreen(b)),std::abs(qBlue(a)-qBlue(b))});
        out.exact+=d!=0; out.aboveOne+=d>1; out.maximum=std::max(out.maximum,d);
    }
    return out;
}

// 核对普通属性面板的独立行，避免把同一列表中的另一物标记录号当作目标。
QString propertyRow(const QTableWidget& table,const QString& label)
{
    for (int i=0;i<table.rowCount();++i)
        if (table.item(i,0) && table.item(i,0)->text()==label && table.item(i,1)) return table.item(i,1)->text();
    return {};
}
// 在独立的 Qt 进程中改变平台或真实资源目录，避免复用已加载的资源。
void runChild(const QString& method, const QProcessEnvironment& env)
{
    QProcess child;
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(),{method,"-o","-,txt"});
    QVERIFY(child.waitForStarted(10000));
    QVERIFY(child.waitForFinished(60000));
    const auto output=child.readAll();
    QVERIFY2(child.exitStatus()==QProcess::NormalExit && child.exitCode()==0,output);
}
} // namespace

// 这些用例分别检查正常主窗口、精确相机及无法创建上下文时的真实失败分支。
class NativeMainWindowTest final : public QObject {
    Q_OBJECT
private slots:
    // 通过详情入口验证中文类别、扩展代码及正式目录的双语覆盖。
    void featureCategoryNames()
    {
        FeatureInspector inspector;
        const auto* title = inspector.findChild<QLabel*>("featureTitle");
        const auto* status = inspector.findChild<QLabel*>("featureStatus");
        const auto* choices = inspector.findChild<QComboBox*>("pickedObjects");
        QVERIFY(title && status && choices);
        inspector.showHits({
            {enc::FeatureInfo{"BOYSAW", "Upper Chesapeake Channel Lighted Buoy LP", 258, {}}, {}, "US3MD1AA"},
            {enc::FeatureInfo{"LIGHTS", {}, 370, {}}, {}, "US3MD1AA"},
            {enc::FeatureInfo{"TS_FEB", {}, 27, {}}, {}, "AA5OTHER"},
            {enc::FeatureInfo{"BCNISD", {}, 1, {}}, {}, "AA5OTHER"},
            {enc::FeatureInfo{"ZZZZZZ", {}, 2, {}}, {}, "AA5OTHER"},
            {enc::FeatureInfo{"ARCSLN", {}, 3, {}}, {}, "AA5OTHER"},
            {enc::FeatureInfo{"ASLXIS", {}, 4, {}}, {}, "AA5OTHER"},
            {enc::FeatureInfo{"T_TIMS", {}, 5, {}}, {}, "AA5OTHER"}
        }, false);
        QCOMPARE(title->text(), QStringLiteral("Upper Chesapeake Channel Lighted Buoy LP"));
        QCOMPARE(status->text(), QStringLiteral("安全水域浮标"));
        QCOMPARE(choices->itemData(1).toString(), QStringLiteral("灯光 · #370"));
        QCOMPARE(choices->itemData(2).toString(), QStringLiteral("涨落潮流 · #27"));
        QCOMPARE(choices->itemData(3).toString(), QStringLiteral("孤立危险立标 · #1"));
        QCOMPARE(choices->itemData(4).toString(), QStringLiteral("ZZZZZZ · #2"));
        QCOMPARE(choices->itemData(5).toString(), QStringLiteral("群岛海道 · #3"));
        QCOMPARE(choices->itemData(6).toString(), QStringLiteral("群岛海道轴线 · #4"));
        QCOMPARE(choices->itemData(7).toString(), QStringLiteral("潮汐时间序列 · #5"));

        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject{};
        };
        const auto english = read(QStringLiteral(":/enc-demo/s57objectclasses.en.json"));
        const auto chinese = read(QStringLiteral(":/enc-demo/s57objectclasses.zh-CN.json"));
        auto codes = english.keys();
        codes.sort();
        QCOMPARE(codes.size(), 184);
        QCOMPARE(chinese.keys(), english.keys());
        // 按字典序拼接代码，以换行分隔，与 IHO 目录和补编 3 提取的完整代码集核对。
        QCOMPARE(QCryptographicHash::hash(codes.join(QLatin1Char('\n')).toUtf8(), QCryptographicHash::Sha256).toHex(),
                 QByteArray("636603a628f2f53e879a84eba3f32f42cee702bd5a758d2438e3fdee4634d502"));
        for (const auto& code : codes) {
            QVERIFY2(!english.value(code).toString().trimmed().isEmpty(), qPrintable(code));
            QVERIFY2(!chinese.value(code).toString().trimmed().isEmpty(), qPrintable(code));
        }
        QCOMPARE(english.value("ARCSLN").toString(), QStringLiteral("Archipelagic Sea Lane"));
        QCOMPARE(english.value("ASLXIS").toString(), QStringLiteral("Archipelagic Sea Lane axis"));
        QCOMPARE(english.value("T_TIMS").toString(), QStringLiteral("Tide - time series"));
        QCOMPARE(english.value("TS_TIS").toString(), QStringLiteral("Tidal stream - time series"));
    }

    // 从空态打开真图，用相同窗口验收控制区、抽屉和逐级点选。
    void tabletProductShell()
    {
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* catalog=window.findChild<QWidget*>("catalogPanel");
        auto* settings=window.findChild<QWidget*>("settingsPanel");
        auto* inspection=window.findChild<QWidget*>("inspectionPanel");
        const auto* empty=window.findChild<QWidget*>("emptyChartPanel");
        auto* catalogButton=window.findChild<QAbstractButton*>("catalogButton");
        auto* settingsButton=window.findChild<QAbstractButton*>("settingsButton");
        auto* zoomIn=window.findChild<QAbstractButton*>("zoomInButton");
        auto* zoomOut=window.findChild<QAbstractButton*>("zoomOutButton");
        auto* overview=window.findChild<QAbstractButton*>("overviewButton");
        QVERIFY(map && catalog && settings && inspection && empty);
        QVERIFY(catalogButton && settingsButton && zoomIn && zoomOut && overview);
        window.resize(1000,700);
        window.show();
        QTRY_VERIFY(empty->isVisible());
        QVERIFY(map->testAttribute(Qt::WA_AcceptTouchEvents));
        QVERIFY(!catalog->isVisible() && !settings->isVisible() && !inspection->isVisible());
        for (auto* toolbar:window.findChildren<QToolBar*>()) QVERIFY(!toolbar->isVisible());
        for (auto name:{"viewportStats","nativeRenderer"})
            if (auto* diagnostic=window.findChild<QLabel*>(name)) QVERIFY(!diagnostic->isVisible());

        const auto mapSize=map->size();
        QTest::mouseClick(catalogButton,Qt::LeftButton);
        QTRY_VERIFY(catalog->isVisible());
        QVERIFY(catalog->findChild<QAbstractButton*>("openDirectoryButton"));
        QVERIFY(!catalog->findChild<QAbstractButton*>("refreshCatalogButton"));
        QVERIFY(!window.findChild<QAction*>("refreshDirectoryAction"));
        QCOMPARE(map->size(),mapSize);
        QTest::mouseClick(settingsButton,Qt::LeftButton);
        QTRY_VERIFY(settings->isVisible() && !catalog->isVisible());
        QTest::mouseClick(settingsButton,Qt::LeftButton);
        QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(map->size(),mapSize);

        const auto directory=QDir(QStringLiteral(ENC_QUILT_FIXTURE_DIR)).filePath("ENC_ROOT/US5BALBA");
        window.openDirectory(directory);
        auto* gl=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(published(gl,{west}) && !empty->isVisible(),30000);
        QCOMPARE(map->size(),mapSize);
        const auto initial=map->nativeView();
        QTest::mouseClick(zoomIn,Qt::LeftButton);
        const auto zoomed=map->nativeView();
        QVERIFY(zoomed.worldPixels>initial.worldPixels);
        QTest::mouseClick(zoomOut,Qt::LeftButton);
        QVERIFY(map->nativeView().worldPixels<zoomed.worldPixels);
        QTest::mouseClick(overview,Qt::LeftButton);
        QVERIFY(std::abs(map->nativeView().worldPixels-initial.worldPixels)<0.001);

        auto* other=window.findChild<QAction*>("displayCategory2");
        auto* objects=window.findChild<QComboBox*>("pickedObjects");
        auto* properties=window.findChild<QTableWidget*>("featureProperties");
        auto* technical=window.findChild<QAbstractButton*>("featureTechnicalDetails");
        QVERIFY(other && objects && properties && technical);
        other->trigger();
        map->setView({-76.5779364,39.2159234},6000.);
        const QPoint anchor(map->width()/2,map->height()/2);
        QTRY_VERIFY_WITH_TIMEOUT(wreckAt(*map,anchor),30000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,anchor);
        QTRY_VERIFY(inspection->isVisible());
        QCOMPARE(map->size(),mapSize);
        const int wreck=objects->findText(QStringLiteral("^WRECKS.*#352$"),Qt::MatchRegularExpression);
        QVERIFY(wreck>=0);
        objects->setCurrentIndex(wreck);
        QCOMPARE(propertyRow(*properties,tr("来源单元")),west);
        QCOMPARE(propertyRow(*properties,tr("记录号 RCID")),QStringLiteral("352"));
        const auto record=properties->findItems(tr("记录号 RCID"),Qt::MatchExactly);
        QCOMPARE(record.size(),1);
        QVERIFY(properties->isRowHidden(record.front()->row()));
        QTest::mouseClick(technical,Qt::LeftButton);
        QVERIFY(!properties->isRowHidden(record.front()->row()));
        QTest::mouseClick(technical,Qt::LeftButton);
        QVERIFY(properties->isRowHidden(record.front()->row()));
        QTest::mouseClick(zoomIn,Qt::LeftButton);
        QTRY_VERIFY(!inspection->isVisible());
        QCOMPARE(map->size(),mapSize);
    }

    // 图幅属性对应最新的列表选择，只有定位按钮能改变视口。
    void catalogSelectionAndLocate()
    {
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* catalog=window.findChild<QWidget*>("catalogPanel");
        auto* list=window.findChild<QTreeWidget*>("chartCells");
        auto* details=window.findChild<QLabel*>("cellDetails");
        auto* openCatalog=window.findChild<QAbstractButton*>("catalogButton");
        auto* locate=window.findChild<QAbstractButton*>("locateCellButton");
        auto* overview=window.findChild<QAbstractButton*>("overviewButton");
        QVERIFY(map && catalog && list && details && openCatalog && locate && overview);
        window.show();
        const auto directory=QStringLiteral(ENC_QUILT_FIXTURE_DIR);
        window.openDirectory(directory);
        auto* canvas=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(published(canvas,{coast}),30000);
        const auto full=map->nativeView();

        QTest::mouseClick(openCatalog,Qt::LeftButton);
        QVERIFY(catalog->isVisible() && !locate->isEnabled());
        const auto westItem=list->findItems(west,Qt::MatchExactly).value(0);
        QVERIFY(westItem);
        const auto row=list->visualItemRect(westItem).center();
        QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,row);
        QCOMPARE(list->currentItem(),westItem);
        QVERIFY(details->text().contains(west) && details->text().contains(QStringLiteral("1:12000")));
        QVERIFY(locate->isEnabled());
        QVERIFY(map->nativeView()==full);
        QTest::mouseDClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,row);
        QTest::keyClick(list,Qt::Key_Return);
        QVERIFY(map->nativeView()==full);

        QTest::mouseClick(locate,Qt::LeftButton);
        QVERIFY(!catalog->isVisible());
        const auto located=map->nativeView();
        QVERIFY(located.worldPixels>full.worldPixels);
        QVERIFY(std::abs((located.centerX-.5)*360+76.6)<.05);

        QTest::mouseClick(openCatalog,Qt::LeftButton);
        const auto adjacent=list->findItems(east,Qt::MatchExactly).value(0);
        QVERIFY(adjacent);
        QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualItemRect(adjacent).center());
        QVERIFY(details->text().contains(east));
        QVERIFY(map->nativeView()==located);

        // 同目录重载应恢复属性选择与主动定位，二者可以来自不同的图幅。
        window.openDirectory(directory);
        QTRY_VERIFY_WITH_TIMEOUT(details->text().contains(east) && locate->isEnabled(),30000);
        QCOMPARE(list->currentItem()->text(0),east);
        QVERIFY(map->nativeView()==located);
        QTest::mouseClick(overview,Qt::LeftButton);
        QVERIFY(!locate->isEnabled());
        QVERIFY(map->nativeView()==full);
    }

    // 用截图中的沿岸单元验证启动菜单，并在同一相机比较全量文字与避让后的实际画面。
    void coastalOverviewDefaults()
    {
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* standard=window.findChild<QAction*>("displayCategory1");
        auto* other=window.findChild<QAction*>("displayCategory2");
        auto* avoid=window.findChild<QAction*>("declutterText");
        QVERIFY(map && standard && other && avoid);
        QVERIFY(standard->isChecked() && avoid->isChecked());
        QVERIFY(map->depthDisplaySettings().showSoundings);
        map->setFixedSize(800,600);
        window.show();
        const QDir fixtures(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        window.openDirectory(fixtures.filePath("US3MD1AA/ENC_ROOT/US3MD1AA"));
        auto* canvas=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(published(canvas,{coast}),15000);
        const auto camera=map->nativeView();
        const auto initial=canvas->grabFramebuffer();
        QVERIFY(!initial.isNull() && hasWater(initial,enc::ColorScheme::Day));
        const auto output=qEnvironmentVariable("ENC_UI_FRAME_OUTPUT");
        if (!output.isEmpty()) QVERIFY2(initial.save(output,"PNG"),qPrintable(output));

        // 明显的深色笔迹用于验证渲染变化，同时用不变的相机排除缩放造成的差异。
        const auto darkPixels=[](const QImage& image) {
            int count=0;
            for (int y=0;y<image.height();++y)
                for (int x=0;x<image.width();++x) {
                    const auto pixel=image.pixel(x,y);
                    if (std::max({qRed(pixel),qGreen(pixel),qBlue(pixel)})<64) ++count;
                }
            return count;
        };
        other->trigger();
        avoid->trigger();
        const auto crowded=canvas->grabFramebuffer();
        QCOMPARE(crowded.size(),initial.size());
        QVERIFY(other->isChecked() && !avoid->isChecked());
        const auto crowdedInk=darkPixels(crowded);
        const auto initialInk=darkPixels(initial);
        QVERIFY(initialInk<crowdedInk);

        avoid->trigger();
        const auto decluttered=canvas->grabFramebuffer();
        QCOMPARE(decluttered.size(),initial.size());
        const auto declutteredInk=darkPixels(decluttered);
        QVERIFY(declutteredInk<crowdedInk);
        standard->trigger();
        QVERIFY(standard->isChecked() && avoid->isChecked());
        QVERIFY(canvas->grabFramebuffer()==initial);
        QVERIFY(map->nativeView()==camera);
        qInfo() << "US3MD1AA overview scale" << camera.scaleDenominator
                << "dark pixels standard/other/other with declutter" << initialInk << crowdedInk << declutteredInk;
    }

    // 用实图复现连续拖动和滚轮。同步读取画布时，后台新帧尚未在 GUI 线程发布。
    void navigationPreview()
    {
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        QVERIFY(map);
        map->setFixedSize(800,600);
        window.show();
        const QDir fixtures(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        window.openDirectory(fixtures.filePath("US3MD1AA/ENC_ROOT/US3MD1AA"));
        auto* canvas=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(published(canvas,{coast}),15000);
        const auto settled=canvas->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QVERIFY(hasWater(settled,enc::ColorScheme::Day));
        const auto reference=map->nativeView();
        const auto ratio=canvas->devicePixelRatioF();
        const QPoint offset(96,48);
        const QPointF anchor=map->rect().center();
        const auto moved=anchor+QPointF(offset)/ratio;
        std::optional<QPointF> hit;
        for (int y=80;y<map->height()-80 && !hit;y+=16) {
            for (int x=80;x<map->width()-120 && !hit;x+=16) {
                const QPointF pixel(x,y);
                if (!map->featuresAt(pixel).empty()) hit=pixel;
            }
        }
        QVERIFY(hit.has_value());

        QMouseEvent press(QEvent::MouseButtonPress,anchor,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent drag(QEvent::MouseMove,moved,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,moved,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QCoreApplication::sendEvent(map,&press);
        QCoreApplication::sendEvent(map,&drag);
        const auto panned=canvas->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(panned.size(),settled.size());
        QVERIFY(canvas->property("nativePreviewActive").toBool());
        QVERIFY(!canvas->property("nativeReady").toBool());
        QVERIFY(map->featuresAt(*hit+QPointF(offset)/ratio).empty());
        // 整块重合区连同文字一起平移，新露出的两条边为无数据色。
        const QSize overlap(settled.width()-offset.x(),settled.height()-offset.y());
        const auto previous=settled.copy(QRect(QPoint{},overlap));
        const auto reused=panned.copy(QRect(offset,overlap));
        QCOMPARE(residual(previous,reused,previous.rect()).aboveOne,0);
        const auto nodata=enc::colorRgb(enc::ColorScheme::Day,enc::ChartColor::NODTA);
        const auto background=qRgb(nodata[0],nodata[1],nodata[2]);
        QImage solid(panned.size(),QImage::Format_RGB32);
        solid.fill(background);
        QCOMPARE(residual(solid,panned,QRect(0,0,offset.x(),panned.height())).aboveOne,0);
        QCOMPARE(residual(solid,panned,QRect(0,0,panned.width(),offset.y())).aboveOne,0);

        QCoreApplication::sendEvent(map,&release);
        QWheelEvent wheel(anchor,map->mapToGlobal(anchor.toPoint()),{},QPoint(0,-240),
                          Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(map,&wheel);
        const auto camera=map->nativeView();
        const auto zoomed=canvas->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(zoomed.size(),settled.size());
        QVERIFY(camera.worldPixels<reference.worldPixels);
        QVERIFY(canvas->property("nativePreviewActive").toBool());
        QVERIFY(!canvas->property("nativeReady").toBool());
        QVERIFY(hasWater(zoomed,enc::ColorScheme::Day));

        // 将缩小后的地理位置逆投影回上一幅完整帧，只在平坦色块比较，容许 GL 线性滤波。
        const auto step=reference.worldPixels/camera.worldPixels;
        const auto sourceOrigin=QPointF(reference.width/2+(camera.centerX-reference.centerX)*reference.worldPixels,
                                        reference.height/2+(camera.centerY-reference.centerY)*reference.worldPixels)
                                -QPointF(camera.width,camera.height)*step/2;
        int checked=0;
        for (int y=4;y<zoomed.height();y+=12) for (int x=4;x<zoomed.width();x+=12) {
            const auto source=sourceOrigin+QPointF(x+.5,y+.5)*step;
            const auto pixel=source.toPoint();
            const auto area=QRect(pixel-QPoint(2,2),QSize(5,5));
            if (!settled.rect().contains(area)) continue;
            const auto expected=settled.pixel(pixel);
            if (expected==background) continue;
            bool flat=true;
            for (int row=area.top();row<=area.bottom() && flat;++row)
                for (int col=area.left();col<=area.right() && flat;++col)
                    flat=settled.pixel(col,row)==expected;
            if (!flat) continue;
            const auto actual=zoomed.pixel(x,y);
            QVERIFY(std::max({std::abs(qRed(actual)-qRed(expected)),std::abs(qGreen(actual)-qGreen(expected)),
                              std::abs(qBlue(actual)-qBlue(expected))})<=1);
            ++checked;
        }
        QVERIFY(checked>=50);
        QTRY_VERIFY_WITH_TIMEOUT(published(canvas,{coast}),15000);
        QVERIFY(!canvas->property("nativePreviewActive").toBool());
        QVERIFY(map->nativeView()==camera);

        auto* show=window.findChild<QAction*>("dayChartAction");
        QVERIFY(show && show->isChecked());
        show->trigger();
        QVERIFY(!show->isChecked());
        QCoreApplication::sendEvent(map,&wheel);
        QVERIFY(!hasWater(canvas->grabFramebuffer(),enc::ColorScheme::Day));
        QVERIFY(!canvas->property("nativePreviewActive").toBool());
    }

    void normalNavigation()
    {
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* tree=window.findChild<QTreeWidget*>();
        auto* show=window.findChild<QAction*>("dayChartAction");
        auto* schemes=window.findChild<QComboBox*>("chartColorScheme");
        auto* hits=window.findChild<QComboBox*>("pickedObjects");
        QVERIFY(map && tree && show && schemes && hits);
        map->setFixedSize(800,600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(),3,30000);
        QTRY_VERIFY_WITH_TIMEOUT(map->findChild<QOpenGLWidget*>("nativeChartCanvas"),30000);
        QPointer<QOpenGLWidget> gl=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(published(gl,{coast}),30000);
        QVERIFY(gl->isValid());
        QVERIFY(!map->findChild<QWidget*>("gpuMapCanvas"));

        map->setView({-76.579,39.221},12000.);
        QTRY_VERIFY_WITH_TIMEOUT(gl->property("nativeReady").toBool() &&
                                gl->property("nativeCells").toStringList().contains(west),30000);
        map->setView({-76.575,39.224},20000.);
        QTRY_VERIFY_WITH_TIMEOUT(published(gl,{west,east,coast}),30000);
        const auto day=readColor(*gl);
        qInfo() << "day frame" << day.size() << day.pixelColor(day.rect().center())
                << gl->property("nativeError") << gl->property("nativeCells");
        QVERIFY(hasWater(day,enc::ColorScheme::Day));
        schemes->setCurrentIndex(schemes->findData(static_cast<int>(enc::ColorScheme::Night)));
        QTRY_VERIFY_WITH_TIMEOUT(hasWater(readColor(*gl),enc::ColorScheme::Night) &&
                                 published(gl,{west,east,coast}),30000);

        show->trigger();
        QVERIFY(!show->isChecked());
        QTRY_VERIFY_WITH_TIMEOUT(gl && !gl->property("nativeReady").toBool() && gl->property("nativeCells").toStringList().empty(),10000);
        QVERIFY(map->featuresAt(map->rect().center()).empty());
        // 在全览检查真正的原生轮廓像素，以区别只清除详图而未绘制覆盖的情况。
        schemes->setCurrentIndex(schemes->findData(static_cast<int>(enc::ColorScheme::Day)));
        map->fitAll();
        const auto hasBoundary=[&] {
            const auto frame=readColor(*gl);
            for (int y=0;y<frame.height();++y)
                for (int x=0;x<frame.width();++x) {
                    const auto ink=frame.pixelColor(x,y);
                    if (std::abs(ink.red()-38)<=1 && std::abs(ink.green()-100)<=1 &&
                        std::abs(ink.blue()-120)<=1) return true;
                }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasBoundary(),10000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,map->rect().center());
        QCOMPARE(hits->count(),0);
        map->setView({-76.575,39.224},20000.);
        show->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(published(map->findChild<QOpenGLWidget*>("nativeChartCanvas"),{west,east,coast}),30000);
        // 沉船验收重放全量图示，允许拾取标准显示过滤的记录。
        auto* other=window.findChild<QAction*>("displayCategory2");
        QVERIFY(other);
        other->trigger();
        map->setView({-76.5779364,39.2159234},6000.);
        const auto anchor=QPoint(map->width()/2,map->height()/2);
        QTRY_VERIFY_WITH_TIMEOUT(wreckAt(*map,anchor),30000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,anchor);
        QVERIFY(hits->findText(QStringLiteral("^WRECKS.*#352$"),Qt::MatchRegularExpression)>=0);
        QVERIFY(!map->findChild<QWidget*>("gpuMapCanvas"));
    }

    // 对覆盖内三个实际区域逐像素检查。可用 ENC_UI_FRAME_OUTPUT 导出本次主窗口附件以复验。
    void ordinaryFramebuffer()
    {
        using namespace enc::reference;
        const auto root=referenceMetadata();
        const auto camera=root["camera"].toObject();
        const QSize physical(integer(camera,"width",1,10000),integer(camera,"height",1,10000));
        const double ppm=number(camera,"viewScalePpm",.000001,1000);
        const double widthMm=number(camera,"displayWidthMM",1,10000);
        const double density=number(camera,"monitorWidthPixels",1,64000)/widthMm;
        auto settings=displaySettings(root["display"].toObject());
        settings.declutterText=flag(root["display"].toObject(),"declutterText");
        settings.displayPixelsPerMm=density;
        settings.displayWidthMm=widthMm;
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* objects=window.findChild<QComboBox*>("pickedObjects");
        auto* properties=window.findChild<QTableWidget*>("featureProperties");
        QVERIFY(map && objects && properties);
        window.show();
        const auto ratio=map->devicePixelRatioF();
        map->setFixedSize(qRound(physical.width()/ratio),qRound(physical.height()/ratio));
        const auto directory=QDir(QStringLiteral(ENC_QUILT_FIXTURE_DIR)).filePath("ENC_ROOT/US5BALBA");
        map->setDepthDisplaySettings(settings);
        window.openDirectory(directory);
        QTRY_VERIFY_WITH_TIMEOUT(map->findChild<QOpenGLWidget*>("nativeChartCanvas"),30000);
        auto* gl=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(published(gl,{west}),30000);
        const enc::GeoPoint center{number(camera,"centerLon",-180,180),number(camera,"centerLat",-85,85)};
        map->setDepthDisplaySettings(settings);
        map->setNativeViewPixels(center,2*pi*6378137.*.9996*ppm,number(camera,"scaleDenominator",1,1.e9),density);
        const QPoint centerPixel(qRound(camera.value("centerX").toDouble()/ratio),qRound(camera.value("centerY").toDouble()/ratio));
        QTRY_VERIFY_WITH_TIMEOUT(gl->property("nativeReady").toBool() && wreckAt(*map,centerPixel),30000);
        QTest::mouseClick(map,Qt::LeftButton,Qt::NoModifier,centerPixel);
        const auto wreck=QRegularExpression(QStringLiteral("^WRECKS.*#352$"));
        const int hit=objects->findText(wreck.pattern(),Qt::MatchRegularExpression);
        QVERIFY2(hit>=0,"WRECKS #352 not reported by the ordinary inspector");
        objects->setCurrentIndex(hit);
        QCOMPARE(propertyRow(*properties,tr("来源单元")),west);
        QCOMPARE(propertyRow(*properties,tr("记录号 RCID")),QStringLiteral("352"));

        const auto v=map->nativeView();
        const double pixels=2*pi*6378137.*.9996*ppm;
        const double expectedX=.5+center.lon/360.+(physical.width()%2)*.5/pixels;
        const double expectedY=.5-std::asinh(std::tan(center.lat*pi/180.))/(2*pi)+(physical.height()%2)*.5/pixels;
        QVERIFY(std::abs(v.centerX-expectedX)*pixels < .0001);
        QVERIFY(std::abs(v.centerY-expectedY)*pixels < .0001);
        QCOMPARE(v.worldPixels,pixels);
        QCOMPARE(v.scaleDenominator,number(camera,"scaleDenominator",1,1.e9));
        QCOMPARE(v.width,double(physical.width())); QCOMPARE(v.height,double(physical.height()));
        qInfo() << "window and build metrics" << gl->logicalDpiX() << ratio
                << gl->screen()->geometry() << gl->screen()->physicalSize() << density;
        QJsonArray bits;
        const auto actual=readColor(*gl,&bits);
        qInfo() << "window channel bits" << bits;
        QCOMPARE(bits,camera.value("colorBits").toArray());
#ifdef _WIN32
        qInfo().noquote() << "Windows font smoothing" << QString::fromStdString(windowsFontSmoothingJson());
#endif
        const auto qtRead=gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        const QImage reference(QFINDTESTDATA("data/portrayal-reference/us5balba-352-opencpn-gl.png"));
        QCOMPARE(actual.size(),physical); QCOMPARE(reference.size(),physical);
        const auto output=qEnvironmentVariable("ENC_UI_FRAME_OUTPUT");
        if (!output.isEmpty()) QVERIFY2(actual.save(output,"PNG"),qPrintable(output));
        const std::pair<const char*,QRect> regions[]{
            {"wreck #352",{1024,575,74,54}},{"shoreline",{956,586,60,30}},{"depth area",{906,860,65,65}}
        };
        int differentPixels=0, qtDifferentPixels=0;
        for (const auto& region : regions) {
            const auto r=residual(reference,actual,region.second);
            const auto qtResult=residual(reference,qtRead,region.second);
            qInfo() << "Qt grab rgbDifferent" << qtResult.exact << "aboveOne" << qtResult.aboveOne;
            qInfo() << region.first << region.second << "rgbDifferent" << r.exact
                    << "aboveOne" << r.aboveOne << "maxChannelDelta" << r.maximum;
            differentPixels+=r.exact;
            qtDifferentPixels+=qtResult.exact;
        }
        QCOMPARE(differentPixels,0);
        QCOMPARE(qtDifferentPixels,0);
    }

    // 上下文有效、目录成功解析但符号图集缺失时，错误必须从普通窗口传到用户。
    void missingSymbols()
    {
        if (!qEnvironmentVariableIsSet("ENC_UI_MISSING_SYMBOLS_CHILD")) {
            QTemporaryDir missing;
            QVERIFY(missing.isValid());
            auto env=QProcessEnvironment::systemEnvironment();
            env.insert("ENC_S52_DATA_DIR",missing.path());
            env.insert("ENC_UI_MISSING_SYMBOLS_CHILD","1");
            runChild("missingSymbols",env);
            return;
        }
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* tree=window.findChild<QTreeWidget*>();
        auto* status=window.findChild<QLabel*>("dayChartStatus");
        QVERIFY(map && tree && status);
        window.show();
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(),3,30000);
        auto* gl=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QVERIFY(gl && gl->isValid());
        QTRY_VERIFY_WITH_TIMEOUT(!gl->property("nativeError").toString().isEmpty() &&
                                 status->text().contains(gl->property("nativeError").toString()),30000);
        QVERIFY(!gl->property("nativeReady").toBool());
        QVERIFY(gl->property("nativeCells").toStringList().empty());
        QVERIFY(!status->text().contains(tr("正在显示")));
        QVERIFY(map->featuresAt(map->rect().center()).empty());
    }

    // Qt minimal 平台不提供 OpenGL 上下文。这个实际异常由独立进程验证，不注入伪造的 GL 状态。
    void unavailableOpenGl()
    {
        if (QGuiApplication::platformName()!="minimal") {
            auto env=QProcessEnvironment::systemEnvironment();
            env.insert("QT_QPA_PLATFORM","minimal");
            runChild("unavailableOpenGl",env);
            return;
        }
        MainWindow window;
        auto* map=window.findChild<MapView*>();
        auto* show=window.findChild<QAction*>("dayChartAction");
        auto* status=window.findChild<QLabel*>("dayChartStatus");
        auto* stats=window.findChild<QLabel*>("viewportStats");
        QVERIFY(map && show && status && stats);
        window.show();
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        QTRY_VERIFY_WITH_TIMEOUT(map->findChild<QOpenGLWidget*>("nativeChartCanvas"),15000);
        QPointer<QOpenGLWidget> gl=map->findChild<QOpenGLWidget*>("nativeChartCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(!stats->text().isEmpty(),30000);
        QTRY_VERIFY_WITH_TIMEOUT(gl && !gl->property("nativeError").toString().isEmpty() &&
                                 status->text().contains(gl->property("nativeError").toString()),15000);
        QVERIFY(!gl->isValid());
        QVERIFY(!gl->property("nativeReady").toBool());
        QVERIFY(gl->property("nativeCells").toStringList().empty());
        QVERIFY(!status->text().contains(tr("正在显示")));
        QVERIFY(!map->findChild<QWidget*>("gpuMapCanvas"));
        QVERIFY(map->featuresAt(map->rect().center()).empty());
        show->trigger();
        QVERIFY(!show->isChecked());
        QVERIFY(!gl || !gl->property("nativeReady").toBool());
    }
};

QTEST_MAIN(NativeMainWindowTest)
#include "native_main_window_test.moc"
