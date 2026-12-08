// S-57 文本字段一律按点号解释小数，在尚无浮点 from_chars 的移动端 libc++ 上也一样。
#pragma once
#include <cpl_conv.h>
#include <cerrno>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace enc {
// 只接受完整、有限的十进制字段。可表示的非零次正规数仍是有效输入。
template<typename T=double>
std::optional<T> portrayalNumber(std::string_view text) {
    static_assert(std::is_same_v<T,float> || std::is_same_v<T,double>);
    if (text.empty() || text.front()=='+' || text.find_first_not_of("0123456789.eE+-")!=text.npos) return {};
    const std::string field(text);
    char* end=nullptr;
    errno=0;
    T value;
    if constexpr (std::is_same_v<T,float>) value=CPLStrtofDelim(field.c_str(),&end,'.');
    else value=CPLStrtodDelim(field.c_str(),&end,'.');
    if (end!=field.data()+field.size() || !std::isfinite(value) || (value==0 && errno==ERANGE)) return {};
    return value;
}
}
