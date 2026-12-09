// 桌面 GL 的线段端点规则、虚线片元距离和面纹理混合，与 OpenCPN 的 RenderGLLS/RenderToGLAP 一致。
#include "gl_chart_primitives.h"
#include "gl_chart_texture.h"
#include <QCache>
#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLPaintDevice>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEngine>
#include <QVector2D>
#include <cmath>

namespace enc::qt {
namespace {
struct Vertex {
    GLfloat x, y, startX, startY;
};
// 复用 Qt 的上下文资源管理。每个上下文拥有自己的程序、流缓冲和图案缓存。
class Device final : public QObject {
  public:
    explicit Device(QOpenGLContext& ctx) : QObject(&ctx), retired(deletionQueue(ctx.shareGroup()))
    {
        setObjectName(QStringLiteral("enc.gl.chartPrimitives"));
        auto& f = *ctx.functions();
        f.glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, widthRange);
        const auto v = ctx.format().version();
        hasSampler = ctx.isOpenGLES() ? v.first >= 3 : v >= qMakePair(3, 3);
        rowLength = !ctx.isOpenGLES() || v.first >= 3;
        pixelBuffer = v.first >= 3 || (!ctx.isOpenGLES() && v >= qMakePair(2, 1));
        // Qt 按当前 GL/ES 版本补充 GLSL 的精度兼容宏。
        static const char* vs = R"glsl(
            attribute highp vec4 vertex;
            uniform highp vec2 scale;
            uniform highp mat4 view;
            uniform highp mat4 model;
            uniform bool useMeters;
            uniform bool sounding;
            varying highp vec2 origin;

            void main() {
                if (sounding)
                    gl_Position = vec4(vertex.xy, 0., 1.);
                else if (useMeters)
                    gl_Position = view * model * vec4(vertex.xy, 0., 1.);
                else
                    gl_Position = vec4(vertex.xy * scale + vec2(-1., 1.), 0., 1.);
                origin = vertex.zw;
            }
        )glsl";
        static const char* fs = R"glsl(
            uniform lowp vec4 color;
            uniform highp vec2 cycle;
            uniform highp vec2 tileSize;
            uniform highp vec2 offset;
            uniform highp float height;
            uniform sampler2D tile;
            uniform bool sounding;
            varying highp vec2 origin;

            void main() {
                if (sounding) {
                    gl_FragColor = vec4(color.rgb, color.a * texture2D(tile, origin).a);
                } else if (tileSize.x > 0.) {
                    highp vec2 p = vec2(gl_FragCoord.x, height - gl_FragCoord.y);
                    lowp vec4 sampleColor = texture2D(tile, (p - offset) / tileSize);
                    gl_FragColor = vec4(sampleColor.rgb, sampleColor.a * color.a);
                } else {
                    if (cycle.x > 0. && mod(distance(gl_FragCoord.xy, origin), cycle.x) / cycle.x >= cycle.y)
                        discard;
                    gl_FragColor = color;
                }
            }
        )glsl";
        if (!program.addShaderFromSourceCode(QOpenGLShader::Vertex, vs) ||
            !program.addShaderFromSourceCode(QOpenGLShader::Fragment, fs))
            return;
        program.bindAttributeLocation("vertex", 0);
        ready = program.link() && buffer.create();
        buffer.setUsagePattern(QOpenGLBuffer::StreamDraw);
        vao.create();
    }
    QOpenGLShaderProgram program;
    QOpenGLBuffer buffer;
    QOpenGLVertexArrayObject vao;
    std::shared_ptr<RetiredTextures> retired;
    QCache<qint64, Texture> textures{16 * 1024};
    GLfloat widthRange[2]{1, 1};
    bool ready = false, hasSampler = false, rowLength = false, pixelBuffer = false;
};

