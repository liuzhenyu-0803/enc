// Qt 参考场景共用的宿主窗口、图层开关、相机复位与要素点选。
#include "overlay_scene.h"
#include "overlay_canvas.h"
#include "senc_build_settings.h"
#include <enc/day_chart.h>
#include <enc/gl/chart_base.h>
#include <enc/qt/native_objects.h>
#include <enc/gl/chart_layer.h>
#include <enc/qt/native_resources.h>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <array>

#include <QCheckBox>
#include <QComboBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace {
using ChartSymbols = std::shared_ptr<const enc::gl::HazardSymbols>;

// 完整原生场景按需在准备线程读取配色资源，到达后图集、面色和注记一起切换。
void bindChartPalette(QComboBox& menu, OverlayCanvas& canvas, QLabel& status,
                      QThreadPool& workers, ChartSymbols day)
{
    struct Cache { std::array<ChartSymbols,3> symbols; int current=0; };
    auto cache=std::make_shared<Cache>();
    cache->symbols[0]=std::move(day);
    QObject::connect(&menu,QOverload<int>::of(&QComboBox::currentIndexChanged),&canvas,
        [cache,&menu,&canvas,&status,&workers](int index) {
        if (index<0 || index>=int(cache->symbols.size())) return;
        const auto scheme=static_cast<enc::ColorScheme>(index);
        if (cache->symbols[index]) {
            canvas.setChartPalette(scheme,cache->symbols[index]);
            cache->current=index;
            return;
        }
        using Result=std::pair<ChartSymbols,QString>;
        menu.setEnabled(false);
        auto* watcher=new QFutureWatcher<Result>(&canvas);
        QObject::connect(watcher,&QFutureWatcherBase::finished,&canvas,[=,&menu,&canvas,&status] {
            const auto result=watcher->result();
            watcher->deleteLater();
            menu.setEnabled(true);
            if (!result.first) {
                const QSignalBlocker block(&menu);
                menu.setCurrentIndex(cache->current);
                status.setText(QObject::tr("无法读取海图配色：%1").arg(result.second));
                return;
            }
            cache->symbols[index]=result.first;
            cache->current=index;
            canvas.setChartPalette(scheme,result.first);
        });
        watcher->setFuture(QtConcurrent::run(&workers,[scheme]() -> Result {
            try {
                return {std::make_shared<enc::gl::HazardSymbols>(enc::gl::HazardSymbols::load(
                    enc::qt::portrayalDataDirectory(),scheme)),{}};
            } catch (const std::exception& e) { return {{},QString::fromUtf8(e.what())}; }
        }));
    });
}
}

// 初始化相机所在的宿主窗口及底部说明、命中反馈。
OverlayScene::OverlayScene(enc::qt::OverlayProjection projection, Kind kind, double scale, QWidget* parent)
    : QDialog(parent), projection_(projection), kind_(kind), initialScale_(scale),
      cancelled_(std::make_shared<std::atomic_bool>(false))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("overlayScene");
    resize(930, 670);
    layout_ = new QVBoxLayout(this);
    bar_ = new QHBoxLayout;
    visible_ = new QCheckBox(tr("显示海图层"), this);
    visible_->setObjectName("overlayVisible");
    visible_->setChecked(true);
    bar_->addWidget(visible_);
    layout_->addLayout(bar_);
    legend_ = new QLabel(this);
    legend_->setWordWrap(true);
    layout_->addWidget(legend_);
    hit_ = new QLabel(this);
    hit_->setObjectName("overlayHit");
    hit_->setTextFormat(Qt::PlainText);
    hit_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    hit_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hit_->setMinimumHeight(hit_->fontMetrics().height());
    layout_->addWidget(hit_);
    connect(visible_, &QCheckBox::toggled, this, [this](bool visible) {
        if (canvas_)
            canvas_->setLayerVisible(visible);
    });
    // 关闭窗口时立即作废旧请求，无需等待 Qt 延迟销毁窗口。
    connect(this, &QDialog::finished, this, [this] {
        cancelled_->store(true);
        if (canvas_)
            canvas_->setLayerVisible(false);
    });
}

