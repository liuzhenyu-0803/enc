// 供测深、等深线及沉船共用的 S-57 可空水深和枚举列表读取。
#pragma once

#include "s57_reader.h"

#include <charconv>
#include <cmath>
#include <optional>

namespace enc::s57 {

// 未记录的水深保留为空；实际零米具有独立的航海含义。
inline std::optional<double> depthField(const OGRFeature& feature, const char* name)
{
    const int index = feature.GetFieldIndex(name);
    if (index < 0 || !feature.IsFieldSetAndNotNull(index))
        return std::nullopt;
    const double value = feature.GetFieldAsDouble(index);
    if (!std::isfinite(value))
        throw std::runtime_error(std::string("水深字段无效 ") + name);
    return value;
}

// GDAL 默认将 S-57 列表属性作为 StringList 返回。保留全部枚举项供条件规则匹配。
inline std::vector<int> attributeCodes(const OGRFeature& feature, const char* name)
{
    const int index = feature.GetFieldIndex(name);
    std::vector<int> codes;
    if (index < 0 || !feature.IsFieldSetAndNotNull(index))
        return codes;
    const auto* entries = feature.GetFieldAsStringList(index);
    if (entries) {
        for (int i = 0; entries[i]; ++i) {
            const std::string_view entry(entries[i]);
            int value = 0;
            const auto parsed = std::from_chars(entry.data(), entry.data() + entry.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != entry.data() + entry.size())
                throw std::runtime_error(std::string("海图枚举属性无效 ") + name);
            codes.push_back(value);
        }
    }
    return codes;
}

} // namespace enc::s57
