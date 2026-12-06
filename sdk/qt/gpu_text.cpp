// 用单个标签的 RGB 字形覆盖率在 GPU 上合成，不读取地图像素。
#include "gpu_text.h"
#include "gpu_map_canvas.h"
#include "portrayal_profile.h"

#include <QCache>
#include <QFontMetricsF>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPaintEngine>
#include <QPainter>
#include <QtMath>
#include <cmath>
#include <memory>

namespace enc::qt {
namespace {

// 对每个颜色通道，保留底图的比例与文字自身的贡献分别存入两张小纹理。
struct LabelMasks {
    QImage background;
    QImage ink;
    QPoint offset; // 两张纹理相对文字基线的左上角。
};

// 以 Qt 的普通光栅引擎将相同字体分别合成到白底和黑底，获取彩色子像素笔迹。
QImage rasterLabel(QSize pixels, qreal ratio, QPointF baseline, const QString& text,
                   const QFont& font, QColor color, Qt::GlobalColor background)
{
    QImage image(pixels, QImage::Format_RGB32);
    if (image.isNull()) return image;
    image.setDevicePixelRatio(ratio);
    image.fill(background);
    QPainter painter(&image);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(baseline, text);
    painter.end();
    return image;
}

// 黑底结果即文字贡献，白底减去黑底的差值是每个通道的底图保留比例。
std::unique_ptr<LabelMasks> buildMasks(QSize pixels, qreal ratio, QPointF baseline,
                                       const QString& text, const QFont& font, QColor color)
{
    auto masks = std::make_unique<LabelMasks>();
    masks->background = rasterLabel(pixels, ratio, baseline, text, font, color, Qt::white);
    masks->ink = rasterLabel(pixels, ratio, baseline, text, font, color, Qt::black);
    if (masks->background.isNull() || masks->ink.isNull()) return {};
    for (int y = 0; y < pixels.height(); ++y) {
        auto* white = reinterpret_cast<QRgb*>(masks->background.scanLine(y));
        const auto* black = reinterpret_cast<const QRgb*>(masks->ink.constScanLine(y));
        for (int x = 0; x < pixels.width(); ++x) {
            white[x] = qRgb(qMax(0,qRed(white[x])-qRed(black[x])),
                            qMax(0,qGreen(white[x])-qGreen(black[x])),
                            qMax(0,qBlue(white[x])-qBlue(black[x])));
        }
    }
    return masks;
}

// Qt 自身负责剪裁、纹理上传和设备状态。两次混合分别计算背景乘积、叠加文字贡献。
bool drawSubpixelLabel(QPainter& painter, QPointF baseline, const QString& text)
{
    // 只在本实验的不透明海图设备上使用逐色混合；其他宿主可能需要保留目标透明度。
    if (!dynamic_cast<GpuMapCanvas*>(painter.device()) || painter.opacity() != 1 ||
        painter.compositionMode() != QPainter::CompositionMode_SourceOver ||
        painter.worldTransform().type() > QTransform::TxTranslate ||
        painter.pen().brush().style() != Qt::SolidPattern)
        return false;
    auto* context = QOpenGLContext::currentContext();
    if (!context || !context->functions()->hasOpenGLFeature(QOpenGLFunctions::BlendEquationAdvanced))
        return false;
    const QFont font = painter.font();
    const QColor color = painter.pen().color();
    const qreal ratio = painter.device()->devicePixelRatioF();
    // 实测沿岸视口中的可见标签约需 24 MiB；预算覆盖相邻帧，并保留原有单标签限制。
    constexpr int cacheKiB = 32 * 1024;
    constexpr qint64 maxLabelBytes = 8 * 1024 * 1024;
    static thread_local QCache<QString,LabelMasks> cache(cacheKiB);
    const QString key = font.key() + QChar(0x1f) + color.name(QColor::HexArgb) + QChar(0x1f)
                      + QString::number(ratio,'g',16) + QChar(0x1f) + text;
    auto* masks = cache.object(key);
    auto* sample = profile::frame;
    if (!masks) {
        const auto buildStart = sample ? profile::Clock::now() : profile::Time{};
        const QRect bounds = QFontMetricsF(font).boundingRect(text).toAlignedRect().adjusted(-2,-2,2,2);
        const QSize pixels(qCeil(bounds.width()*ratio), qCeil(bounds.height()*ratio));
        const qint64 bytes = qint64(pixels.width()) * pixels.height() * 2 * sizeof(QRgb);
        if (pixels.isEmpty() || pixels.width() > 4096 || pixels.height() > 4096 || bytes > maxLabelBytes)
            return false;
        auto built = buildMasks(pixels, ratio, -bounds.topLeft(), text, font, color);
        if (!built) return false;
        built->offset = bounds.topLeft();
        if (!cache.insert(key, built.release(), int((bytes+1023)/1024)))
            return false;
        masks = cache.object(key);
        if (sample) sample->labelBuilds.add(profile::milliseconds(buildStart));
    } else if (sample) {
        ++sample->labelHits;
    }
    const QPointF origin(std::round(baseline.x()*ratio)/ratio, std::round(baseline.y()*ratio)/ratio);
    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    painter.drawImage(origin + masks->offset, masks->background);
    painter.setCompositionMode(QPainter::CompositionMode_Plus);
    painter.drawImage(origin + masks->offset, masks->ink);
    painter.restore();
    return true;
}
} // namespace

void drawChartLabel(QPainter& painter, QPointF baseline, const QString& text)
{
    if (painter.paintEngine()->type() != QPaintEngine::OpenGL2 || !drawSubpixelLabel(painter,baseline,text))
        painter.drawText(baseline,text);
}
} // namespace enc::qt
