// 本机航线库。浏览和管理只操作已保存的快照，编辑草稿由上层规划面板保留。
#include "route_library_panel.h"
#include <enc/navigation.h>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScroller>
#include <QSet>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QtMath>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
enum ItemRole { Details=Qt::UserRole+1, Modified, RouteShape, SourceIndex };
constexpr int rowHeight=66;

// 缩略图只表达路径的形状。把日期线附近的经度展开，与海图一样北向上。
QPolygonF thumbnail(const enc::Ring& points)
{
    QPolygonF shape;
    double lon=points.front().lon;
    for (auto p:points) {
        lon+=std::remainder(p.lon-lon,360.);
        const double y=std::asinh(std::tan(qDegreesToRadians(p.lat)));
        shape<<QPointF(lon,-qRadiansToDegrees(y));
    }
    return shape;
}

// 以统一比例置于画框内。起终点分别与主图的蓝绿和橙色标记对应。
void drawRoute(QPainter& painter,const QRectF& rect,const QPolygonF& path)
{
    if (path.isEmpty()) return;
    const auto bounds=path.boundingRect();
    const auto scale=std::min(rect.width()/std::max(bounds.width(),1.e-9),
                              rect.height()/std::max(bounds.height(),1.e-9));
    QPolygonF screen;
    for (auto p:path) screen<<(rect.center()+scale*(p-bounds.center()));
    painter.setPen(QPen(QColor("#82e3cf"),2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    painter.drawPolyline(screen);
    painter.setPen(QPen(QColor("#ddfff8"),1.5));
    painter.setBrush(QColor("#1d8078"));
    painter.drawEllipse(screen.first(),3.5,3.5);
    painter.setBrush(QColor("#d16c44"));
    painter.drawEllipse(screen.last(),3.5,3.5);
}

// 整行作为一个选择目标。标题保留纯文本，时间及航程单独绘制，长名称只在显示时省略。
class RouteRow final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    // 固定行高，列表滚动时不重新测量每条航线。
    QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&) const override { return {1,rowHeight}; }

    // 缩略图和文字只读取列表项缓存，不触发文件访问。
    void paint(QPainter* p,const QStyleOptionViewItem& opt,const QModelIndex& index) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const auto box=opt.rect.adjusted(1,2,-2,-3);
        const bool current=opt.state.testFlag(QStyle::State_Selected);
        p->setPen(QPen(QColor(current?"#66d6be":"#254b59"),1));
        p->setBrush(QColor(current?"#1c474e":opt.state.testFlag(QStyle::State_MouseOver)?"#1b404f":"#153540"));
        p->drawRoundedRect(box,9,9);
        const QRect glyph(box.left()+9,box.top()+9,43,43);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor("#0c2833"));
        p->drawRoundedRect(glyph,7,7);
        drawRoute(*p,glyph.adjusted(7,7,-7,-7),index.data(RouteShape).value<QPolygonF>());
        QFont font=opt.font;
        font.setPixelSize(15);
        font.setWeight(QFont::DemiBold);
        p->setFont(font);
        p->setPen(QColor(current?"#a3f4dc":"#eef9fc"));
        const auto title=box.adjusted(62,6,-10,-31);
        p->drawText(title,Qt::AlignVCenter|Qt::AlignLeft,
                    p->fontMetrics().elidedText(index.data().toString(),Qt::ElideMiddle,title.width()));
        font.setPixelSize(12);
        font.setWeight(QFont::Normal);
        p->setFont(font);
        p->setPen(QColor("#b5d4da"));
        auto detail=box.adjusted(62,32,-10,-7);
        const auto time=index.data(Modified).toString();
        p->drawText(detail,Qt::AlignVCenter|Qt::AlignRight,time);
        detail.adjust(0,0,-p->fontMetrics().horizontalAdvance(time)-6,0);
        p->drawText(detail,Qt::AlignVCenter|Qt::AlignLeft,
                    p->fontMetrics().elidedText(index.data(Details).toString(),Qt::ElideRight,detail.width()));
        p->restore();
    }
};

