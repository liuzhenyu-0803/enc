// 根据 S-57 基础及更新文件的物理记录与 DSSI 计数识别记录丢失或不合法的更新指令。
#include "s57_reader.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>

namespace enc::s57 {
namespace {

// ISO 8211 的目录长度与位置均为定宽十进制字段。
std::size_t decimal(std::string_view text)
{
    std::size_t value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("ISO 8211 记录目录包含无效数字");
    return value;
}

// 每条记录保存其字段区的长度及 FRID 或 VRID 在字段区的位置。
struct Layout {
    std::size_t area;
    std::size_t length;
    std::size_t keyOffset = 0;
    std::size_t keySize = 0;
    bool feature = false;
    bool parameter = false;
};

// 文件长度字段为零时，从字段目录计算长记录的实际长度，不按五位数截断。
Layout readLayout(std::string_view bytes)
{
    if (bytes.size() < 24)
        throw std::runtime_error("海图记录头不完整");
    const std::size_t area = decimal(bytes.substr(12, 5));
    const std::size_t lengthWidth = decimal(bytes.substr(20, 1));
    const std::size_t offsetWidth = decimal(bytes.substr(21, 1));
    const std::size_t tagWidth = decimal(bytes.substr(23, 1));
    const auto width = tagWidth + lengthWidth + offsetWidth;
    if (area < 25 || area > bytes.size() || bytes[area - 1] != '\x1e' ||
        tagWidth != 4 || !lengthWidth || !offsetWidth || (area - 25) % width != 0)
        throw std::runtime_error("海图记录的字段目录无效");
    Layout result{area, 0};
    for (std::size_t pos = 24; pos < area - 1; pos += width) {
        const auto tag = bytes.substr(pos, tagWidth);
        const auto size = decimal(bytes.substr(pos + tagWidth, lengthWidth));
        const auto offset = decimal(bytes.substr(pos + tagWidth + lengthWidth, offsetWidth));
        if (offset > bytes.size() - area || size > bytes.size() - area - offset)
            throw std::runtime_error("海图记录的字段被截断");
        result.length = std::max(result.length, area + offset + size);
        if (tag == "FRID" || tag == "VRID" || tag == "DSPM") {
            result.keyOffset = offset;
            result.keySize = size;
            result.feature = tag == "FRID";
            result.parameter = tag == "DSPM";
        }
    }
    const auto declared = decimal(bytes.substr(0, 5));
    if (!result.keySize || result.length <= area || (declared && declared != result.length))
        throw std::runtime_error("海图记录缺少标识或记录长度有误");
    return result;
}

// 统计要素、四类空间记录及独立的地理参考记录；GDAL 会跳过的未知 RUIN 必须报错。
void countRecord(const Layout& layout, std::string_view payload, std::array<std::size_t, 6>& counts)
{
    if (layout.parameter) {
        ++counts[5];
        return;
    }
    const auto key = payload.substr(layout.keyOffset, layout.keySize);
    const auto instruction = layout.feature ? 11U : 7U;
    if (key.size() <= instruction + 1 || key[instruction] < 1 || key[instruction] > 3)
        throw std::runtime_error("更新记录含无效的 RUIN 指令");
    const auto type = static_cast<unsigned char>(key[0]);
    // FRID=100；VRID 的孤立节点、连接节点、边与面分别为 110、120、130、140。
    if (type < 100 || type > 140 || type % 10 || layout.feature != (type == 100))
        throw std::runtime_error("更新记录含无效的 RCNM 类型");
    ++counts[(type - 100) / 10];
}

} // namespace

// DSSI 的要素与空间计数均不包含 DSPM；ENC 基础文件必须有一条独立的 DSPM，而更新中没有。
void checkCellRecords(std::string_view bytes, const OGRFeature& header, bool base)
{
    std::array<std::size_t, 6> expected{};
    for (const char* field : {"DSSI_NOMR", "DSSI_NOCR", "DSSI_NOGR", "DSSI_NOLR"})
        expected[0] += numericField(header, field);
    expected[1] = numericField(header, "DSSI_NOIN");
    expected[2] = numericField(header, "DSSI_NOCN");
    expected[3] = numericField(header, "DSSI_NOED");
    expected[4] = numericField(header, "DSSI_NOFA");
    expected[5] = base ? 1 : 0;

    std::array<std::size_t, 6> actual{};
    while (!bytes.empty()) {
        const auto layout = readLayout(bytes);
        const auto payloadSize = layout.length - layout.area;
        const bool reused = bytes[6] == 'R';
        countRecord(layout, bytes.substr(layout.area, payloadSize), actual);
        bytes.remove_prefix(layout.length);
        // ISO 8211 的 R 头允许后续固定宽度记录共用这份字段目录。
        if (reused) {
            if (bytes.size() % payloadSize)
                throw std::runtime_error("复用字段目录的海图记录被截断");
            while (!bytes.empty()) {
                countRecord(layout, bytes.substr(0, payloadSize), actual);
                bytes.remove_prefix(payloadSize);
            }
        }
    }
    if (actual != expected)
        throw std::runtime_error("海图记录数量与 DSSI 或 DSPM 声明不符");
}

} // namespace enc::s57
