// Windows 上复现 OpenCPN BuildHPGLTexture 的内存设备图形，再由宿主在实际标位采样。
#include "nav_flare.h"
#include "lookup_graphics.h"
#include <QCache>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <QtMath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace enc::qt {
ChartColor lightInkColor(const QString& name)
{
    if (name == "CHBLK")
        return ChartColor::CHBLK;
    if (name == "LITRD")
        return ChartColor::LITRD;
    if (name == "LITGN")
        return ChartColor::LITGN;
    if (name == "LITYW")
        return ChartColor::LITYW;
    return ChartColor::CHMGD;
}

#ifdef Q_OS_WIN
namespace {
// 和 BuildHPGLTexture 一样，按 XML 的绝对原点和包围框尺寸设置 DC，原点在图像左上。
int bitmapExtent(double hpglExtent, float fsf)
{
    int size = int(int(std::round(hpglExtent)) * (6. * 5. / 7.));
    size = int(size / fsf);
    return int(size / fsf);
}

// GL_REPEAT 让起始行、列的墨迹在矩形远边各有半个纹素的采样范围。
void addFilteredRow(QPainterPath& ink, const QRect& row, const QSize& size)
{
    const auto support = QRectF(row).adjusted(-.5, -.5, .5, .5);
    const QRectF tile(QPointF{}, size);
    for (int y = support.bottom() > tile.bottom() ? -1 : 0; y <= int(support.top() < 0); ++y) {
        for (int x = support.right() > tile.right() ? -1 : 0; x <= int(support.left() < 0); ++x) {
            ink.addRect(support.translated(x * size.width(), y * size.height()).intersected(tile));
        }
    }
}

// WXMSW 的画线、封闭多边形分别交给 GDI，其透明度由背景色键决定。
FlareTexture rasterize(const lookup::Graphic& graphic, double bearing, double density, ColorScheme scheme)
{
    const float fsf = float(100. / density);
    const int width = bitmapExtent(graphic.vectorOrigin.x() + graphic.bounds.width() * 100., fsf);
    const int height = bitmapExtent(graphic.vectorOrigin.y() + graphic.bounds.height() * 100., fsf);
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096)
        return {};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return {};
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) {
        DeleteDC(dc);
        return {};
    }
    const auto priorBitmap = SelectObject(dc, bitmap);
    constexpr unsigned mask = 0x00020202; // 固定版 m_unused_wxColor。
    auto* data = static_cast<unsigned*>(pixels);
    std::fill_n(data, std::size_t(width) * height, mask);
    const auto angle = bearing * std::acos(-1.) / 180.;
    const double cosine = std::cos(angle), sine = std::sin(angle);
    const auto origin = graphic.vectorOrigin - graphic.vectorPivot;
    // SetPPMM 为 HPGL 矢量与原位图定出 0.8 的比例，区别于分配离屏缓冲的 fsf。
    const double scaleFactor = (100. / float(density)) / float(5. / 7.) / .8;
    const auto convert = [&](QPointF point) {
        const double x = std::round(100. * point.x()) - origin.x(), y = std::round(100. * point.y()) - origin.y();
        // RotatePoint 先转回整数 HPGL 坐标，wxPoint 再截整数设备坐标。
        return POINT{LONG((int(x * cosine - y * sine) + origin.x()) / scaleFactor),
                     LONG((int(x * sine + y * cosine) + origin.y()) / scaleFactor)};
    };
    bool complete = true;
    for (const auto& part : graphic.ink) {
        const auto col = chartColor(scheme, lightInkColor(part.color));
        const auto rgb = RGB(col.red(), col.green(), col.blue());
        const bool filled = part.centerline.isEmpty();
        const auto& path = filled ? part.path : part.centerline;
        const int penWidth = filled ? part.penWidth : int(part.penWidth * std::max(1., std::floor(density / 5.)));
        HPEN pen = CreatePen(PS_SOLID, penWidth, rgb);
        HBRUSH brush = CreateSolidBrush(rgb);
        if (!pen || !brush) {
            if (pen)
                DeleteObject(pen);
            if (brush)
                DeleteObject(brush);
            complete = false;
            break;
        }
        const auto oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, brush);
        for (const auto& subpath : path.toSubpathPolygons()) {
            std::vector<POINT> points;
            for (const auto& p : subpath)
                points.push_back(convert(p));
            if (filled && points.size() >= 3) {
                Polygon(dc, points.data(), int(points.size()));
            }
            else {
                for (std::size_t i = 1; i < points.size(); ++i) {
                    MoveToEx(dc, points[i - 1].x, points[i - 1].y, nullptr);
                    LineTo(dc, points[i].x, points[i].y);
                }
            }
        }
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(brush);
        DeleteObject(pen);
    }
    GdiFlush();
    FlareTexture result;
    bool coloured = false;
    const auto black = chartColor(scheme, ChartColor::CHBLK).rgb() & 0xffffffu;
    const QSize textureSize(qNextPowerOfTwo(width - 1), qNextPowerOfTwo(height - 1));
    result.ink.setFillRule(Qt::WindingFill);
    for (int y = 0; y < height; ++y) {
        int start = -1;
        for (int x = 0; x <= width; ++x) {
            const bool lit = x < width && (data[y * width + x] & 0xffffffu) != mask;
            if (lit) {
                coloured |= (data[y * width + x] & 0xffffffu) != black;
                data[y * width + x] |= 0xff000000u;
                if (start < 0)
                    start = x;
            }
            else if (start >= 0) {
                addFilteredRow(result.ink, QRect(start, y, x - start, 1), textureSize);
                start = -1;
            }
        }
    }
    // 上游缓存键没有方向；当单独烘焙整束都被裁掉时，保留数据指定的可见灯芒。
    result.active = complete && coloured;
    if (result.active) {
        result.image = QImage(textureSize, QImage::Format_ARGB32);
        result.active = !result.image.isNull();
        // 上游 GPU 缓冲的 DC 外边距全零，DC 内透明背景保留色键 RGB(2,2,2)。
        result.image.fill(0);
        for (int y = 0; result.active && y < height; ++y)
            std::memcpy(result.image.scanLine(y), data + y * width, size_t(width) * 4);
    }
    SelectObject(dc, priorBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return result;
}
} // namespace
#endif