// 首次进入与搜索无结果时使用不同的指引，窄屏优先显示可操作的文字。
class LibraryHint final : public QWidget {
public:
    bool filtering=false;

protected:
    // 仅在空库时展示示意线，搜索无结果时提示修改关键词。
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool showGlyph=!filtering && height()>=132;
        const int y=height()/2+(showGlyph?31:0);
        if (showGlyph) {
            const QRect box(width()/2-48,y-91,96,50);
            p.setPen(QPen(QColor("#264c59"),1));
            for (int i=0;i<=6;++i) for (int j=0;j<=3;++j)
                p.drawEllipse(box.topLeft()+QPoint(i*16,j*16),1,1);
            drawRoute(p,box.adjusted(9,7,-9,-7),QPolygonF({{0,30},{22,6},{48,20},{78,0}}));
        }
        auto f=font();
        f.setPixelSize(16);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(QColor("#e4f6f7"));
        p.drawText(QRect(0,y-24,width(),24),Qt::AlignCenter,
                   filtering?tr("没有匹配的航线"):tr("还没有保存的航线"));
        f.setPixelSize(13);
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(QColor("#acd0da"));
        p.drawText(QRect(0,y+3,width(),22),Qt::AlignCenter,
                   filtering?tr("试试其他名称，或清空搜索框。"):tr("新建航线，选好起点和终点即可保存或模拟。"));
    }
};

// 副本只继承可编辑内容。长名称截断时不要分割 UTF-16 代理对。
QString copyName(const QString& original,const std::vector<SavedRoute>& routes)
{
    QSet<QString> names;
    for (const auto& r:routes) names.insert(r.name.toCaseFolded());
    // 连续点击复制时重复使用原件名称，避免出现「副本 副本」的名称链。
    static const QRegularExpression pattern(QStringLiteral(" 副本(?: [0-9]+)?$"));
    auto base=original;
    const auto match=pattern.match(original);
    if (match.hasMatch() && names.contains(original.left(match.capturedStart()).toCaseFolded()))
        base=original.left(match.capturedStart());
    for (int number=1;;++number) {
        const auto suffix=number==1?QStringLiteral(" 副本"):QStringLiteral(" 副本 %1").arg(number);
        auto stem=base.left(64-suffix.size());
        if (!stem.isEmpty() && stem.at(stem.size()-1).isHighSurrogate()) stem.chop(1);
        const auto name=stem.trimmed()+suffix;
        if (!names.contains(name.toCaseFolded())) return name;
    }
}
} // namespace

// 列表项只存本次快照的下标和绘制信息，筛选不会改变磁盘内容。
struct RouteLibraryPanel::Ui {
    RouteLibraryPanel& panel;
    RouteStore& store;
    std::vector<SavedRoute> routes;
    QString draft,warning;
    int margin=18;
    QLabel* count;
    QLineEdit* search;
    QListWidget* list;
    LibraryHint* empty;
    QWidget* actions;
    QPushButton *resume,*issue;

    // 选中项在弹窗前复制，避免重载或进入编辑器后引用已失效的列表数据。
    SavedRoute selected() const
    {
        const auto* item=list->currentItem();
        return item?routes.at(item->data(SourceIndex).toInt()):SavedRoute{};
    }

    // 只使用经过存储层校验的航线，里程与主界面使用同一球面算法。
    void filter(const QString& preferred={})
    {
        const auto query=search->text().trimmed();
        list->clear();
        int current=0;
        for (int i=0;i<int(routes.size());++i) {
            const auto& route=routes[i];
            if (!route.name.contains(query,Qt::CaseInsensitive)) continue;
            if (route.id==preferred) current=list->count();
            auto* item=new QListWidgetItem(route.name,list);
            const double meters=enc::nav::simulate(route.points,route.knots,0).totalMeters;
            const auto length=meters<185.2?tr("%1 米").arg(qRound(meters)):tr("%1 海里").arg(meters/1852.,0,'f',2);
            const auto details=tr("%1  ·  %2 个航点").arg(length).arg(route.points.size());
            const auto local=route.modified.toLocalTime();
            const auto time=local.toString(local.date()==QDate::currentDate()?tr("今天 HH:mm"):tr("yyyy-MM-dd HH:mm"));
            item->setData(Qt::UserRole,route.id);
            item->setData(SourceIndex,i);
            item->setData(Details,details);
            item->setData(Modified,time);
            item->setData(RouteShape,QVariant::fromValue(thumbnail(route.points)));
            item->setData(Qt::AccessibleDescriptionRole,details+" "+time);
        }
        if (list->count()) list->setCurrentRow(current);
        list->setVisible(list->count()>0);
        empty->filtering=!query.isEmpty();
        empty->setAccessibleName(empty->filtering?tr("没有匹配的航线"):tr("还没有保存的航线"));
        empty->setVisible(!list->count());
        empty->update();
        actions->setEnabled(list->count()>0);
    }

    // 重载时检查错误，损坏或不支持的记录不会被显示为正常空库。
    void load(const QString& preferred={})
    {
        const QSignalBlocker block(search);
        search->clear();
        routes=store.list(warning);
        count->setText(tr("%1 条").arg(routes.size()));
        search->setVisible(!routes.empty());
        actions->setVisible(!routes.empty());
        issue->setVisible(!warning.isEmpty());
        resume->setVisible(!draft.isEmpty());
        filter(preferred);
        panel.place(margin);
    }

