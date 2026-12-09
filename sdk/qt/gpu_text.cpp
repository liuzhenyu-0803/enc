// 黑底白字的宿主字形经单通道透明度合成；QWidget、桌面 GL 和点选共用同一纹理。
#include "lookup_text.h"
#include "font_surface.h"
#include "portrayal_profile.h"
#include <enc/portrayal_text.h>
#include <QApplication>
#include <QCache>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QPainter>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace enc::qt {
namespace font {
using portrayal::TextMetrics;
#ifdef Q_OS_WIN
// GDI 与 wxScreenDC/wxMemoryDC 使用相同的 Windows 字体映射和文本输出。
struct FontDC {
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = nullptr;
    HGDIOBJ previous = nullptr;
    explicit FontDC(const FontDesc& desc)
    {
        if (!dc) return;
        const auto face = desc.family.toStdWString();
        const int weight = desc.weight < 5 ? FW_LIGHT : desc.weight > 5 ? FW_BOLD : FW_NORMAL;
        font = CreateFontW(-desc.pixels,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,PROOF_QUALITY,FF_SWISS,
                           face.empty() ? nullptr : face.c_str());
        if (font) previous = SelectObject(dc,font);
    }
    ~FontDC() {
        if (previous) SelectObject(dc,previous);
        if (font) DeleteObject(font);
        if (dc) DeleteDC(dc);
    }
};

TextMetrics measure(const QString& text, const FontDesc& desc)
{
    FontDC device(desc);
    TEXTMETRICW metrics{};
    SIZE size{};
    if (!device.font || !GetTextMetricsW(device.dc,&metrics) ||
        !GetTextExtentPoint32W(device.dc,reinterpret_cast<LPCWSTR>(text.utf16()),text.size(),&size)) return {};
    return {int(size.cx),int(size.cy),int(metrics.tmDescent)};
}

QImage glyphSurface(const QString& text, const FontDesc& desc, QSize size, bool darkInk)
{
    FontDC device(desc);
    if (!device.font) return {};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = size.width();
    info.bmiHeader.biHeight = -size.height();
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(device.dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    if (!bitmap) return {};
    auto saved = SelectObject(device.dc,bitmap);
    PatBlt(device.dc,0,0,size.width(),size.height(),darkInk ? WHITENESS : BLACKNESS);
    SetBkMode(device.dc,TRANSPARENT);
    SetTextColor(device.dc,darkInk ? RGB(0,0,0) : RGB(255,255,255));
    const bool ok = TextOutW(device.dc,int(darkInk),int(darkInk),reinterpret_cast<LPCWSTR>(text.utf16()),text.size());
    GdiFlush();
    const auto image = ok ? QImage(static_cast<uchar*>(pixels),size.width(),size.height(),QImage::Format_RGB32).copy() : QImage{};
    SelectObject(device.dc,saved);
    DeleteObject(bitmap);
    return image;
}
#else
QFont qtFont(const FontDesc& desc)
{
    QFont font(desc.family);
    font.setStyleHint(QFont::SansSerif);
    font.setPixelSize(desc.pixels);
    font.setWeight(desc.weight < 5 ? QFont::Light : desc.weight > 5 ? QFont::Bold : QFont::Normal);
    return font;
}

TextMetrics measure(const QString& text, const FontDesc& desc)
{
    const QFontMetrics metrics(qtFont(desc));
    return {metrics.horizontalAdvance(text),metrics.height(),metrics.descent()};
}

QImage glyphSurface(const QString& text, const FontDesc& desc, QSize size, bool darkInk)
{
    QImage image(size,QImage::Format_RGB32);
    image.fill(darkInk ? Qt::white : Qt::black);
    const auto font = qtFont(desc);
    QPainter painter(&image);
    painter.setFont(font);
    painter.setPen(darkInk ? Qt::black : Qt::white);
    painter.drawText(QPoint(int(darkInk),QFontMetrics(font).ascent()+int(darkInk)),text);
    return image;
}
#endif

} // namespace font

namespace {
using namespace font;
using portrayal::TextMetrics;

struct Glyph {
    TextMetrics screen;
    FontDesc rasterFont;
    QSize size;
    int specWidth;
    double dip;
};

Glyph measureGlyph(const QString& text, const QFont& ui, int bodyPoints, int weight, double physicalDpi)
{
    // Windows 的屏幕 DC 按显示器 DPI 度量，内存位图以 96 DPI 栅格化。
#ifdef Q_OS_WIN
    const double dip = std::max(.01,std::round(9600. / physicalDpi) / 100.);
    const double memoryDpi = 96.;
    // ChartCanvas::SetupGridFont 最先以 Arial 注册网格字号。FontMgr 对未指定面名的
    // Swiss 请求按字号、字重匹配已有字体，故同字号的规格 X 也使用这个字体。
    const int gridPoints = std::max(10,int(ui.pointSize()/dip));
    const QString specFace = bodyPoints == gridPoints && weight == 5 ? QStringLiteral("Arial") : QString{};
#else
    const double dip = 1.;
    const double memoryDpi = physicalDpi;
    const QString specFace;
#endif
    const int points = std::max(1,int(portrayal::chartTextPoints(ui.pointSize(),bodyPoints) / dip));
    const auto px = [](int pt, double dpi) { return std::max(1,qRound(pt * dpi / 72.)); };
    const FontDesc raster{ui.family(),px(points,memoryDpi),weight};
    const auto screen = measure(text,{ui.family(),px(points,physicalDpi),weight});
    const auto bitmap = physicalDpi == memoryDpi ? screen : measure(text,raster);
    const auto specWidth = measure(QStringLiteral("X"),{specFace,px(bodyPoints,physicalDpi),weight}).width;
    return {screen,raster,{bitmap.width,bitmap.height},specWidth,dip};
}

QImage tintedGlyph(const QString& text, const Glyph& glyph, QColor color)
{
    const auto coverage = glyphSurface(text,glyph.rasterFont,glyph.size);
    if (coverage.isNull()) return {};
    // RGBA8888 既能由 QPainter 合成，也可直接放进原生 GL 图集。
    QImage image(glyph.size,QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    for (int y=0; y<image.height(); ++y) {
        const auto* src = reinterpret_cast<const QRgb*>(coverage.constScanLine(y));
        auto* dst = image.scanLine(y);
        for (int x=0; x<image.width(); ++x, dst+=4) {
            const auto p = src[x];
            dst[0] = color.red(); dst[1] = color.green(); dst[2] = color.blue();
            dst[3] = portrayal::textCoverage(qRed(p),qGreen(p),qBlue(p)) * color.alpha() / 255;
        }
    }
    return image;
}
}

LookupTextImage lookupTextImage(const QString& text, LookupTextSpec spec, QColor color, double dpi,
                                double ratio, bool rasterize, const QRectF* relativeClip)
{
    if (text.isEmpty() || !(dpi > 0) || !(ratio > 0)) return {};
    auto ui = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
#ifdef Q_OS_WIN
    if (qobject_cast<QApplication*>(QCoreApplication::instance())) ui = QApplication::font("QMessageBox");
#endif
    const double physicalDpi = dpi*ratio;
    const QString key = ui.key() + QChar(0x1f) + QString::number(physicalDpi,'g',16) + '/' +
                        QString::number(spec.bodyPoints) + '/' + QString::number(spec.weight) + QChar(0x1f) + text;
    static thread_local QCache<QString,Glyph> metrics(4096);
    auto* glyph = metrics.object(key);
    if (!glyph) {
        glyph = new Glyph(measureGlyph(text,ui,spec.bodyPoints,spec.weight,physicalDpi));
        metrics.insert(key,glyph);
    }
    const auto origin = portrayal::placeText(glyph->screen,glyph->specWidth,glyph->dip,
                                             spec.horizontal,spec.vertical,spec.xOffset,spec.yOffset);
    const auto position = QPointF(origin.x,origin.y)/ratio;
    // RenderText 以屏幕 DC 度量的宽高分配 GL 纹理，在内存 DC 上栅格化字形。
    // 高 DPI 下两者不同；GL_REPEAT 会从这个实际尺寸的另一端取样。
    const auto pow2 = [](int n) { int side=1; while (side<n) side*=2; return side; };
    const QSize textureExtent(pow2(glyph->screen.width),pow2(glyph->screen.height));
    LookupTextImage run{QRectF(position,QSizeF(glyph->size)/ratio),{},textureExtent,
        QRectF(position,QSizeF(int(glyph->screen.width*glyph->dip),int(glyph->screen.height*glyph->dip))/ratio)};
    if (!rasterize || run.bounds.isEmpty() ||
        (relativeClip && !relativeClip->intersects(run.bounds.adjusted(-1,-1,1,1)))) return run;
    const auto colorKey = color.name(QColor::HexArgb) + key;
    static thread_local QCache<QString,QImage> images(32*1024);
    if (auto* image = images.object(colorKey)) {
        if (profile::frame) ++profile::frame->labelHits;
        run.image = *image;
    } else {
        const auto start = profile::frame ? profile::Clock::now() : profile::Time{};
        run.image = tintedGlyph(text,*glyph,color);
        if (profile::frame) profile::frame->labelBuilds.add(profile::milliseconds(start));
        const auto bytes = run.image.sizeInBytes();
        if (bytes && bytes <= 8*1024*1024)
            images.insert(colorKey,new QImage(run.image),int((bytes+1023)/1024));
    }
    return run;
}

}
