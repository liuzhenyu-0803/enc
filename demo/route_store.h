// PC 航线库仅保存可编辑的航点与用户参数，不保存风险结论、图幅或实时船位。
#pragma once
#include <enc/route_check.h>
#include <QDateTime>
#include <QString>
#include <vector>

// id 为空表示首次保存。revision 用于阻止旧窗口覆盖其他窗口的更新。
struct SavedRoute {
    QString id, name, revision;
    QDateTime modified;
    enc::Ring points;
    std::vector<bool> generated;
    double knots=12.;
    enc::nav::RiskOptions options{0,-.01,-.01}; // 与未填写的控件哨兵一致。
};

// 每次修改都在当前本地版本上进行，失败时不改变调用方的记录。
class RouteStore {
public:
    // 空路径使用本机应用数据目录，测试可显式指向临时目录。
    explicit RouteStore(QString directory={});
    std::vector<SavedRoute> list(QString& warning) const;
    bool save(SavedRoute& route,QString& error) const;
    bool remove(const SavedRoute& route,QString& error) const;
private:
    QString directory_;
};