    // 使用纯文本确认删除或反馈失败，默认取消所有删除。
    bool message(const QString& text,bool confirm=false)
    {
        QMessageBox box(&panel);
        box.setWindowTitle(confirm?tr("删除航线"):tr("我的航线"));
        box.setTextFormat(Qt::PlainText);
        box.setText(text);
        if (confirm) {
            box.setStandardButtons(QMessageBox::Yes|QMessageBox::Cancel);
            box.button(QMessageBox::Yes)->setText(tr("删除"));
            box.button(QMessageBox::Cancel)->setText(tr("取消"));
            box.setDefaultButton(QMessageBox::Cancel);
        } else {
            box.setStandardButtons(QMessageBox::Ok);
            box.button(QMessageBox::Ok)->setText(tr("知道了"));
        }
        return box.exec()==QMessageBox::Yes;
    }

    // 其他窗口可能刚刚改名或删除，打开或复制之前重新核对版本。
    void openOrCopy(bool duplicate)
    {
        auto route=selected();
        if (route.id.isEmpty()) return;
        QString error;
        const auto fresh=store.list(error);
        const auto found=std::find_if(fresh.begin(),fresh.end(),[&](const auto& r){return r.id==route.id;});
        if (found==fresh.end() || found->revision!=route.revision) {
            load(route.id);
            message(tr("航线已更改或不可用，列表已刷新。请重新选择。"));
            return;
        }
        if (!duplicate) {
            if (panel.onOpen) panel.onOpen(route);
            return;
        }
        route.name=copyName(route.name,fresh);
        route.id.clear();
        route.revision.clear();
        route.modified={};
        if (!store.save(route,error)) { load(); message(error); return; }
        load(route.id);
    }

    // 重命名只修改选中记录。存储层拒绝重名和过期版本。
    void rename()
    {
        auto route=selected();
        if (route.id.isEmpty()) return;
        QInputDialog dialog(&panel);
        dialog.setWindowTitle(tr("重命名航线"));
        dialog.setLabelText(tr("航线名称（最多 64 个字符）"));
        dialog.setTextValue(route.name);
        dialog.setOkButtonText(tr("确定"));
        dialog.setCancelButtonText(tr("取消"));
        dialog.resize(360,dialog.sizeHint().height());
        if (dialog.exec()!=QDialog::Accepted) return;
        const auto name=dialog.textValue().trimmed();
        if (name==route.name) return;
        const auto previous=route.revision;
        route.name=name;
        QString error;
        if (!store.save(route,error)) { load(route.id); message(error); return; }
        load(route.id);
        if (panel.onRenamed) panel.onRenamed(route,previous);
    }

    // 删除独立于打开的草稿，通知宿主解除旧 ID 的关联。
    void remove()
    {
        const auto route=selected();
        if (route.id.isEmpty() || !message(tr("确定删除「%1」？\n删除后无法撤销。").arg(route.name),true)) return;
        QString error;
        if (!store.remove(route,error)) { load(route.id); message(error); return; }
        load();
        if (panel.onRemoved) panel.onRemoved(route.id);
    }
};

