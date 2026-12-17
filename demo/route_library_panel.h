// 「我的航线」浏览本机已保存的航线。草稿由规划工作区独立保留。
#pragma once
#include "route_store.h"
#include <QFrame>
#include <functional>
#include <optional>
#include <memory>

// 库内管理不改变正在编辑的草稿。打开与新建交由工作区进行未保存变更保护。
class RouteLibraryPanel final : public QFrame {
public:
    explicit RouteLibraryPanel(RouteStore& store,QWidget* parent);
    ~RouteLibraryPanel() override;
    void reload(const QString& draftLabel={});
    void place(int margin);
    std::function<void()> onNew, onResume;
    std::function<void(const SavedRoute&)> onOpen;
    std::function<void(const SavedRoute&,const QString&)> onRenamed;
    std::function<void(const QString&)> onRemoved;
private:
    struct Ui;
    std::unique_ptr<Ui> ui_;
};
