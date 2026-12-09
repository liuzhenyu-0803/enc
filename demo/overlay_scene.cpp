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
OverlayScene::OverlayScene(Kind kind, double scale, QWidget* parent)
    : QDialog(parent), kind_(kind), initialScale_(scale),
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

// 总览与接缝共享同一目录、宿主相机和后台解码缓存。
OverlayScene::OverlayScene(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale,
                           QThreadPool& workers, QWidget* parent)
    : OverlayScene(Kind::Quilt, scale, parent)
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
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    status->setTextFormat(Qt::PlainText);
    layout_->insertWidget(1, status);
    canvas_ = new OverlayCanvas(std::move(catalog), anchor, scale, workers, hit_, status, this);
    layout_->insertWidget(1, canvas_, 1);
    legend_->setText(tr("底图刻度由西向东标出红色西港、绿色东港；北侧紫色标出沿岸图。"
                        "在港图接缝点击三处标位可查看来源图幅。拖动平移，滚轮缩放。"));
    connect(overview, &QPushButton::clicked, this, [this] { canvas_->resetCamera(initialScale_); });
    connect(seam, &QPushButton::clicked, this, [this] { canvas_->resetCamera(20000); });
}

// 单幅场景共享原生绘制和点选；宿主独立提供对照点以及可拖动的底图。
OverlayScene::OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, QThreadPool& workers,
                           QWidget* parent, Kind kind)
    : OverlayScene(kind, scale, parent)
{
    const bool harborBase = kind == Kind::NativeBase;
    const bool hazards = kind == Kind::NativeHazards;
    const bool fullChart=kind==Kind::NativeChart;
    const bool complete=hazards || fullChart;
    const bool single = kind == Kind::Single || kind == Kind::ThreeControls;
    const bool controls = kind == Kind::ThreeControls;
    setWindowTitle(controls ? tr("Web Mercator · 港图三点对照") : single ? tr("底图叠加 · 沉船 #352") : fullChart ? tr("原生 OpenGL · 巴尔的摩港完整海图") : hazards ? tr("原生 OpenGL · 安全设置与水下危险物") : harborBase ? tr("原生 OpenGL · 港图水深、陆地与岸线") : tr("原生 OpenGL · 水深区与沉船"));
    visible_->setEnabled(false);
    auto* reset = new QPushButton(controls ? tr("定位三个控制点") : tr("定位沉船"), this);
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
    // 驱动名不改变相机画布尺寸。
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout_->insertWidget(1, status);
    legend_->setText(controls ? tr("底图刻度：红色为沉船 #352，绿色为 12 号灯浮标，紫色为 15.2 米安全等深线。关闭海图可看十字标位。") :
                     single ? tr("红色十字标记沉船 #352。拖动平移，滚轮缩放，点击查看海图要素。") : fullChart ? tr("点击物标查看海图单元和记录号。拖动平移，滚轮缩放。") : hazards ? tr("水下岩礁 #114 在西，沉船 #113 在东。调整两个安全值或点击海图查看源记录。") : harborBase ? tr("显示单元内的水深区、陆地、岸线与等深线。拖动平移，滚轮缩放。")
                               : tr("水深区 DEPARE #373、3.1 米沉船 WRECKS #352。关闭海图层可查看底图上的沉船标位。"));
    connect(reset, &QPushButton::clicked, this, &OverlayScene::resetView);
    // 所有单幅场景只准备本次原生绘制用到的资源。
    struct Prepared {
        std::shared_ptr<const enc::gl::ChartBase> base;
        std::shared_ptr<enc::gl::ChartLayer> layer;
        ChartSymbols symbols;
        QString error;
    };
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=,&workers] {
        watcher->deleteLater();
        if (cancelled_->load())
            return;
        const auto result = watcher->result();
        if (!result.base && !result.layer) {
            status->setProperty("error", result.error);
            status->setText(tr("无法准备海图：%1").arg(result.error));
            status->setToolTip(result.error);
            return;
        }
        canvas_ = new OverlayCanvas(anchor, scale, controls ? OverlayBasemap::Marks::Chart : OverlayBasemap::Marks::Wreck,
                                    single, complete, hit_, status, this, result.base, result.layer, result.symbols, cell.id);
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
        reset->setEnabled(true);
    });
    watcher->setFuture(QtConcurrent::run(&workers, [cell, harborBase, kind, build=sencBuildSettings(*this), token=cancelled_]() -> Prepared {
        try {
            const auto chart = enc::readDayChart(cell, [token] { return token->load(); },build);
            if (token->load() || !chart.error.empty())
                return {{},{},{},QString::fromStdString(chart.error)};
            Prepared result;
            if (harborBase)
                result.base=std::make_shared<enc::gl::ChartBase>(cell,chart);
            else {
                result.layer = kind == Kind::Native
                    ? std::make_shared<enc::gl::ChartLayer>(cell,enc::qt::selectNativeObjects(chart,373,352))
                    : std::make_shared<enc::gl::ChartLayer>(cell,chart);
                result.symbols=std::make_shared<enc::gl::HazardSymbols>(enc::gl::HazardSymbols::load(
                    enc::qt::portrayalDataDirectory(),enc::ColorScheme::Day));
            }
            return result;
        } catch (const std::exception& e) {
            return {{},{},{},QString::fromUtf8(e.what())};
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
