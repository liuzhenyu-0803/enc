// OpenCPN SYMINS01 将 ENC 属性的前 79 个字节作为显示指令，空属性没有附加笔迹。
#pragma once
#include <enc/feature_info.h>

namespace enc {
inline std::string_view encodedSymbolInstructions(const FeatureInfo& feature) {
    const auto input=feature.attribute("SYMINS").substr(0,79);
    return input.substr(0,input.find_first_of(std::string_view("\x1f\0",2)));
}
}
