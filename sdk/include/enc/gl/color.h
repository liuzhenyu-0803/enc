// OpenCPN 图形着色器的 /256 归一化在 RGB8 附件上的结果。
#pragma once
#include <cstdint>

namespace enc::gl {
// 颜色分量先除以 256，再由 RGB8 帧缓冲舍入到 0 至 255。
constexpr std::uint8_t shaderColorByte(std::uint8_t channel)
{
    return static_cast<std::uint8_t>((static_cast<unsigned>(channel) * 255u + 128u) / 256u);
}
}
