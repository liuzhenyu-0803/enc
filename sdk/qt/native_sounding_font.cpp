// OpenCPN 5.14.2 的 SetupSoundingFont 按毫米选字号，再由 DepthFont 生成整行十个数字。
#include <enc/qt/native_sounding_font.h>
#include "font_surface.h"
#include <QGuiApplication>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace enc::qt {
std::shared_ptr<const gl::SoundingFont> nativeSoundingFont(double dpi,double pixelsPerMm)
{
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance()) ||
        !(std::isfinite(dpi) && dpi>0 && std::isfinite(pixelsPerMm))) return {};
    if (!(pixelsPerMm>0)) pixelsPerMm=dpi/25.4;
    using Key=std::pair<double,double>;
    static thread_local std::map<Key,std::shared_ptr<const gl::SoundingFont>> cache;
    const Key key{dpi,pixelsPerMm};
    if (const auto i=cache.find(key);i!=cache.end()) return i->second;
#ifdef Q_OS_WIN
    const double dip=std::max(.01,std::round(9600./dpi)/100.);
    constexpr double memoryDpi=96.;
#else
    constexpr double dip=1.;
    const double memoryDpi=dpi;
#endif
    const auto spec=[](int points,double ppi) {
        return font::FontDesc{QString(),std::max(1,qRound(points*ppi/72.)),5};
    };
    int size=6;
    for (;size<32;++size) {
        const auto glyph=font::measure("0",spec(size,dpi));
        if ((glyph.height-glyph.descent)/pixelsPerMm>=3.) break;
    }
    const int finalSize=std::max(1,int(size/dip));
    auto result=std::make_shared<gl::SoundingFont>();
    result->dipFactor=dip;
    std::array<portrayal::TextMetrics,10> metrics;
    int cellWidth=0,height=0;
    for (int digit=0;digit<10;++digit) {
        auto& m=metrics[digit];
        m=font::measure(QString::number(digit),spec(finalSize,dpi));
        cellWidth=std::max(cellWidth,int(m.width+m.width*dip));
        height=std::max(height,m.height);
    }
    if (cellWidth<1 || height<1 || cellWidth>1638 || height>16384) throw std::runtime_error("Invalid sounding font metrics");
    const auto pot=[](int n){int v=1;while(v<n)v*=2;return v;};
    auto texture=std::make_shared<gl::SymbolAtlas>();
    texture->width=pot(10*cellWidth); texture->height=pot(height); texture->repeat=true;
    texture->rgba.assign(std::size_t(texture->width)*texture->height*4,255);
    for (std::size_t i=3;i<texture->rgba.size();i+=4) texture->rgba[i]=0;
    for (int digit=0;digit<10;++digit) {
        result->digits[digit]={digit*cellWidth,0,metrics[digit].width+metrics[1].width/10,metrics[digit].height};
        const auto image=font::whiteOnBlack(QString::number(digit),spec(finalSize,memoryDpi),QSize(cellWidth,height));
        if (image.isNull()) throw std::runtime_error("Cannot render sounding digit with current host font");
        for (int y=0;y<height;++y) {
            const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));
            auto* data=texture->rgba.data()+4*(std::size_t(y)*texture->width+digit*cellWidth);
            // DepthFont::Build 的 GL_ALPHA 单通道取源屏幕字体的 R 分量。
            for (int x=0;x<cellWidth;++x) data[4*x+3]=std::uint8_t(qRed(row[x]));
        }
    }
    result->atlas=std::move(texture);
    if (cache.size()>=16) cache.clear();
    cache.emplace(key,result);
    return result;
}
}
