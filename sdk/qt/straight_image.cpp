// 用直通道 RGBA 先线性采样，再在硬件混合阶段乘源 alpha，与 OpenCPN 的纹理 pass 一致。
#include "straight_image.h"
#include "gl_chart_texture.h"
#include <QCache>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLPaintDevice>
#include <QOpenGLTextureBlitter>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPaintEngine>
#include <atomic>
#include <vector>
#include <QPointer>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace enc::qt {
namespace {
// 每个上下文拥有自己的 VAO、着色器和最近使用的纹理，正常命中无需同步其他绘图线程。
class SpriteDevice final : public QObject {
public:
    explicit SpriteDevice(QOpenGLContext& ctx) : QObject(&ctx), retired(deletionQueue(ctx.shareGroup())) {
        ctx.functions()->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSide);
        const auto v = ctx.format().version();
        rowLength = !ctx.isOpenGLES() || v.first >= 3;
        pixelBuffer = v.first >= 3 || (!ctx.isOpenGLES() && v >= qMakePair(2,1));
        samplers = (ctx.isOpenGLES() ? v.first >= 3 : v >= qMakePair(3,3)) || ctx.hasExtension("GL_ARB_sampler_objects");
    }
    static SpriteDevice& get(QOpenGLContext& ctx) {
        const auto name = QStringLiteral("enc.qt.straightImageDevice");
        if (auto* child = ctx.findChild<QObject*>(name, Qt::FindDirectChildrenOnly))
            return *static_cast<SpriteDevice*>(child);
        auto* device = new SpriteDevice(ctx);
        device->setObjectName(name);
        return *device;
    }
    QOpenGLTextureBlitter blitter;
    std::shared_ptr<RetiredTextures> retired;
    QCache<QPair<qint64, bool>, Texture> images{32 * 1024}; // 单位 KiB。
    GLint maxSide = 0;
    bool rowLength, pixelBuffer, samplers;
};

// 仅首次上传时补齐字形边距。透明像素保持字色，分数像素处的插值不会引入黑边。
const Texture* texture(SpriteDevice& device, QOpenGLContext& ctx, const QImage& source, bool repeat, QSize textExtent)
{
    const auto key = qMakePair(source.cacheKey(), repeat);
    device.retired->collect(*ctx.functions());
    if (auto* cached = device.images.object(key)) return cached;
    if (source.width() > device.maxSide || source.height() > device.maxSide) return {};
    const auto nextPower = [](int n) { int side = 1; while (side < n) side *= 2; return side; };
    const QSize extent = textExtent.isValid() ? textExtent : repeat ?
        QSize(nextPower(source.width()), nextPower(source.height())) : source.size();
    const auto bytes = qint64(extent.width()) * extent.height() * 4;
    if (bytes > qint64(device.images.maxCost()) * 1024 ||
        extent.width() > device.maxSide || extent.height() > device.maxSide) return {};
    QImage image = source.convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    if (extent.width()<image.width() || extent.height()<image.height()) image=image.copy(QRect(QPoint(),extent));
    if (extent != image.size() || image.bytesPerLine() != image.width() * 4) {
        QImage packed(extent, QImage::Format_RGBA8888);
        if (packed.isNull()) return {};
        auto color = image.pixelColor(0, 0);
        color.setAlpha(0);
        packed.fill(color);
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(packed.scanLine(y), image.constScanLine(y), size_t(image.width()) * 4);
        image = packed;
    }
    auto result = std::make_unique<Texture>();
    result->group = ctx.shareGroup();
    result->retired = device.retired;
    result->extent = extent;
    auto& gl = *ctx.extraFunctions();
    gl.glGenTextures(1, &result->name);
    if (!result->name) return {};
    gl.glBindTexture(GL_TEXTURE_2D, result->name);
    uploadTightRgba(gl, device.pixelBuffer, device.rowLength, image);
    const auto wrap = repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    auto* entry = result.get();
    device.images.insert(key, result.release(), int((bytes + 1023) / 1024));
    return entry;
}

// Qt 的 native painting 会关掉模板与剪刀测试。先保存实际生效的裁剪，原模板只读使用。
struct PainterClip {
    GLboolean stencil, scissor;
    GLint func = 0, ref = 0, mask = 0, box[4]{}, viewport[4]{};
    explicit PainterClip(QOpenGLExtraFunctions& gl) : stencil(gl.glIsEnabled(GL_STENCIL_TEST)), scissor(gl.glIsEnabled(GL_SCISSOR_TEST)) {
        gl.glGetIntegerv(GL_VIEWPORT, viewport);
        if (scissor) gl.glGetIntegerv(GL_SCISSOR_BOX, box);
        if (stencil) {
            gl.glGetIntegerv(GL_STENCIL_FUNC, &func);
            gl.glGetIntegerv(GL_STENCIL_REF, &ref);
            gl.glGetIntegerv(GL_STENCIL_VALUE_MASK, &mask);
        }
    }
    void apply(QOpenGLExtraFunctions& gl) const {
        if (scissor) { gl.glEnable(GL_SCISSOR_TEST); gl.glScissor(box[0],box[1],box[2],box[3]); }
        if (stencil) {
            gl.glEnable(GL_STENCIL_TEST);
            gl.glStencilMask(0);
            gl.glStencilFunc(func,ref,mask);
        }
    }
};
}

