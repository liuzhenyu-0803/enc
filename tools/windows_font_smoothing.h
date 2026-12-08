// 在实际绘图进程读取 Windows 字体平滑设置。保留 SPI 原始单位，无法读取的字段写为 null。
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

namespace enc::reference {
inline std::string windowsFontSmoothingJson()
{
    const auto numericSetting = [](UINT action) -> std::string {
        UINT value = 0;
        return SystemParametersInfoW(action, 0, &value, 0) ? std::to_string(value) : "null";
    };
    BOOL enabled = FALSE;
    const char* flag = "null";
    if (SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &enabled, 0))
        flag = enabled ? "true" : "false";
    return std::string("{\"enabled\":") + flag + ",\"type\":" + numericSetting(SPI_GETFONTSMOOTHINGTYPE)
        + ",\"contrast\":" + numericSetting(SPI_GETFONTSMOOTHINGCONTRAST)
        + ",\"orientation\":" + numericSetting(SPI_GETFONTSMOOTHINGORIENTATION) + "}";
}
}
#endif
