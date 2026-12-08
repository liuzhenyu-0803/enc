// Windows 使用与 wxScreenDC/wxMemoryDC 对应的 GDI 度量与实际字形。其它 PC 宿主使用 Qt 字体。
#pragma once
#include <enc/portrayal_text.h>
#include <QString>
#include <QImage>
namespace enc::qt::font {
struct FontDesc { QString family; int pixels,weight; };
portrayal::TextMetrics measure(const QString& text,const FontDesc& desc);
QImage whiteOnBlack(const QString& text,const FontDesc& desc,QSize size);
}
