// 可查询 S-57 要素的源记录身份与属性，文本统一为 UTF-8。
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace enc {

// 同一要素的多个几何片段共享此记录。recordId 仅在其所属海图单元内有意义。
struct FeatureInfo {
    std::string objectClass, name;
    int recordId = 0;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::int64_t sourceOrder = -1; // S-57 读取顺序，对应上游写入 SENC 的 FID。
    std::int64_t drawOrder() const { return sourceOrder >= 0 ? sourceOrder : recordId; }

    // 返回原始属性的显示值；列表用逗号分隔，缺失或空值返回空视图。
    std::string_view attribute(std::string_view key) const;
};

} // namespace enc