// 固定顶部新建和底部管理操作，中间列表按可用空间滚动。
RouteLibraryPanel::RouteLibraryPanel(RouteStore& store,QWidget* parent)
    : QFrame(parent),ui_(new Ui{*this,store})
{
    auto& ui=*ui_;
    setObjectName("routeLibrary");
    setProperty("chartPanel",true);
    setStyleSheet(QStringLiteral(
        "QWidget {font-family:'Microsoft YaHei UI';font-size:14px;}"
        "QLabel#routeLibraryTitle {font-size:19px;font-weight:600;}"
        "QLabel#routeCount {font-size:13px;color:#a9cbd1;}"
        "QDialog {background:#102934;color:#eef8f8;}"
        "QLineEdit {border:1px solid #40616e;background:#0c232e;padding:0 10px;min-height:32px;"
        "color:#e9f8f8;selection-background-color:#32736e;border-radius:7px;}"
        "QLineEdit:focus {border-color:#8beacc;}"
        "QPushButton {min-height:34px;font-size:14px;border-radius:8px;padding:0 10px;}"
        "QPushButton#routeResume {text-align:left;color:#a5f5de;border:1px solid #387267;}"
        "QPushButton#routeLibraryWarning {min-height:25px;color:#ffd59e;font-size:12px;}"
        "QPushButton#routeDelete:enabled {color:#ffb6a4;}"
        "QListWidget {border:0;background:#102934;outline:0;}"
        "QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:#173743;}"));
    const auto button=[](const char* id,const QString& text,bool primary=false) {
        auto* b=new QPushButton(text);
        b->setObjectName(id);
        b->setProperty("primary",primary);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    auto* body=new QVBoxLayout(this);
    auto* header=new QHBoxLayout;
    auto* title=new QLabel(tr("我的航线"));
    title->setObjectName("routeLibraryTitle");
    ui.count=new QLabel;
    ui.count->setObjectName("routeCount");
    auto* create=button("routeNew",tr("＋ 新建航线"),true);
    header->addWidget(title);
    header->addWidget(ui.count,1);
    header->addWidget(create);
    body->addLayout(header);
    ui.resume=button("routeResume",{});
    body->addWidget(ui.resume);
    ui.issue=button("routeLibraryWarning",tr("航线库读取异常  ·  查看详情"));
    body->addWidget(ui.issue);
    ui.search=new QLineEdit;
    ui.search->setObjectName("routeSearch");
    ui.search->setPlaceholderText(tr("搜索航线名称"));
    ui.search->setAccessibleName(ui.search->placeholderText());
    ui.search->setClearButtonEnabled(true);
    body->addWidget(ui.search);
    ui.list=new QListWidget;
    ui.list->setObjectName("routeList");
    ui.list->setAccessibleName(tr("已保存航线，按最近修改排序"));
    ui.list->setItemDelegate(new RouteRow(ui.list));
    ui.list->setUniformItemSizes(true);
    ui.list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    ui.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui.list->setMouseTracking(true);
    ui.list->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
    QScroller::grabGesture(ui.list->viewport(),QScroller::TouchGesture);
    body->addWidget(ui.list,1);
    ui.empty=new LibraryHint;
    body->addWidget(ui.empty,1);
    ui.actions=new QWidget;
    auto* actions=new QHBoxLayout(ui.actions);
    actions->setContentsMargins(0,0,0,0);
    actions->setSpacing(6);
    auto* open=button("routeOpen",tr("打开航线"),true);
    auto* rename=button("routeRename",tr("重命名"));
    auto* duplicate=button("routeDuplicate",tr("复制"));
    auto* remove=button("routeDelete",tr("删除"));
    actions->addWidget(open,1);
    for (auto* b:{rename,duplicate,remove}) actions->addWidget(b);
    body->addWidget(ui.actions);

    connect(create,&QPushButton::clicked,this,[this]{ if (onNew) onNew(); });
    connect(ui.resume,&QPushButton::clicked,this,[this]{ if (onResume) onResume(); });
    connect(ui.issue,&QPushButton::clicked,this,[this]{ ui_->message(ui_->warning); });
    connect(ui.search,&QLineEdit::textChanged,this,[this]{ ui_->filter(); });
    connect(ui.list,&QListWidget::itemActivated,this,[this]{ ui_->openOrCopy(false); });
    connect(open,&QPushButton::clicked,this,[this]{ ui_->openOrCopy(false); });
    connect(rename,&QPushButton::clicked,this,[this]{ ui_->rename(); });
    connect(duplicate,&QPushButton::clicked,this,[this]{ ui_->openOrCopy(true); });
    connect(remove,&QPushButton::clicked,this,[this]{ ui_->remove(); });
    hide();
}

// 控件由 Qt 父子关系析构，私有数据在完整类型可见处释放。
RouteLibraryPanel::~RouteLibraryPanel()=default;

// 每次从编辑器返回时重新读取，清除上次的筛选词。
void RouteLibraryPanel::reload(const QString& draftLabel)
{
    ui_->draft=draftLabel;
    ui_->load();
}

// 小窗缩紧边距，给地图右侧控件留位。大窗最多展示七行，其余通过滚动查看。
void RouteLibraryPanel::place(int margin)
{
    ui_->margin=margin;
    const bool compact=parentWidget()->height()<430;
    layout()->setContentsMargins(13,compact?8:13,13,compact?8:13);
    layout()->setSpacing(compact?6:9);
    // 在最小窗口也给右下角的比例尺预留完整宽度。
    const int width=std::min(386,parentWidget()->width()-2*margin-126);
    const int rows=std::clamp(int(ui_->routes.size()),3,7);
    const int desired=(ui_->routes.empty()?250:161+rowHeight*rows)
                      +(ui_->draft.isEmpty()?0:45)+(ui_->warning.isEmpty()?0:36);
    const int height=std::min(desired,parentWidget()->height()-2*margin);
    setGeometry(margin,margin,width,height);
    const auto label=tr("继续编辑    %1").arg(ui_->draft);
    ui_->resume->setAccessibleName(label);
    ui_->resume->setText(ui_->resume->fontMetrics().elidedText(label,Qt::ElideRight,width-56).replace("&","&&"));
    raise();
}
