// Qt Demo 的点选属性页，保存一次查询的结果供用户逐个查看。
#pragma once

#include <enc/qt/feature_hit.h>
#include <QWidget>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

// 按海图显示顺序列出点选对象，先显示常用信息，按需展开 S-57 源属性。
class FeatureInspector final : public QWidget {
public:
    explicit FeatureInspector(QWidget* parent = nullptr);
    // 接收当前点击的全部候选，刷新后尽可能保留用户正在查看的对象。
    void showHits(std::vector<enc::qt::FeatureHit> hits, bool preserveSelection);
    // 位置或目录改变时清除旧内容，恢复点击提示。
    void clear();

private:
    // 从当前结果中取出指定对象的类别、名称、来源和原始字段。
    void showObject(int index);
    void updateTechnicalRows();
    QLabel* title_;
    QLabel* status_;
    QComboBox* objects_;
    QTableWidget* table_;
    QPushButton* technical_;
    int summaryRows_=0;
    std::vector<enc::qt::FeatureHit> hits_;
};