// 在编译航标时读取源矢量包围框，查询视口时无需打开显示库。
double lightFlareHpglExtent(const NavSymbol& symbol)
{
#ifdef Q_OS_WIN
    if (!symbol.flareName.isEmpty()) {
        if (const auto* graphic = lookupEngine().symbolGraphic(symbol.flareName))
            return std::max(graphic->vectorOrigin.x() + graphic->bounds.width() * 100.,
                            graphic->vectorOrigin.y() + graphic->bounds.height() * 100.);
    }
#else
    Q_UNUSED(symbol);
#endif
    return 0.;
}

// 卷绕样本可能落在二次幂缓冲的远端，候选搜索要覆盖完整纹理。
int lightFlarePixelExtent(double hpglExtent, double density)
{
#ifdef Q_OS_WIN
    if (hpglExtent > 0. && density > 0. && density <= 100.) {
        const int side = bitmapExtent(hpglExtent, float(100. / density));
        if (side > 0)
            return int(qNextPowerOfTwo(std::min(4096, side) - 1));
    }
#else
    Q_UNUSED(hpglExtent);
    Q_UNUSED(density);
#endif
    return 0;
}

FlareTexture lightFlareTexture(const NavSymbol& symbol, double density, ColorScheme scheme)
{
#ifdef Q_OS_WIN
    if (symbol.flareName.isEmpty() || !(density > 0 && density <= 100))
        return {};
    const QString key = symbol.flareName + QLatin1Char('/') + QString::number(symbol.flareBearing, 'g', 17) +
                        QLatin1Char('/') + QString::number(density, 'g', 17) + QLatin1Char('/') +
                        QString::number(int(scheme));
    // 同一线程返回共享图像，预算 4 MiB；后台编译、显示和点选无需共用可写 GDI 状态。
    thread_local QCache<QString, FlareTexture> cache(4096);
    if (const auto* image = cache.object(key))
        return *image;
    const auto* graphic = lookupEngine().symbolGraphic(symbol.flareName);
    if (!graphic)
        return {};
    auto result = rasterize(*graphic, symbol.flareBearing, density, scheme);
    const int cost =
        int((result.image.sizeInBytes() + result.ink.elementCount() * sizeof(QPainterPath::Element)) / 1024) + 1;
    cache.insert(key, new FlareTexture(result), cost);
    return result;
#else
    Q_UNUSED(symbol);
    Q_UNUSED(density);
    Q_UNUSED(scheme);
    return {};
#endif
}
} // namespace enc::qt