// Qt 切换原生绘制时暂时关闭模板和剪刀。沿用当时已经写好的只读掩膜。
template <class Draw> bool paintNative(QPainter& p, Draw draw)
{
    auto* ctx = QOpenGLContext::currentContext();
    if (!ctx || !p.isActive() || p.paintEngine()->type() != QPaintEngine::OpenGL2 ||
        p.compositionMode() != QPainter::CompositionMode_SourceOver)
        return false;
    const auto* target = dynamic_cast<QOpenGLPaintDevice*>(p.paintEngine()->paintDevice());
    if (target ? target->paintFlipped() || target->context() != ctx
               : !dynamic_cast<QOpenGLWidget*>(p.device()))
        return false;
    auto& f = *ctx->extraFunctions();
    p.save();
    const auto stencil = f.glIsEnabled(GL_STENCIL_TEST), scissor = f.glIsEnabled(GL_SCISSOR_TEST);
    GLint func{}, ref{}, mask{}, box[4]{}, view[4]{}, front{}, back{}, active{}, bound{}, boundSampler{};
    GLint sr{}, sa{}, dr{}, da{}, er{}, ea{}, buffer{};
    GLfloat lineWidth{};
    const auto blend = f.glIsEnabled(GL_BLEND);
    f.glGetIntegerv(GL_VIEWPORT, view);
    f.glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
    f.glGetFloatv(GL_LINE_WIDTH, &lineWidth);
    f.glGetIntegerv(GL_STENCIL_WRITEMASK, &front);
    f.glGetIntegerv(GL_STENCIL_BACK_WRITEMASK, &back);
    if (stencil) {
        f.glGetIntegerv(GL_STENCIL_FUNC, &func);
        f.glGetIntegerv(GL_STENCIL_REF, &ref);
        f.glGetIntegerv(GL_STENCIL_VALUE_MASK, &mask);
    }
    if (scissor)
        f.glGetIntegerv(GL_SCISSOR_BOX, box);
    f.glGetIntegerv(GL_BLEND_SRC_RGB, &sr);
    f.glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);
    f.glGetIntegerv(GL_BLEND_DST_RGB, &dr);
    f.glGetIntegerv(GL_BLEND_DST_ALPHA, &da);
    f.glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);
    f.glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
    f.glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    f.glActiveTexture(GL_TEXTURE0);
    f.glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    p.beginNativePainting();
    auto* d = static_cast<Device*>(
        ctx->findChild<QObject*>(QStringLiteral("enc.gl.chartPrimitives"), Qt::FindDirectChildrenOnly));
    if (!d)
        d = new Device(*ctx);
    if (stencil) {
        f.glEnable(GL_STENCIL_TEST);
        f.glStencilMask(0);
        f.glStencilFunc(func, ref, mask);
    }
    if (scissor) {
        f.glEnable(GL_SCISSOR_TEST);
        f.glScissor(box[0], box[1], box[2], box[3]);
    }
    f.glEnable(GL_BLEND);
    f.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    f.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    f.glActiveTexture(GL_TEXTURE0);
    if (d->hasSampler) {
        f.glGetIntegerv(GL_SAMPLER_BINDING, &boundSampler);
        f.glBindSampler(0, 0);
    }
    bool ok = false;
    if (d->ready && view[2] > 0 && view[3] > 0 && d->program.bind()) {
        if (d->vao.isCreated())
            d->vao.bind();
        d->buffer.bind();
        d->program.enableAttributeArray(0);
        d->program.setAttributeBuffer(0, GL_FLOAT, 0, 4, sizeof(Vertex));
        d->program.setUniformValue("scale", QVector2D(2.f / view[2], -2.f / view[3]));
        d->program.setUniformValue("height", float(view[1] + view[3]));
        d->program.setUniformValue("useMeters", false);
        d->program.setUniformValue("sounding", false);
        ok = draw(*d, f, view);
        d->program.disableAttributeArray(0);
        if (d->vao.isCreated())
            d->vao.release();
        d->program.release();
    }
    f.glBindBuffer(GL_ARRAY_BUFFER, buffer);
    f.glLineWidth(lineWidth);
    f.glBindTexture(GL_TEXTURE_2D, bound);
    if (d->hasSampler)
        f.glBindSampler(0, boundSampler);
    f.glActiveTexture(active);
    f.glStencilMaskSeparate(GL_FRONT, front);
    f.glStencilMaskSeparate(GL_BACK, back);
    f.glBlendFuncSeparate(sr, dr, sa, da);
    f.glBlendEquationSeparate(er, ea);
    if (!blend)
        f.glDisable(GL_BLEND);
    p.endNativePainting();
    p.restore();
    return ok;
}
}

