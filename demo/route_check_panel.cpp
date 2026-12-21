// PC 航线检查的参数与异步执行，工作线程只读取不可变快照。
#include "route_check_panel.h"
#include "simulation_overlay.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <exception>

using namespace enc::nav;

// 标题与执行按钮固定，窄窗可滚动查看表单和详情。
RouteCheckPanel::RouteCheckPanel(SimulationOverlay* overlay,QWidget* parent)
    : QFrame(parent),overlay_(overlay)
{
    setObjectName("routeCheckPanel");
    setProperty("chartPanel",true);
    setStyleSheet(QStringLiteral(
        "QWidget {font-family:'Microsoft YaHei UI';font-size:13px;}"
        "QLabel#checkTitle {font-size:18px;font-weight:600;color:#f2fcfc;}"
        "QLabel#checkHint {color:#b5d2d9;font-size:12px;}"
        "QLabel#routeCheckStatus {font-size:14px;font-weight:600;}"
        "QWidget#checkBody {background:#102934;}"
        "QPushButton {font-size:13px;min-height:34px;padding:0 8px;border-radius:8px;}"
        "QPushButton#routeCheckParameters {text-align:left;background:#173844;color:#acecde;border:0;min-height:40px;}"
        "QPushButton#routeCheckClose {font-size:22px;background:transparent;border:0;min-width:22px;}"
        "QPushButton#routeCheckClose:hover {background:#255461;}"
        "QDoubleSpinBox,QComboBox {min-height:33px;padding-left:4px;}"
        "QListWidget::item {padding:5px 4px;border-bottom:1px solid #31535e;}"
        "QListWidget::item:selected {background:#275863;border-left:3px solid #89e7d4;}"
        "QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:#173743;}"
        "QPushButton#routeCheckRun {min-height:39px;}"));
    worker_.setMaxThreadCount(1);
    auto* box=new QVBoxLayout(this);
    box->setContentsMargins(14,12,14,13);
    box->setSpacing(9);
    auto* header=new QHBoxLayout;
    title_=new QLabel(tr("航线检查"),this);
    title_->setObjectName("checkTitle");
    auto* scope=new QLabel(tr("仅供模拟，不可实航"),this);
    scope->setObjectName("checkHint");
    scope->setToolTip(tr("未计潮汐、船舶操纵、实时交通及完整通航规则。"));
    auto* close=new QPushButton(QStringLiteral("×"),this);
    close->setObjectName("routeCheckClose");
    close->setAccessibleName(tr("收起"));
    close->setToolTip(tr("收起"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close,&QPushButton::clicked,this,&RouteCheckPanel::dismiss);
    header->addWidget(title_,1);
    header->addWidget(scope);
    header->addWidget(close);
    box->addLayout(header);
    scroll_=new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page=new QWidget;
    page->setObjectName("checkBody");
    auto* body=new QVBoxLayout(page);
    body->setContentsMargins(0,0,2,0);
    body->setSpacing(8);
    buildParameters(body);
    status_=new QLabel(page);
    status_->setObjectName("routeCheckStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    body->addWidget(status_);
    buildResults(body);
    scroll_->setWidget(page);
    box->addWidget(scroll_,1);
    run_=new QPushButton(this);
    run_->setObjectName("routeCheckRun");
    run_->setProperty("primary",true);
    connect(run_,&QPushButton::clicked,this,[this]{run();});
    box->addWidget(run_);
    buildPlanning(body,box);
    hide();
    updateControls();
}

// 退出时通知正在解码的任务释放资源，工作线程不访问窗口。
RouteCheckPanel::~RouteCheckPanel()
{
    if (cancellation_) cancellation_->store(true);
    candidate_.reset(); // 析构时不再触发外部视图回调。
    resetPlan();
    worker_.waitForDone();
}

// 保留未填状态与明确输入零的区别。船况由当前航线统一提供。
void RouteCheckPanel::buildParameters(QVBoxLayout* body)
{
    parameters_=new QPushButton;
    parameters_->setObjectName("routeCheckParameters");
    parameters_->setCheckable(true);
    parameters_->setCursor(Qt::PointingHandCursor);
    // 折叠标记靠右固定，整个摘要都是可点区域。
    auto* rowHeader=new QHBoxLayout(parameters_);
    rowHeader->setContentsMargins(0,0,10,0);
    auto* toggle=new QLabel(QStringLiteral("＋"),parameters_);
    toggle->setAttribute(Qt::WA_TransparentForMouseEvents);
    toggle->setStyleSheet("font-size:16px;color:#acecde;");
    rowHeader->addWidget(toggle,0,Qt::AlignRight);
    body->addWidget(parameters_);
    fields_=new QWidget;
    auto* fields=new QVBoxLayout(fields_);
    fields->setContentsMargins(0,0,0,0);
    fields->setSpacing(6);
    auto* basic=new QHBoxLayout;
    auto* vessel=new QHBoxLayout;
    fields->addLayout(basic);
    fields->addLayout(vessel);
    const auto add=[this](QHBoxLayout* row,const char* id,const QString& title,double minimum,double maximum) {
        auto* column=new QVBoxLayout;
        column->setSpacing(4);
        column->addWidget(new QLabel(title));
        auto* input=new QDoubleSpinBox;
        input->setObjectName(id);
        input->setAccessibleName(tr("%1（米）").arg(title));
        input->setDecimals(2);
        input->setRange(minimum-.01,maximum);
        input->setValue(input->minimum());
        input->setSpecialValueText(QStringLiteral("—"));
        input->setSingleStep(.1);
        input->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        input->setMinimumWidth(70);
        input->setButtonSymbols(QAbstractSpinBox::NoButtons);
        input->setAlignment(Qt::AlignCenter);
        input->setToolTip(tr("范围 %1 至 %2 米").arg(minimum).arg(maximum));
        connect(input,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this] {
            invalidate(tr("参数已更新"));
            if (planning_) {
                const auto p=options();
                overlay_->setCorridor(p.corridor>=0?p.halfWidth():0.);
            }
        });
        column->addWidget(input);
        row->addLayout(column,1);
        return input;
    };
    draft_=add(basic,"routeDraft",tr("吃水"),.01,100);
    allowance_=add(basic,"routeAllowance",tr("水深预留"),0,100);
    corridor_=add(basic,"routeCorridor",tr("单侧距离"),0,5000);
    beam_=add(vessel,"routeBeam",tr("船宽"),.01,200);
    airDraft_=add(vessel,"routeAirDraft",tr("水上高度"),.01,300);
    overheadMargin_=add(vessel,"routeOverheadMargin",tr("净空预留"),0,100);
    corridor_->setToolTip(tr("有船宽时从船舷算起，未填船宽时从中心线算起。%1").arg(corridor_->toolTip()));
    // 合并偏好只影响下一次规划，不改变船况和原稿的手工检查报告。
    shortLegRow_=new QWidget;
    auto* row=new QHBoxLayout(shortLegRow_);
    row->setContentsMargins(0,0,0,0);
    auto* title=new QLabel(tr("短航段合并阈值"));
    shortLegMeters_=new QDoubleSpinBox;
    shortLegMeters_->setObjectName("routeShortLegMeters");
    shortLegMeters_->setAccessibleName(tr("短航段合并阈值（米）"));
    shortLegMeters_->setDecimals(0);
    shortLegMeters_->setRange(0,100000);
    shortLegMeters_->setSingleStep(10);
    shortLegMeters_->setSpecialValueText(tr("关闭"));
    shortLegMeters_->setValue(ShortLegOptions{}.preferredMeters);
    shortLegMeters_->setToolTip(tr("优先合并短于此长度的航段，保留指定点和必要的绕行点。填 0 关闭。"));
    shortLegMeters_->setAlignment(Qt::AlignCenter);
    shortLegMeters_->setKeyboardTracking(false);
    row->addWidget(title);
    row->addWidget(shortLegMeters_,1);
    fields->addWidget(shortLegRow_);
    connect(shortLegMeters_,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this] {
        if (!planning_) return;
        resetPlan();
        updateControls();
    });
    airDraft_->setToolTip(tr("从水线到船上最高点的高度，包含天线、桅杆等。%1").arg(airDraft_->toolTip()));
    body->addWidget(fields_);
    threshold_=new QLabel;
    threshold_->setObjectName("checkHint");
    threshold_->setWordWrap(true);
    body->addWidget(threshold_);
    fields_->hide();
    threshold_->hide();
    connect(parameters_,&QPushButton::toggled,this,[this,toggle](bool expand) {
        toggle->setText(expand?QStringLiteral("−"):QStringLiteral("＋"));
        fields_->setVisible(expand);
        updateControls();
        if (isVisible()) place(18);
    });
}

