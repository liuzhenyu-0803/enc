// 所有可见海图共用物理像素坐标。按屏幕横带索引，避免每条新注记遍历整幅拼图的文字。
#pragma once
#include <algorithm>
#include <array>
#include <vector>

namespace enc::gl {
// 边缘仅相接时不构成重叠，保留宿主测量得到的亚像素位置。
struct LabelBox {
    double left,top,right,bottom;
    // 最终裁决使用完整字框，分带不改变避让规则。
    bool overlaps(const LabelBox& b) const {
        return left<b.right && b.left<right && top<b.bottom && b.top<bottom;
    }
};

// 生命周期为一次排版。跨带的文字登记在经过的每一带，屏幕外的部分并入首尾两带。
class LabelPlacement {
public:
    // 只查询与候选文字纵向范围相交的横带。
    bool overlaps(const LabelBox& box) const {
        const auto end=band(box.bottom);
        for (int i=band(box.top);i<=end;++i)
            for (const auto& placed:rows_[i]) if (box.overlaps(placed)) return true;
        return false;
    }
    // 只在文字纹理可用且确实可见后登记。
    void insert(const LabelBox& box) {
        const auto end=band(box.bottom);
        for (int i=band(box.top);i<=end;++i) rows_[i].push_back(box);
    }
private:
    // 每带 64 个物理像素。超高视口的末段仍按原框精确判断。
    int band(double y) const { return int(std::clamp(y/64.,0.,double(rows_.size()-1))); }
    std::array<std::vector<LabelBox>,64> rows_;
};
}
