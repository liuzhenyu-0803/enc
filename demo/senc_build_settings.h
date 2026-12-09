// 在 UI 线程读取创建图层时的显示器物理密度，异步解码和该图层的缓存复用这份值。
#pragma once
#include <enc/day_chart.h>
#include <QScreen>
#include <QWidget>

inline enc::SencBuildSettings sencBuildSettings(const QWidget& window)
{
    const auto* screen=window.screen();
    if (screen && screen->physicalSize().width()>0 && screen->geometry().width()>0)
        return {screen->geometry().width()*screen->devicePixelRatio()/screen->physicalSize().width()};
    return {window.physicalDpiX()/25.4};
}