// 比对设置与海图配色参数分开。
RiskOptions RouteCheckPanel::options() const
{
    return {draft_->value(),allowance_->value(),corridor_->value(),
            beam_->value(),airDraft_->value(),overheadMargin_->value()};
}

// 全部船况作为整体还原，切换航线时清除上一条航线的桥孔参数。
void RouteCheckPanel::restoreOptions(RiskOptions p)
{
    const QSignalBlocker a(draft_),b(allowance_),c(corridor_);
    const QSignalBlocker d(beam_),e(airDraft_),f(overheadMargin_);
    draft_->setValue(p.draft);
    allowance_->setValue(p.allowance);
    corridor_->setValue(p.corridor);
    beam_->setValue(p.beam);
    airDraft_->setValue(p.airDraft);
    overheadMargin_->setValue(p.overheadMargin);
    invalidate({});
    stale_=false;
    status({},tr("未检查"));
}

// 缺少过桥参数仍能检查和绕行，是否允许通过具体桥孔由 SDK 判断。
bool RouteCheckPanel::ready() const
{
    const auto p=options();
    return p.draft>0 && p.allowance>=0 && p.corridor>=0;
}

// 收起参数后仍能看见本次阈值和检查距离。
void RouteCheckPanel::updateControls()
{
    const auto p=options();
    const auto depth=tr("水深 > %1 m").arg(p.draft+p.allowance,0,'f',2);
    const double halfWidth=p.corridor>=0?p.halfWidth():0.;
    const auto width=halfWidth>0?tr("两侧各 %1 m").arg(halfWidth,0,'g',8):tr("仅中心线");
    // 打开规划页时沿用原图的检查带。实际修改参数或生成航线才更新宽度。
    if (!planning_ || task_ || candidate_ || failure_)
        overlay_->setCorridor((planning_ || report_ || cancellation_ || !isHidden())?halfWidth:0.);
    const auto summary=ready()?tr("%1  ·  %2").arg(depth,width):tr("请补全参数");
    const bool expand=parameters_->isChecked();
    parameters_->setText(expand?tr("参数（米）"):tr("参数   %1").arg(summary));
    parameters_->setAccessibleName(expand?tr("收起参数，单位米"):tr("展开参数，%1").arg(summary));
    threshold_->setVisible(expand && ready());
    threshold_->setText(summary);
    const bool bridge=p.beam>0 && p.airDraft>0 && p.overheadMargin>=0;
    if (bridge && ready()) threshold_->setText(summary+tr("\n净高 %1 m  ·  净宽 %2 m")
        .arg(p.airDraft+p.overheadMargin,0,'f',2).arg(halfWidth*2,0,'f',2));
    if (!report_ && !cancellation_ && (!stale_ || !catalog_ || !ready()))
        status_->setText(!catalog_?tr("等待海图加载"):!ready()?tr("请填写吃水、水深预留和单侧距离"):QString());
    updatePlanning();
    run_->setEnabled(cancellation_ || (catalog_ && route_.size()>=2 && ready()));
    run_->setText(cancellation_?tr("取消检查"):report_||stale_?tr("重新检查"):tr("开始检查"));
}