// 单幅窗口在后台读取完成后才创建画布并启用交互。
OverlayScene::OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, enc::qt::OverlayProjection projection,
                           QThreadPool& workers, QWidget* parent)
    : OverlayScene(projection, Kind::Single, scale, parent)
{
    const bool mercator = projection == enc::qt::OverlayProjection::WebMercator;
    setWindowTitle(mercator ? tr("Web Mercator · 港图三点对照") : tr("底图叠加 · 沉船 #352"));
    visible_->setEnabled(false);
    auto* reset = new QPushButton(mercator ? tr("定位三个控制点") : tr("定位沉船"), this);
    reset->setEnabled(false);
    bar_->addWidget(reset);
    bar_->addStretch();
    bar_->addWidget(new QLabel(tr("%1  ·  第 %2 版  ·  更新 %3")
        .arg(QString::fromStdString(cell.id)).arg(cell.edition).arg(cell.update), this));
    auto* progress = new QLabel(tr("正在读取海图…"), this);
    progress->setAlignment(Qt::AlignCenter);
    layout_->insertWidget(1, progress, 1);
    legend_->setText(mercator
        ? tr("底图刻度：红色为沉船 #352，绿色为 12 号灯浮标，紫色为 15.2 米安全等深线。关闭海图可看十字标位。")
        : tr("红色刻度标记底图控制点 %1°W，%2°N。拖动平移，滚轮缩放，点击查看海图要素。")
              .arg(-anchor.lon, 0, 'f', 7).arg(anchor.lat, 0, 'f', 7));
    connect(reset, &QPushButton::clicked, this, &OverlayScene::resetView);
    using Read = std::pair<std::shared_ptr<const enc::qt::ChartOverlay>, std::string>;
    auto* watcher = new QFutureWatcher<Read>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=] {
        watcher->deleteLater();
        if (cancelled_->load())
            return;
        const auto result = watcher->result();
        if (!result.first) {
            progress->setText(tr("无法读取海图：%1").arg(QString::fromStdString(result.second)));
            return;
        }
        canvas_ = new OverlayCanvas(result.first, anchor, scale, projection, hit_, this);
        layout_->insertWidget(1, canvas_, 1);
        delete progress;
        visible_->setEnabled(true);
        reset->setEnabled(true);
    });
    watcher->setFuture(QtConcurrent::run(&workers, [cell, projection, build=sencBuildSettings(*this), token = cancelled_]() -> Read {
        const auto chart = enc::readDayChart(cell, [token] { return token->load(); },build);
        if (!chart.error.empty() || token->load())
            return {nullptr, chart.error};
        return {std::make_shared<enc::qt::ChartOverlay>(cell, chart, projection), {}};
    }));
}

// 总览与接缝共享同一目录、宿主相机和后台解码缓存。
OverlayScene::OverlayScene(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale,
                           QThreadPool& workers, QWidget* parent)
    : OverlayScene(enc::qt::OverlayProjection::WebMercator, Kind::Quilt, scale, parent)
{
    setWindowTitle(tr("Web Mercator · 多图幅海图叠加"));
    auto* overview = new QPushButton(tr("沿岸总览"), this);
    overview->setObjectName("quiltOverview");
    bar_->addWidget(overview);
    auto* seam = new QPushButton(tr("港图接缝"), this);
    seam->setObjectName("quiltSeam");
    bar_->addWidget(seam);
    bar_->addStretch();
    auto* status = new QLabel(this);
    status->setObjectName("quiltFrameStatus");
    status->setTextFormat(Qt::PlainText);
    layout_->insertWidget(1, status);
    canvas_ = new OverlayCanvas(std::move(catalog), anchor, scale, workers, hit_, status, this);
    layout_->insertWidget(1, canvas_, 1);
    legend_->setText(tr("底图刻度由西向东标出红色西港、绿色东港；北侧紫色标出沿岸图。"
                        "在港图接缝点击三处标位可查看来源图幅。拖动平移，滚轮缩放。"));
    connect(overview, &QPushButton::clicked, this, [this] { canvas_->resetCamera(initialScale_); });
    connect(seam, &QPushButton::clicked, this, [this] { canvas_->resetCamera(20000); });
}

