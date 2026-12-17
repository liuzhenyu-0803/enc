// Qt 产品界面将目录、设置和要素面板叠在海图上，打开面板时相机保持原位。
#include "main_window.h"
#include "feature_inspector.h"
#include "simulation_overlay.h"
#include "simulation_panel.h"
#include <enc/gl/chart_base.h>
#include <enc/qt/map_view.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScroller>
#include <QShortcut>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
constexpr int edge=18;

// 点选标记属于界面，鼠标和触摸继续传入下面的海图。
class ChartPin final : public QWidget {
public:
    explicit ChartPin(QWidget* parent):QWidget(parent) {
        setFixedSize(30,30);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor("#102832"),4));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(15,15),10,10);
        painter.setPen(QPen(QColor("#86f5d3"),2));
        painter.drawEllipse(QPointF(15,15),10,10);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#102832"));
        painter.drawEllipse(QPointF(15,15),2,2);
    }
};

// 主控件的可访问名称由调用方提供，纯符号按钮也可通过键盘定位。
QPushButton* tabletButton(QWidget* parent,const QString& text,const char* name,const QString& accessible={}) {
    auto* button=new QPushButton(text,parent);
    button->setObjectName(name);
    button->setAccessibleName(accessible.isEmpty()?text:accessible);
    button->setToolTip(accessible);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

// 打开面板中的两个长列表时，触摸滑动区域只滚动其内容。
void enableScroll(QAbstractScrollArea* area)
{
    QScroller::grabGesture(area->viewport(),QScroller::TouchGesture);
}

// 全部产品窗体共用一套海图设备界面配色。
QString tabletStyle()
{
    return QStringLiteral(R"CSS(
QWidget#tabletRoot { background: #102934; color: #eef8f8; font-family: "Microsoft YaHei UI"; font-size: 16px; }
QFrame#chartHeader { background: #102934; border-bottom: 1px solid #385563; }
QFrame#chartHeader QPushButton { padding: 0 11px; }
QLabel#chartBrand { color: #f3fafa; font-size: 23px; font-weight: 700; }
QLabel#catalogTitle { color: #a7c6cc; font-size: 14px; }
QPushButton { min-height: 46px; border: 1px solid #3c606d; border-radius: 10px; padding: 0 15px;
  background: #193b48; color: #f2fcfc; font-size: 15px; font-weight: 600; }
QPushButton:hover { background: #245262; border-color: #80bdbe; }
QPushButton:pressed { background: #0d262f; }
QPushButton:checked, QPushButton[primary="true"] { background: #88e8ca; border-color: #88e8ca; color: #102b35; }
QPushButton[primary="true"]:hover, QPushButton:checked:hover { background: #a3f6df; }
QPushButton:focus, QToolButton:focus, QComboBox:focus, QCheckBox:focus, QAbstractSpinBox:focus {
  border: 2px solid #8beacc; }
QPushButton:disabled { color: #8da2aa; background: #253840; border-color: #42606a; }
QFrame[chartPanel="true"] { background: #102934; border: 1px solid #40616e; border-radius: 17px; }
QLabel { color: #e6f5f6; font-weight: 500; }
QLabel#panelTitle, QLabel#emptyTitle { color: #f1f9f9; font-size: 20px; font-weight: 650; }
QLabel#featureTitle { color: #eefdfb; font-size: 18px; font-weight: 600; }
QLabel#featureStatus, QLabel#cellDetails, QLabel#directoryPath, QLabel#chartPosition, QLabel#emptyChartMessage,
QLabel#settingsSectionTitle { color: #aecdd2; }
QLabel#directoryPath { font-size: 13px; }
QLabel#chartScale, QLabel#viewNotice { background: #153440; color: #f1fbfc; border: 1px solid #50717b;
  border-radius: 10px; padding: 7px 12px; font-size: 13px; }
QFrame#zoomControls, QFrame#chartOrientation { background: transparent; }
QLabel#chartOrientationLabel { background: #153440; border: 1px solid #50717b;
  border-radius: 13px; color: #a9f2df; font-size: 16px; font-weight: 650; }
QPushButton[mapControl="true"] { padding: 0; border: 1px solid #50717b; border-radius: 12px; font-size: 27px; }
QPushButton#overviewButton { font-size: 14px; }
QPushButton[closePanel="true"] { min-width: 38px; padding: 0; font-size: 22px; }
QScrollArea { border: 0; background: #102934; }
QWidget#settingsContents { background: #102934; }
QWidget#settingsCard, QFrame#settingsCard { background: #173743; border: 1px solid #365862; border-radius: 10px; }
QLabel#settingsSectionTitle { font-size: 15px; font-weight: 650; }
QToolButton[settingsSegment="true"], QToolButton#settingsDisclosure, QPushButton#featureTechnicalDetails {
  background: #193b48; border: 1px solid #456875; border-radius: 7px; color: #edfafa; padding: 4px 7px;
}
QToolButton[settingsSegment="true"]:checked { background: #88e8ca; color: #102b35; border-color: #88e8ca; }
QToolButton:hover { background: #255464; }
QComboBox, QDoubleSpinBox, QTreeWidget, QTableWidget, QListWidget, QPlainTextEdit {
  background: #193b48; color: #e8f8f8; border: 1px solid #456875; border-radius: 8px;
  selection-background-color: #32736e; selection-color: #ffffff; alternate-background-color: #1e4451; }
QDoubleSpinBox, QComboBox { min-height: 40px; padding-left: 9px; }
QAbstractItemView, QHeaderView::section { color: #f1fbfc; background: #193b48; }
QTreeWidget::item { min-height: 48px; }
QHeaderView::section { padding: 6px; border: 0; border-bottom: 1px solid #39606d; }
QCheckBox { color: #e9f8f8; spacing: 10px; }
QCheckBox::indicator { width: 25px; height: 25px; }
QScrollBar:vertical { width: 13px; background: #173743; }
QScrollBar::handle:vertical { background: #547a84; border-radius: 5px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
)CSS");
}
} // namespace

// 只重排浮层，海图保留完整物理视口。窄屏时让面板避开右侧缩放按钮。
class ChartWorkspace final : public QWidget {
public:
    explicit ChartWorkspace(QWidget* parent):QWidget(parent),map(new enc::qt::MapView(this)) {
        setObjectName("chartWorkspace");
        map->setObjectName("chartView");
        map->enableNativeRendering();
        map->enableTabletInteraction();
        // 标绘在海图之上、操作控件之下，保持地图原有的拖动与缩放手势。
        overlay=new SimulationOverlay(map,this);
        simulation=new SimulationPanel(map,overlay,this);
        simulation->installEventFilter(this);
        pin_=new ChartPin(this);
        pin_->hide();
        notice_=new QLabel(this);
        notice_->setObjectName("viewNotice");
        notice_->setWordWrap(true);
        notice_->setAttribute(Qt::WA_TransparentForMouseEvents);
        notice_->hide();
    }

    // 从航线库打开编辑器时窗口大小不变，比例尺也要避让底栏。
    void placeScale() {
        if (scale) {
            scale->adjustSize();
            scale->move(width()-edge-scale->width(),height()-edge-scale->height());
            if (!simulation->isHidden() && scale->geometry().intersects(simulation->geometry()))
                scale->move(edge,edge);
        }
    }

    // 面板尺寸变化不进入底图相机。
    void relayout() {
        const int w=width(),h=height();
        const int right=w-edge;
        simulation->place(edge); // 库和编辑栏共用同一工作区，分别布局。
        if (controls) controls->move(right-controls->width(),std::max(edge,(h-controls->height())/2));
        if (orientation) orientation->move(right-orientation->width(),edge);
        placeScale();
        if (empty && !empty->isHidden()) {
            const auto size=QSize(std::min(390,std::max(200,w-2*edge)),205);
            empty->setGeometry(QRect(QPoint((w-size.width())/2,(h-size.height())/2),size));
            empty->raise();
        }
        if (!notice_->isHidden()) {
            const int width=std::min(420,std::max(140,w-2*edge));
            notice_->setGeometry((w-width)/2,edge,width,notice_->heightForWidth(width));
            notice_->raise();
        }
        if (!pin_->isHidden()) {
            pin_->move(point_.toPoint()-QPoint(15,15));
            pin_->raise();
        }
        if (panel_) {
            const int pw=std::min(panel_->property("sheet").toBool()?420:377,std::max(240,w-96));
            const int ph=std::min(panel_->property("sheet").toBool()?346:680,std::max(240,h-2*edge));
            int x=edge,y=edge;
            if (panel_->property("sheet").toBool()) {
                y=h-edge-ph;
                if (point_.x()<edge+pw && point_.y()>y)
                    x=std::max(edge,w-pw-82);
            }
            panel_->setGeometry(x,y,pw,ph);
            panel_->raise();
        }
    }

    // 互斥浮层允许持续查看其余海图区域。
    void setPanel(QWidget* panel) {
        if (panel_) panel_->hide();
        panel_=panel;
        if (panel_) panel_->show();
        else pin_->hide();
        relayout();
    }

    // 选中位置由原生画布的逻辑像素给出。
    void setPin(QPointF point) { point_=point; pin_->show(); relayout(); }
    void clearPin() { pin_->hide(); }
    void setNotice(const QString& text) {
        notice_->setText(text);
        notice_->setVisible(!text.isEmpty());
        relayout();
    }

    enc::qt::MapView* const map;
    SimulationOverlay* overlay;
    SimulationPanel* simulation;
    QWidget* controls=nullptr;
    QWidget* orientation=nullptr;
    QLabel* scale=nullptr;
    QWidget* empty=nullptr;

protected:
    // 切换航线阶段只更新受影响的比例尺，不触发地图重新取景。
    bool eventFilter(QObject* source,QEvent* event) override {
        if (source==simulation && (event->type()==QEvent::Show || event->type()==QEvent::Hide ||
            event->type()==QEvent::Resize || event->type()==QEvent::Move)) placeScale();
        return QWidget::eventFilter(source,event);
    }

    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        map->setGeometry(rect());
        overlay->setGeometry(rect());
        relayout();
    }

private:
    ChartPin* pin_;
    QLabel* notice_;
    QWidget* panel_=nullptr;
    QPointF point_;
};

// 构建海图外壳、平板触控按钮和按需浮层，目录与显示设置沿用主窗口的数据入口。
void MainWindow::buildInterface()
{
    auto* root=new QWidget(this);
    root->setObjectName("tabletRoot");
    root->setStyleSheet(tabletStyle());
    auto* shell=new QVBoxLayout(root);
    shell->setContentsMargins(0,0,0,0);
    shell->setSpacing(0);
    auto* header=new QFrame(root);
    header->setObjectName("chartHeader");
    auto* headerLayout=new QHBoxLayout(header);
    headerLayout->setContentsMargins(edge,9,edge,9);
    headerLayout->setSpacing(10);
    auto* title=new QLabel(tr("海图"),header);
    title->setObjectName("chartBrand");
    catalogTitle_=new QLabel(tr("未加载海图"),header);
    catalogTitle_->setObjectName("catalogTitle");
    catalogTitle_->setMinimumWidth(0);
    catalogTitle_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    const auto catalogLabel=tr("图幅目录");
    catalogButton_=tabletButton(header,catalogLabel,"catalogButton");
    settingsButton_=tabletButton(header,tr("显示设置"),"settingsButton");
    simulationButton_=tabletButton(header,tr("航线规划"),"simulationButton");
    simulationButton_->setEnabled(false);
    headerLayout->addWidget(title);
    headerLayout->addWidget(catalogTitle_,1);
    // 顶栏按创建顺序排布，键盘焦点与视觉顺序一致。
    for (auto* button:{catalogButton_,settingsButton_,simulationButton_}) {
        button->setCheckable(true);
        headerLayout->addWidget(button);
    }
    shell->addWidget(header);
    workspace_=new ChartWorkspace(root);
    shell->addWidget(workspace_,1);
    setCentralWidget(root);
    statusBar()->hide(); // 让命令行参考场景的消息保留给验收读取，产品视口大小固定。
    map_=workspace_->map;
    simulation_=workspace_->simulation;
    auto display=map_->depthDisplaySettings();
    // 普通 PC 窗口的水深设置在创建输入框之前写入视口。
    display.safetyContour=8.0;
    display.safetyDepth=8.0;
    display.shallowContour=2.0;
    display.deepContour=15.0;
    display.displayCategory=1;
    display.declutterText=true;
    map_->setDepthDisplaySettings(display);

    // 命令动作兼容键盘快捷键与验收调用，由产品按钮选择何时呈现。
    auto* open=new QAction(tr("打开海图目录"),this);
    open->setShortcut(QKeySequence::Open);
    connect(open,&QAction::triggered,this,&MainWindow::chooseDirectory);
    addAction(open);
    errorsAction_=new QAction(tr("查看读取问题"),this);
    errorsAction_->setObjectName("catalogErrorsAction");
    errorsAction_->setEnabled(false);
    dayAction_=new QAction(tr("显示海图"),this);
    dayAction_->setObjectName("dayChartAction");
    dayAction_->setCheckable(true);
    dayAction_->setChecked(true);
    connect(dayAction_,&QAction::toggled,this,&MainWindow::updateScale);
    connect(simulationButton_,&QPushButton::toggled,this,[this](bool active) {
        if (active) {
            clearFeaturePick();
            showPanel(nullptr);
        }
        simulation_->activate(active);
        workspace_->relayout();
    });

    // 选图与读取日志供自动化继续观测，产品页面只呈现可以操作的状态。
    summary_=new QLabel(this);
    dayStatus_=new QLabel(this);
    dayStatus_->setObjectName("dayChartStatus");
    viewportStats_=new QLabel(this);
    viewportStats_->setObjectName("viewportStats");
    for (auto* diagnostic:{summary_,dayStatus_,viewportStats_}) diagnostic->hide();

    const auto makePanel=[this](const QString& name,const char* id) {
        auto* panel=new QFrame(workspace_);
        panel->setObjectName(id);
        panel->setProperty("chartPanel",true);
        auto* content=new QVBoxLayout(panel);
        content->setContentsMargins(15,12,15,15);
        content->setSpacing(11);
        auto* row=new QHBoxLayout();
        auto* label=new QLabel(name,panel);
        label->setObjectName("panelTitle");
        auto* close=tabletButton(panel,QStringLiteral("×"),"closePanelButton",tr("关闭%1").arg(name));
        close->setProperty("closePanel",true);
        connect(close,&QPushButton::clicked,this,[this]{showPanel(nullptr);});
        row->addWidget(label,1);
        row->addWidget(close);
        content->addLayout(row);
        panel->hide();
        return panel;
    };

    auto* catalog=makePanel(catalogLabel,"catalogPanel");
    catalogPanel_=catalog;
    auto* catalogBody=static_cast<QVBoxLayout*>(catalog->layout());
    directory_=new QLabel(catalog);
    directory_->setObjectName("directoryPath");
    directory_->setWordWrap(true);
    directory_->setTextFormat(Qt::PlainText);
    directory_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    catalogBody->addWidget(directory_);
    auto* choose=tabletButton(catalog,tr("打开目录"),"openDirectoryButton");
    choose->setProperty("primary",true);
    connect(choose,&QPushButton::clicked,open,&QAction::trigger);
    locateCellButton_=tabletButton(catalog,tr("定位到图幅"),"locateCellButton");
    locateCellButton_->setEnabled(false);
    connect(locateCellButton_,&QPushButton::clicked,this,&MainWindow::locateSelectedCell);
    auto* catalogActions=new QHBoxLayout();
    catalogActions->addWidget(choose,1);
    catalogActions->addWidget(locateCellButton_);
    catalogBody->addLayout(catalogActions);
    auto* errors=tabletButton(catalog,tr("查看读取问题"),"showCatalogErrorsButton");
    errors->hide();
    connect(errors,&QPushButton::clicked,errorsAction_,&QAction::trigger);
    connect(errorsAction_,&QAction::changed,errors,[this,errors]{
        errors->setText(errorsAction_->text());
        errors->setVisible(errorsAction_->isEnabled());
    });
    catalogBody->addWidget(errors);
    list_=new QTreeWidget(catalog);
    list_->setObjectName("chartCells");
    list_->setHeaderLabels({tr("海图单元"),tr("编图比例尺")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    enableScroll(list_);
    catalogBody->addWidget(list_,1);
    details_=new QLabel(tr("点选覆盖区域或列表中的单元，查看属性。"),catalog);
    details_->setObjectName("cellDetails");
    details_->setTextFormat(Qt::PlainText);
    details_->setWordWrap(true);
    details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    catalogBody->addWidget(details_);

    auto* settings=makePanel(tr("显示设置"),"settingsPanel");
    settingsPanel_=settings;
    auto* settingsBody=static_cast<QVBoxLayout*>(settings->layout());
    auto* scroll=new QScrollArea(settings);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* contents=new QWidget(scroll);
    contents->setObjectName("settingsContents");
    auto* options=new QVBoxLayout(contents);
    options->setContentsMargins(0,0,3,0);
    options->setSpacing(12);
    scroll->setWidget(contents);
    enableScroll(scroll);
    settingsBody->addWidget(scroll,1);
    auto* paletteRow=new QHBoxLayout();
    auto* schemeLabel=new QLabel(tr("配色"),contents);
    schemes_=new QComboBox(contents);
    schemes_->setObjectName("chartColorScheme");
    schemes_->setAccessibleName(schemeLabel->text());
    schemeLabel->setBuddy(schemes_);
    schemes_->addItem(tr("日间"),static_cast<int>(enc::ColorScheme::Day));
    schemes_->addItem(tr("黄昏"),static_cast<int>(enc::ColorScheme::Dusk));
    schemes_->addItem(tr("夜间"),static_cast<int>(enc::ColorScheme::Night));
    paletteRow->addWidget(schemeLabel,1);
    paletteRow->addWidget(schemes_);
    options->addLayout(paletteRow);
    connect(schemes_,qOverload<int>(&QComboBox::currentIndexChanged),map_,[this](int index) {
        map_->setColorScheme(static_cast<enc::ColorScheme>(schemes_->itemData(index).toInt()));
    });
    auto* dayToggle=new QCheckBox(dayAction_->text(),contents);
    dayToggle->setObjectName("showChartControl");
    dayToggle->setMinimumHeight(44);
    dayToggle->setChecked(dayAction_->isChecked());
    connect(dayToggle,&QCheckBox::toggled,dayAction_,&QAction::setChecked);
    connect(dayAction_,&QAction::toggled,dayToggle,&QCheckBox::setChecked);
    options->addWidget(dayToggle);
    addDisplayControls(options);
    addDepthControls(options);
    options->addStretch();

    auto* inspection=makePanel(tr("图上要素"),"inspectionPanel");
    inspection->setProperty("sheet",true);
    inspectionPanel_=inspection;
    auto* inspectionBody=static_cast<QVBoxLayout*>(inspection->layout());
    positionLabel_=new QLabel(inspection);
    positionLabel_->setObjectName("chartPosition");
    inspectionBody->addWidget(positionLabel_);
    inspector_=new FeatureInspector(inspection);
    inspectionBody->addWidget(inspector_,1);
    connect(catalogButton_,&QPushButton::clicked,this,[this](bool openPanel){showPanel(openPanel?catalogPanel_:nullptr);});
    connect(settingsButton_,&QPushButton::clicked,this,[this](bool openPanel){showPanel(openPanel?settingsPanel_:nullptr);});
    auto* escape=new QShortcut(QKeySequence(Qt::Key_Escape),root);
    connect(escape,&QShortcut::activated,this,[this]{
        if (simulation_->cancelDrag() || simulation_->cancelPointEdit()) return;
        if (simulation_->dismissCheck()) return;
        simulationButton_->setChecked(false);
        showPanel(nullptr);
    });

    auto* navigation=new QWidget(workspace_);
    navigation->setObjectName("zoomControls");
    auto* nav=new QVBoxLayout(navigation);
    nav->setContentsMargins(0,0,0,0);
    nav->setSpacing(7);
    auto* zoomIn=tabletButton(navigation,QStringLiteral("+"),"zoomInButton",tr("放大海图"));
    auto* zoomOut=tabletButton(navigation,QStringLiteral("−"),"zoomOutButton",tr("缩小海图"));
    auto* overview=tabletButton(navigation,tr("全览"),"overviewButton",tr("显示全部图幅"));
    for (auto* button:{zoomIn,zoomOut,overview}) {
        button->setProperty("mapControl",true);
        button->setFixedSize(56,52);
        nav->addWidget(button);
    }
    navigation->setFixedSize(navigation->sizeHint());
    workspace_->controls=navigation;
    connect(zoomIn,&QPushButton::clicked,map_,[this]{map_->zoomBySteps(1);});
    connect(zoomOut,&QPushButton::clicked,map_,[this]{map_->zoomBySteps(-1);});
    connect(overview,&QPushButton::clicked,this,[this] {
        showPanel(nullptr);
        selectCell(-1);
        locatedCellId_.clear();
        map_->fitAll();
    });
    auto* north=new QLabel(tr("北 ↑"),workspace_);
    north->setObjectName("chartOrientationLabel");
    north->setAccessibleName(tr("海图北向上"));
    north->setFixedSize(56,40);
    north->setAlignment(Qt::AlignCenter);
    north->setAttribute(Qt::WA_TransparentForMouseEvents);
    workspace_->orientation=north;
    scaleLabel_=new QLabel(workspace_);
    scaleLabel_->setObjectName("chartScale");
    scaleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    workspace_->scale=scaleLabel_;
    scaleLabel_->hide();

    auto* empty=new QFrame(workspace_);
    empty->setObjectName("emptyChartPanel");
    empty->setProperty("chartPanel",true);
    emptyChartPanel_=empty;
    workspace_->empty=empty;
    auto* emptyBody=new QVBoxLayout(empty);
    emptyBody->setContentsMargins(25,20,25,20);
    auto* emptyTitle=new QLabel(tr("打开海图"),empty);
    emptyTitle->setObjectName("emptyTitle");
    emptyChartMessage_=new QLabel(tr("选择包含 S-57 海图的目录。"),empty);
    emptyChartMessage_->setObjectName("emptyChartMessage");
    emptyChartMessage_->setWordWrap(true);
    auto* emptyOpen=tabletButton(empty,tr("选择目录"),"emptyOpenDirectoryButton");
    emptyOpen->setProperty("primary",true);
    connect(emptyOpen,&QPushButton::clicked,open,&QAction::trigger);
    emptyBody->addWidget(emptyTitle);
    emptyBody->addWidget(emptyChartMessage_,1);
    emptyBody->addWidget(emptyOpen);
    workspace_->relayout();
}

// 文件选择与命令行共用目录扫描。取消时保留当前海图和面板状态。
void MainWindow::chooseDirectory()
{
    const auto path=QFileDialog::getExistingDirectory(this,tr("打开 S-57 海图目录"),currentDirectory_);
    if (!path.isEmpty()) openDirectory(path);
}

// 面板互斥，关闭查询时同时撤掉临时地图标记。
void MainWindow::showPanel(QWidget* panel)
{
    if (panel) simulationButton_->setChecked(false);
    catalogButton_->setChecked(panel==catalogPanel_);
    settingsButton_->setChecked(panel==settingsPanel_);
    if (panel!=inspectionPanel_) workspace_->clearPin();
    workspace_->setPanel(panel);
}

// 图内短消息用于加载失败或没有覆盖的情况。
void MainWindow::showMapNotice(const QString& text)
{
    workspace_->setNotice(text);
}

// 以同一帧的墨卡托相机反投影点选位置。
void MainWindow::showPosition(QPointF position)
{
    const auto [lon,lat]=SimulationOverlay::coordinateAt(map_,position);
    positionLabel_->setText(tr("%1° %2    %3° %4")
        .arg(std::abs(lat),0,'f',5).arg(lat<0?QStringLiteral("S"):QStringLiteral("N"))
        .arg(std::abs(lon),0,'f',5).arg(lon<0?QStringLiteral("W"):QStringLiteral("E")));
    workspace_->setPin(position);
}

// 比例尺数字来自当前相机，覆盖加载期间也随缩放同步。
void MainWindow::updateScale()
{
    const bool ready=catalog_ && !catalog_->cells.empty();
    const bool allowSimulation=ready && dayAction_->isChecked() && nativeQuilt_;
    if (!allowSimulation) simulationButton_->setChecked(false);
    simulationButton_->setEnabled(allowSimulation);
    scaleLabel_->setVisible(ready);
    if (ready)
        scaleLabel_->setText(tr("1 : %1").arg(QLocale().toString(qRound64(map_->nativeView().scaleDenominator))));
    workspace_->relayout();
}