// 提示和模拟回放共用当前航线的检查状态。
QString RouteCheckPanel::summary() const
{
    return summary_.isEmpty()?tr("未检查"):summary_;
}

// 收起详情后仍在航行栏保留状态。
void RouteCheckPanel::status(const QString& text,const QString& summary,bool warning)
{
    status_->setText(text);
    status_->setStyleSheet(warning?"color:#ffcc9f;":"color:#b5eee2;");
    summary_=summary;
    if (onSummary) onSummary(warning);
    updateControls();
}

// 修改输入或取消后立刻撤下标记，旧任务此后即使成功返回也不再拥有发布权。
void RouteCheckPanel::invalidate(const QString& reason)
{
    resetPlan();
    stale_=(stale_ || report_ || cancellation_) && route_.size()>=2;
    if (cancellation_) cancellation_->store(true);
    cancellation_.reset();
    report_.reset();
    overlay_->setReport({});
    list_->clear();
    results_->hide();
    // 输入途中不折叠表单，也不因航点或图幅变动强制打开已填好的参数。
    if (!ready()) parameters_->setChecked(true);
    status(stale_?reason:QString(),stale_?tr("待复查"):tr("未检查"),stale_);
    if (!isHidden()) place(18);
}

// 目录更新后不可沿用旧图幅上的判定。
void RouteCheckPanel::setCatalog(std::shared_ptr<const enc::Catalog> catalog)
{
    if (catalog_==catalog) return;
    catalog_=std::move(catalog);
    invalidate(catalog_?tr("海图已更新，请重新检查。"):tr("海图正在更新，检查已暂停。"));
}

// 重算仅保留指定点，同时保存它们在图面的下标，避免定位或编辑到旧的自动转向点。
void RouteCheckPanel::setRoute(const enc::Ring& route,const std::vector<bool>& generated,bool needsReview)
{
    route_=route;
    required_.clear();
    requiredIndices_.clear();
    if (generated.size()==route.size()) {
        for (std::size_t i=0;i<route.size();++i) {
            if (generated[i]) continue;
            required_.push_back(route[i]);
            requiredIndices_.push_back(i);
        }
    }
    if (needsReview) stale_=true;
    invalidate(tr("航线已改动，请重新检查。"));
    if (route_.size()<2) dismiss();
}