void drawStraightImages(QPainter& painter, const StraightImage* sprites, int count)
{
    if (!count || !painter.isActive()) return;
    const auto fallback = [&](int first) {
        for (int i = first; i < count; ++i) {
            const auto& sprite = sprites[i];
            if (sprite.sourceRect.isEmpty()) painter.drawImage(sprite.target,sprite.source);
            else {
                // Qt 光栅引擎在传入的源矩形边界钳制采样。供它读取相邻纹素，再裁掉额外的几何。
                const auto& src = sprite.sourceRect;
                const auto padded = src.adjusted(-1,-1,1,1).intersected(sprite.source.rect());
                const auto sx = sprite.target.width()/src.width(), sy = sprite.target.height()/src.height();
                const auto expanded = sprite.target.adjusted((padded.left()-src.left())*sx, (padded.top()-src.top())*sy,
                    (padded.right()-src.right())*sx, (padded.bottom()-src.bottom())*sy);
                painter.save();
                painter.setClipRect(sprite.target,Qt::IntersectClip);
                painter.drawImage(expanded,sprite.source,padded);
                painter.restore();
            }
        }
    };
    auto* ctx = QOpenGLContext::currentContext();
    auto* engine = painter.paintEngine();
    const auto transform = painter.deviceTransform();
    auto* device = dynamic_cast<QOpenGLPaintDevice*>(engine->paintDevice());
    if (!device) device = dynamic_cast<QOpenGLPaintDevice*>(painter.device());
    const bool supportedTarget = device ? !device->paintFlipped() && device->context() == ctx
                                        : dynamic_cast<QOpenGLWidget*>(painter.device()) != nullptr;
    if (!ctx || engine->type() != QPaintEngine::OpenGL2 || !supportedTarget ||
        painter.compositionMode() != QPainter::CompositionMode_SourceOver ||
        transform.type() > QTransform::TxScale || transform.m11() <= 0 || transform.m22() <= 0) {
        fallback(0);
        return;
    }
    painter.save(); // 让 Qt 激活当前设备并落实宿主裁剪。
    auto& gl = *ctx->extraFunctions();
    auto& gpu = SpriteDevice::get(*ctx);
    const PainterClip clip(gl);
    const GLboolean blended = gl.glIsEnabled(GL_BLEND);
    GLint active, bound, sampler = 0, front, back, srcRgb, srcA, dstRgb, dstA, eqRgb, eqA;
    gl.glGetIntegerv(GL_STENCIL_WRITEMASK, &front);
    gl.glGetIntegerv(GL_STENCIL_BACK_WRITEMASK, &back);
    gl.glGetIntegerv(GL_BLEND_SRC_RGB, &srcRgb);
    gl.glGetIntegerv(GL_BLEND_SRC_ALPHA, &srcA);
    gl.glGetIntegerv(GL_BLEND_DST_RGB, &dstRgb);
    gl.glGetIntegerv(GL_BLEND_DST_ALPHA, &dstA);
    gl.glGetIntegerv(GL_BLEND_EQUATION_RGB, &eqRgb);
    gl.glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &eqA);
    gl.glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    if (gpu.samplers) gl.glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
    gl.glActiveTexture(active);
    painter.beginNativePainting();
    gl.glActiveTexture(GL_TEXTURE0);
    if (gpu.samplers) gl.glBindSampler(0,0);
    int next = 0;
    if (gpu.blitter.isCreated() || gpu.blitter.create()) {
        clip.apply(gl);
        gl.glEnable(GL_BLEND);
        gl.glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
        // RGB 按上游直通道混合，alpha 用 SourceOver，透明底图可再叠到宿主。
        gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        const QRect viewport(clip.viewport[0],clip.viewport[1],clip.viewport[2],clip.viewport[3]);
        gpu.blitter.bind();
        gpu.blitter.setOpacity(float(painter.opacity()));
        for (; next < count; ++next) {
            const auto& sprite = sprites[next];
            if (sprite.source.isNull() || sprite.target.isEmpty()) continue;
            auto tex = texture(gpu, *ctx, sprite.source, sprite.ink != ImageInk::Symbol, sprite.textureExtent);
            if (!tex) break;
            const auto physical = transform.mapRect(sprite.target);
            if (!sprite.sourceRect.isEmpty()) {
                // RenderRasterSymbol 将图集四个边界分别以 float 归一化。上传首行对应 V=0。
                const auto& r = sprite.sourceRect;
                const float u0 = float(r.x())/tex->extent.width(), u1 = float(r.x()+r.width())/tex->extent.width();
                const float v0 = float(r.y())/tex->extent.height(), v1 = float(r.y()+r.height())/tex->extent.height();
                QMatrix3x3 uv;
                uv(0,0)=u0-u1; uv(0,2)=u1;
                uv(1,1)=v0-v1; uv(1,2)=v1;
                // 镜像几何和 UV 保持图像方向，使用上游三角带的右上至左下对角线。
                auto model=QOpenGLTextureBlitter::targetTransform(physical,viewport);
                model.scale(-1,1,1);
                gpu.blitter.blit(tex->name,model,uv);
                continue;
            }
            const QRectF quad(physical.topLeft(), QSizeF(physical.width()*tex->extent.width()/sprite.source.width(),
                                                        physical.height()*tex->extent.height()/sprite.source.height()));
            gpu.blitter.blit(tex->name, QOpenGLTextureBlitter::targetTransform(quad,viewport), QOpenGLTextureBlitter::OriginTopLeft);
        }
        gpu.blitter.release();
    }
    gl.glBindTexture(GL_TEXTURE_2D, bound);
    if (gpu.samplers) gl.glBindSampler(0, sampler);
    gl.glActiveTexture(active);
    gl.glStencilMaskSeparate(GL_FRONT, front);
    gl.glStencilMaskSeparate(GL_BACK, back);
    gl.glBlendEquationSeparate(eqRgb,eqA);
    gl.glBlendFuncSeparate(srcRgb,dstRgb,srcA,dstA);
    if (blended) gl.glEnable(GL_BLEND); else gl.glDisable(GL_BLEND);
    painter.endNativePainting();
    painter.restore();
    fallback(next);
}
}