bool drawChartGlLines(QPainter& p, const QPainterPath& path, QColor color, double width, double period,
                      double fraction, const GlLinePlacement* placement)
{
    const auto transform = p.deviceTransform();
    if (transform.type() > QTransform::TxScale || transform.m11() == 0 || transform.m22() == 0)
        return false;
    return paintNative(p, [&](Device& d, QOpenGLExtraFunctions& f, const GLint* v) {
        if (std::round(width) > d.widthRange[1])
            return false;
        const bool useMeters = placement && period == 0.;
        QPointF physicalOrigin;
        QSizeF physicalScale;
        if (useMeters) {
            physicalOrigin = transform.map(placement->origin);
            physicalScale = {placement->pixelScale.width() * transform.m11(),
                             placement->pixelScale.height() * transform.m22()};
            QMatrix4x4 view;
            view.scale(2.f / v[2], -2.f / v[3], 1.f);
            view.translate(-v[2] / 2.f, -v[3] / 2.f);
            QMatrix4x4 model;
            // RenderGLLS 先以 float 保存相机位移，再加视口整数半宽高。
            model(0, 3) = float(physicalOrigin.x() - v[2] / 2) + v[2] / 2;
            model(1, 3) = float(physicalOrigin.y() - v[3] / 2) + v[3] / 2;
            model(0, 0) = float(physicalScale.width());
            model(1, 1) = float(physicalScale.height());
            d.program.setUniformValue("view", view);
            d.program.setUniformValue("model", model);
            d.program.setUniformValue("useMeters", true);
        }
        const auto position = [&](QPointF screen) {
            if (!useMeters)
                return screen;
            return QPointF((screen.x() - physicalOrigin.x()) / physicalScale.width(),
                           (screen.y() - physicalOrigin.y()) / physicalScale.height());
        };
        QVector<Vertex> vertices;
        const auto clip = (p.hasClipping() ? p.clipBoundingRect() : QRectF(p.window()))
                              .adjusted(-width, -width, width, width);
        for (int i = 1; i < path.elementCount(); ++i) {
            const auto e = path.elementAt(i);
            if (!e.isLineTo())
                continue;
            const QPointF start = path.elementAt(i - 1), end = e;
            if (start == end || std::max(start.x(), end.x()) < clip.left() ||
                std::min(start.x(), end.x()) > clip.right() || std::max(start.y(), end.y()) < clip.top() ||
                std::min(start.y(), end.y()) > clip.bottom())
                continue;
            const auto a = transform.map(start), b = transform.map(end);
            const auto x = GLfloat(v[0] + a.x()), y = GLfloat(v[1] + v[3] - a.y());
            const auto p1 = position(a), p2 = position(b);
            vertices.push_back({GLfloat(p1.x()), GLfloat(p1.y()), x, y});
            vertices.push_back({GLfloat(p2.x()), GLfloat(p2.y()), x, y});
        }
        if (vertices.isEmpty())
            return true;
        color.setAlphaF(color.alphaF() * p.opacity());
        d.program.setUniformValue("color", color);
        d.program.setUniformValue("cycle", QVector2D(period, fraction));
        d.program.setUniformValue("tileSize", QVector2D());
        d.buffer.allocate(vertices.constData(), vertices.size() * int(sizeof(Vertex)));
        f.glLineWidth(GLfloat(width));
        f.glDrawArrays(GL_LINES, 0, vertices.size());
        return true;
    });
}

