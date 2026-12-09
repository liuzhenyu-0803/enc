// Windows 使用与 wxScreenDC/wxMemoryDC 对应的 GDI 度量与实际字形。其它 PC 宿主使用 Qt 字体。
#pragma once
#include <enc/portrayal_text.h>
#include <QString>
#include <QImage>
namespace enc::qt::font {
struct FontDesc { QString family; int pixels,weight; };
portrayal::TextMetrics measure(const QString& text,const FontDesc& desc);
// 普通图文从黑底白字取透明度，浮雕从 (1,1) 起绘的白底黑字取对角差分。
QImage glyphSurface(const QString& text,const FontDesc& desc,QSize size,bool darkInk = false);
}