// 每次执行绑定唯一令牌，后台失败与空报告分开处理。
void RouteCheckPanel::run(std::optional<RiskItem> preferred)
{
    if (cancellation_) {
        invalidate(tr("检查已取消，结果未发布。"));
        return;
    }
    if (!catalog_ || !ready() || route_.size()<2) return;
    invalidate({});
    cancellation_=std::make_shared<std::atomic_bool>(false);
    parameters_->setChecked(false);
    status(tr("正在分析 %1 个航段…").arg(route_.size()-1),tr("检查中"));
    place(18);
    const auto token=cancellation_;
    using Result=std::shared_ptr<RiskReport>;
    auto* watcher=new QFutureWatcher<Result>(this);
    connect(watcher,&QFutureWatcher<Result>::finished,this,[this,watcher,token,preferred=std::move(preferred)] {
        watcher->deleteLater();
        if (token!=cancellation_) return;
        cancellation_.reset();
        const auto result=watcher->result();
        if (result->cancelled || !result->error.empty()) {
            stale_=true;
            status(result->cancelled?tr("检查已取消。"):tr("检查未完成 · %1").arg(QString::fromStdString(result->error)),
                   tr("未完成"),true);
        } else {
            publish(result);
            if (preferred) selectSource(*preferred);
        }
        if (!isHidden()) place(18);
    });
    watcher->setFuture(QtConcurrent::run(&worker_,[token,catalog=catalog_,route=route_,p=options()] {
        auto result=std::make_shared<RiskReport>();
        try {
            *result=checkRoute(*catalog,route,p,[token] { return token->load(); });
        } catch (const std::exception& error) {
            result->error=error.what();
        } catch (...) {
            result->error="海图分析失败";
        }
        return result;
    }));
}

// 桌面避开地图按钮和航行操作条；极窄窗口优先保证完整表单可滚动。
void RouteCheckPanel::place(int margin)
{
    const int w=parentWidget()->width(),h=parentWidget()->height();
    const bool narrow=w<640 && h<545;
    if (narrow) margin=7;
    const int right=narrow?margin:90;
    const int width=narrow?w-2*margin:std::min(342,w-margin-right);
    const auto* panel=parentWidget()->findChild<QWidget*>("simulationPanel");
    const int free=panel ? panel->y()-2*margin : h-2*margin;
    const bool overlap=panel && w-right-width<panel->geometry().right()+margin;
    const int allowed=overlap && free>=365 ? free : h-2*margin;
    // 让折叠态只占标题、摘要和操作所需的高度，长结果再使用滚动区域。
    const auto* body=scroll_->widget()->layout();
    const int content=std::max(body->minimumSize().height(),body->totalHeightForWidth(width-32));
    const int fixed=layout()->minimumSize().height()-scroll_->minimumSizeHint().height();
    int desired=fixed+content+6;
    if (!planning_ && report_ && !report_->items.empty()) {
        // 为切换记录预留详情空间，避免选择后面板跳动。
        const int rows=int(std::min<std::size_t>(6,report_->items.size()));
        desired=std::max(desired,348+32*rows);
    }
    const int nextHeight=std::min(desired,allowed);
    const bool enteringCompact=nextHeight<400 && height()>=400;
    setGeometry(w-right-width,margin,width,nextHeight);
    raise();
    if (enteringCompact && !planning_) revealActions();
}

// 等滚动区完成布局后带出选中记录与定位操作，用户随后可自由向上滚动。
void RouteCheckPanel::revealActions()
{
    QTimer::singleShot(0,this,[this] {
        if (report_ && !parameters_->isChecked() && locate_->isVisible())
            scroll_->ensureWidgetVisible(locate_,0,2);
    });
}

// 地图点选清除列表筛选，保证目标记录可见。
void RouteCheckPanel::open(int index)
{
    if (planning_) dismiss();
    if (isHidden()) parameters_->setChecked(!ready());
    show();
    updateControls();
    place(18);
    if (index>=0 && report_ && index<int(report_->items.size())) {
        filter_->setCurrentIndex(0);
        list_->setCurrentRow(index);
        revealActions();
    }
}

// 退出自动规划时撤回未确认方案，手动检查结果仍可在下次打开时查看。
void RouteCheckPanel::dismiss()
{
    hide();
    if (planning_) {
        planning_=false;
        resetPlan();
        results_->setVisible(report_ && !report_->items.empty());
        parameters_->setChecked(!ready());
        if (onPlanningChanged) onPlanningChanged();
    }
    updateControls();
}