// 两类纹理分别以自己的 QImage 缓存，测深取线性采样，面图案取最近邻。
static bool bindChartTexture(Device& d, QOpenGLExtraFunctions& f, const QImage& tile, GLint filter)
{
    d.retired->collect(f);
    auto* texture = d.textures.object(tile.cacheKey());
    if (!texture) {
        texture = new Texture;
        texture->group = QOpenGLContext::currentContext()->shareGroup();
        texture->retired = d.retired;
        f.glGenTextures(1, &texture->name);
        if (!texture->name) {
            delete texture;
            return false;
        }
        f.glBindTexture(GL_TEXTURE_2D, texture->name);
        f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        f.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        uploadTightRgba(f, d.pixelBuffer, d.rowLength, tile);
        if (!d.textures.insert(tile.cacheKey(), texture, std::max(1, int(tile.sizeInBytes() / 1024))))
            return false;
    }
    f.glBindTexture(GL_TEXTURE_2D, texture->name);
    return true;
}

// 按原版 RenderMPSArray 的矩阵运算次序量化顶点，以原字色 / 256 乘设备字形的透明度。
bool drawChartGlDigits(QPainter& painter, QPointF anchor, const QImage& atlas,
                       const QVector<GlDigit>& digits, QColor color)
{
    const auto xf=painter.deviceTransform();
    if (xf.type()>QTransform::TxScale || xf.m11()<=0 || xf.m22()<=0) return false;
    const auto physical=xf.map(anchor);
    return paintNative(painter,[&](Device& d,QOpenGLExtraFunctions& f,const GLint* view) {
        if (!bindChartTexture(d,f,atlas,GL_LINEAR)) return false;
        d.program.setUniformValue("sounding",true);
        d.program.setUniformValue("tile",0);
        d.program.setUniformValue("color",QVector4D(color.red()/256.f,color.green()/256.f,color.blue()/256.f,painter.opacity()));
        QVector<Vertex> vertices;
        vertices.reserve(digits.size()*6);
        const float sx=2.f/view[2],sy=-2.f/view[3];
        for (const auto& digit : digits) {
            const auto& src=digit.source;
            const float x=std::fma(sx,float(physical.x())+digit.offset.x(),sx*float(-view[2]*.5));
            const float y=std::fma(sy,float(physical.y())+digit.offset.y(),sy*float(-view[3]*.5));
            const auto corner=[&](int u,int v) -> Vertex {
                return {std::fma(sx,float(u),x),std::fma(sy,float(v),y),
                        float(src.x()+u)/atlas.width(),float(src.y()+v)/atlas.height()};
            };
            const auto tl=corner(0,0),tr=corner(src.width(),0),bl=corner(0,src.height()),br=corner(src.width(),src.height());
            vertices << tl << tr << bl << bl << tr << br;
        }
        d.buffer.allocate(vertices.constData(),vertices.size()*int(sizeof(Vertex)));
        f.glDrawArrays(GL_TRIANGLES,0,vertices.size());
        return true;
    });
}

bool drawChartGlPattern(QPainter& p, const QImage& tile, QRectF bounds, QPointF origin)
{
    const auto xf = p.deviceTransform();
    if (xf.type() > QTransform::TxScale || xf.m11() <= 0 || xf.m22() <= 0)
        return false;
    p.save();
    bounds = xf.mapRect(bounds);
    const bool ok = paintNative(p, [&](Device& d, QOpenGLExtraFunctions& f, const GLint* v) {
        if (!bindChartTexture(d,f,tile,GL_NEAREST)) return false;
        d.program.setUniformValue("tile", 0);
        d.program.setUniformValue("tileSize", QVector2D(tile.width(), tile.height()));
        d.program.setUniformValue("offset", QVector2D(v[0] + origin.x(), origin.y()));
        d.program.setUniformValue("color", QVector4D(1, 1, 1, p.opacity()));
        const auto l = GLfloat(bounds.left()), r = GLfloat(bounds.right()), t = GLfloat(bounds.top()),
                   b = GLfloat(bounds.bottom());
        const Vertex quad[] = {{l, t, 0, 0}, {l, b, 0, 0}, {r, t, 0, 0}, {r, b, 0, 0}};
        d.buffer.allocate(quad, sizeof(quad));
        f.glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        return true;
    });
    p.restore();
    return ok;
}
}