// 同一真实水域和沉船交给原生 GL 与独立的 Qt 参考绘图；相机始终由窗口持有。
OverlayScene::OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, QThreadPool& workers,
                           QWidget* parent, Kind kind)
    : OverlayScene(enc::qt::OverlayProjection::WebMercator, kind, scale, parent)
{
    const bool harborBase = kind == Kind::NativeBase;
    const bool hazards = kind == Kind::NativeHazards;
    const bool fullChart=kind==Kind::NativeChart;
    const bool complete=hazards || fullChart;
    setWindowTitle(fullChart ? tr("原生 OpenGL · 巴尔的摩港完整海图") : hazards ? tr("原生 OpenGL · 安全设置与水下危险物") : harborBase ? tr("原生 OpenGL · 港图水深、陆地与岸线") : tr("原生 OpenGL · 水深区与沉船"));
    visible_->setEnabled(false);
    auto* backend = new QComboBox(this);
    backend->setObjectName("nativeBackend");
    backend->addItems({tr("原生 OpenGL"), tr("QPainter 对照")});
    backend->setEnabled(false);
    bar_->addWidget(backend);
    auto* reset = new QPushButton(tr("定位沉船"), this);
    reset->setObjectName("nativeReset");
    reset->setEnabled(false);
    bar_->addWidget(reset);
    QComboBox* palette=nullptr;
    if (complete) {
        auto* contour = new QDoubleSpinBox(this);
        auto* depth = new QDoubleSpinBox(this);
        for (auto* input : {contour,depth}) {
            input->setRange(0,10000);
            input->setValue(10);
            input->setSuffix(tr(" 米"));
        }
        bar_->addWidget(new QLabel(tr("安全等深线"),this));
        bar_->addWidget(contour);
        bar_->addWidget(new QLabel(tr("安全水深"),this));
        bar_->addWidget(depth);
        const auto change = [=] { if (canvas_) canvas_->setSafety(contour->value(),depth->value()); };
        connect(contour,QOverload<double>::of(&QDoubleSpinBox::valueChanged),this,change);
        connect(depth,QOverload<double>::of(&QDoubleSpinBox::valueChanged),this,change);
        if (fullChart) {
            palette=new QComboBox(this);
            palette->setObjectName("nativePalette");
            palette->setAccessibleName(tr("海图配色"));
            palette->addItems({tr("日间"),tr("黄昏"),tr("夜间")});
            palette->setEnabled(false);
            bar_->addWidget(palette);
            auto* meta=new QCheckBox(tr("元对象"),this);
            meta->setObjectName("nativeShowMeta");
            bar_->addWidget(meta);
            connect(meta,&QCheckBox::toggled,this,[this](bool enabled){if (canvas_) canvas_->setShowMeta(enabled);});
            auto* soundings=new QCheckBox(tr("测深点"),this);
            soundings->setObjectName("nativeSoundings");
            bar_->addWidget(soundings);
            connect(soundings,&QCheckBox::toggled,this,[this](bool enabled){if (canvas_) canvas_->setSoundings(enabled);});
        }
        contour->setObjectName("hazardContour");
        depth->setObjectName("hazardDepth");
    }
    bar_->addStretch();
    bar_->addWidget(new QLabel(tr("%1 · 第 %2 版 · 更新 %3")
        .arg(QString::fromStdString(cell.id)).arg(cell.edition).arg(cell.update), this));
    auto* status = new QLabel(tr("正在读取海图…"), this);
    status->setObjectName("nativeFrameStatus");
    status->setTextFormat(Qt::PlainText);
    // 长驱动名不挤压画布；在两个后端间切换时相机和画布尺寸完全相同。
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout_->insertWidget(1, status);
    legend_->setText(fullChart ? tr("点击物标查看海图单元和记录号。拖动平移，滚轮缩放。") : hazards ? tr("水下岩礁 #114 在西，沉船 #113 在东。调整两个安全值或点击海图查看源记录。") : harborBase ? tr("显示单元内的水深区、陆地、岸线与等深线。拖动平移，滚轮缩放。")
                               : tr("水深区 DEPARE #373、3.1 米沉船 WRECKS #352。关闭海图层可查看底图上的沉船标位。"));
    connect(reset, &QPushButton::clicked, this, &OverlayScene::resetView);
    connect(backend, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (canvas_)
            canvas_->setNativeBackend(index == 0);
    });
    // 工作线程发布完整对象后，界面线程才创建上下文并上传 GPU 数据。
    struct Prepared {
        std::shared_ptr<const enc::qt::ChartOverlay> reference;
        std::shared_ptr<const enc::qt::NativeObjects> native;
        std::shared_ptr<const enc::gl::ChartBase> base;
        QString error;
        std::shared_ptr<enc::gl::ChartLayer> layer;
        std::shared_ptr<const enc::gl::HazardSymbols> symbols;
    };
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=,&workers] {
        watcher->deleteLater();
        if (cancelled_->load())
            return;
        const auto result = watcher->result();
        if (!result.native && !result.base && !result.layer) {
            status->setProperty("error", result.error);
            status->setText(tr("无法准备海图：%1").arg(result.error));
            status->setToolTip(result.error);
            return;
        }
        canvas_ = new OverlayCanvas(result.reference, result.native, anchor, scale, hit_, status, this, result.base, result.layer, result.symbols, cell.id);
        if (complete) canvas_->setSafety(findChild<QDoubleSpinBox*>("hazardContour")->value(),
                                       findChild<QDoubleSpinBox*>("hazardDepth")->value());
        if (fullChart) {
            canvas_->setSoundings(findChild<QCheckBox*>("nativeSoundings")->isChecked());
            canvas_->setShowMeta(findChild<QCheckBox*>("nativeShowMeta")->isChecked());
            bindChartPalette(*palette,*canvas_,*status,workers,result.symbols);
            palette->setEnabled(true);
        }
        layout_->insertWidget(1, canvas_, 1);
        visible_->setEnabled(true);
        backend->setEnabled(true);
        reset->setEnabled(true);
    });
    watcher->setFuture(QtConcurrent::run(&workers, [cell, harborBase, complete, build=sencBuildSettings(*this), token = cancelled_]() -> Prepared {
        try {
            const auto chart = enc::readDayChart(cell, [token] { return token->load(); },build);
            if (token->load() || !chart.error.empty())
                return {{}, {}, {}, QString::fromStdString(chart.error)};
            if (complete) {
                Prepared result;
                result.reference=std::make_shared<enc::qt::ChartOverlay>(cell,chart,enc::qt::OverlayProjection::WebMercator);
                result.layer=std::make_shared<enc::gl::ChartLayer>(cell,chart);
                result.symbols=std::make_shared<enc::gl::HazardSymbols>(enc::gl::HazardSymbols::load(
                    enc::qt::portrayalDataDirectory(),enc::ColorScheme::Day));
                return result;
            }
            if (harborBase) {
                enc::DayChart reference;
                reference.features = chart.features;
                reference.seabedEdges = chart.seabedEdges;
                reference.objects = chart.objects;
                return {std::make_shared<enc::qt::ChartOverlay>(cell,reference,enc::qt::OverlayProjection::WebMercator),
                        {}, std::make_shared<enc::gl::ChartBase>(cell,chart), {}};
            }
            const auto selected = enc::qt::selectNativeObjects(chart, 373, 352);
            const auto settings = OverlayCanvas::referenceSettings();
            return {std::make_shared<enc::qt::ChartOverlay>(cell, selected, enc::qt::OverlayProjection::WebMercator),
                    std::make_shared<enc::qt::NativeObjects>(enc::qt::buildNativeObjects(cell, selected, 373, 352, settings)), {}, {}};
        } catch (const std::exception& e) {
            return {{}, {}, {}, QString::fromUtf8(e.what())};
        }
    }));
}

// 停止已失去窗口的读取，工作线程仅访问自己的输入快照。
OverlayScene::~OverlayScene()
{
    cancelled_->store(true);
}

// 重新打开场景和定位按钮复用同一规则。
void OverlayScene::resetView()
{
    visible_->setChecked(true);
    if (canvas_)
        canvas_->resetCamera(initialScale_);
}
