// 解析 ENC 与加载显示图集可来自不同线程，共同完成一次 GDAL 驱动注册。
#pragma once
#include <gdal.h>
#include <mutex>
namespace enc {
inline void registerChartDrivers()
{
    static std::once_flag once;
    std::call_once(once,GDALAllRegister);
}
}
