// 在宿主创建的 GL 上下文和颜色附件内复验裁剪、颜色合成、状态隔离和上下文重建。
#include <enc/gl/overlay_renderer.h>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QtTest>

namespace {
using enc::gl::Frame;
using enc::gl::OverlayRenderer;
using enc::gl::Vertex;

// 两个半透明三角形盖住整个视口，用蓝底验证正确混合以及裁剪边界。
std::vector<Vertex> quad()
{
    std::vector<Vertex> result;
    for (const QPoint p : {QPoint(-1,-1), {1,-1}, {1,1}, {-1,-1}, {1,1}, {-1,1}})
        result.push_back({float(p.x()), float(p.y()), 0, 0, 1, 0, 0, .5f});
    return result;
}

// 根据当前进程选择的平台创建真实上下文和离屏表面，不依赖某个 QOpenGLWidget。
class HostContext {
public:
    bool start()
    {
        QSurfaceFormat format;
        if (QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES) {
            format.setRenderableType(QSurfaceFormat::OpenGLES);
            format.setVersion(3, 0);
        } else {
            format.setRenderableType(QSurfaceFormat::OpenGL);
            format.setVersion(3, 3);
            format.setProfile(QSurfaceFormat::CoreProfile);
        }
        context.setFormat(format);
        if (!context.create()) return false;
        surface.setFormat(context.format());
        surface.create();
        return surface.isValid() && context.makeCurrent(&surface);
    }

    enc::gl::ResolveProc resolver()
    {
        return [this](const char* name) { return context.getProcAddress(name); };
    }

    QOffscreenSurface surface;
    QOpenGLContext context;
};

// 宿主自己会在同一帧继续绘图，逐项记录恰好会被海图层使用的状态与目标。
std::vector<GLint> state(QOpenGLExtraFunctions& gl)
{
    std::vector<GLint> values;
    for (GLenum key : {GL_CURRENT_PROGRAM, GL_VERTEX_ARRAY_BINDING, GL_ARRAY_BUFFER_BINDING,
                       GL_FRAMEBUFFER_BINDING, GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_EQUATION_RGB,
                       GL_BLEND_SRC_ALPHA, GL_BLEND_DST_ALPHA, GL_BLEND_EQUATION_ALPHA}) {
        GLint value;
        gl.glGetIntegerv(key, &value);
        values.push_back(value);
    }
    for (GLenum key : {GL_VIEWPORT, GL_SCISSOR_BOX, GL_COLOR_WRITEMASK}) {
        GLint box[4];
        gl.glGetIntegerv(key, box);
        values.insert(values.end(), box, box+4);
    }
    for (GLenum key : {GL_CULL_FACE,GL_STENCIL_TEST,GL_DEPTH_TEST,GL_BLEND,GL_SCISSOR_TEST})
        values.push_back(gl.glIsEnabled(key));
    return values;
}
}

// 验证对 Qt 没有链接依赖的 SDK 在真实桌面 GL 或 ES 下遵守宿主的一帧约定。
class NativeOverlayTest final : public QObject {
    Q_OBJECT
private slots:
    void compositingAndLifecycle()
    {
        OverlayRenderer layer;
        std::string error;
        Frame frame;
        frame.localToClip = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        frame.scissor = {8,8,40,40};
        for (int generation = 0; generation < 2; ++generation) {
            HostContext host;
            const bool current = host.start();
            if (!current && QGuiApplication::platformName() == "offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
                QSKIP("The headless Qt platform has no GL context; run in a desktop session or Xvfb.");
            QVERIFY2(current, "expected a working desktop GL or OpenGL ES 3 context");
            const bool es = host.context.isOpenGLES();
            auto& gl = *host.context.extraFunctions();
            gl.initializeOpenGLFunctions();
            const auto requested = qgetenv("ENC_EXPECT_GL_API");
            if (!requested.isEmpty())
                QCOMPARE(es, requested == "es");
            qInfo() << "GL" << reinterpret_cast<const char*>(gl.glGetString(GL_VERSION))
                    << reinterpret_cast<const char*>(gl.glGetString(GL_RENDERER));
            QVERIFY(!layer.initialize([](const char*) -> enc::gl::Proc { return nullptr; }, es, error));
            QVERIFY(!error.empty());
            QOpenGLFramebufferObject fbo(QSize(64,64), QOpenGLFramebufferObject::CombinedDepthStencil);
            QVERIFY(fbo.isValid() && fbo.bind());
            gl.glViewport(0,0,64,64);
            gl.glClearColor(0,0,1,1);
            gl.glClear(GL_COLOR_BUFFER_BIT);
            GLuint vao = 0, buffer = 0;
            gl.glGenVertexArrays(1, &vao);
            gl.glBindVertexArray(vao);
            gl.glGenBuffers(1, &buffer);
            gl.glBindBuffer(GL_ARRAY_BUFFER, buffer);
            gl.glEnable(GL_SCISSOR_TEST);
            gl.glScissor(20,14,37,40);
            gl.glEnable(GL_DEPTH_TEST);
            gl.glEnable(GL_STENCIL_TEST);
            gl.glEnable(GL_CULL_FACE);
            gl.glDisable(GL_BLEND);
            gl.glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_SUBTRACT);
            gl.glColorMask(GL_FALSE,GL_TRUE,GL_FALSE,GL_TRUE);
            const auto before = state(gl);
            QVERIFY2(layer.initialize(host.resolver(), es, error), error.c_str());
            QVERIFY2(layer.upload(quad(), error), error.c_str());
            layer.draw(frame);
            QCOMPARE(state(gl), before);
            QCOMPARE(gl.glGetError(), GLenum(GL_NO_ERROR));

            // FBO 的 (x,y) 与 Qt 图像的行方向相反；每个像素都须落在两个裁剪框的交集内。
            const auto image = fbo.toImage();
            QVERIFY(!image.isNull());
            for (int y = 0; y < 64; ++y) {
                for (int x = 0; x < 64; ++x) {
                    const auto pixel = image.pixelColor(x,63-y);
                    if (x >= 20 && x < 48 && y >= 14 && y < 48) {
                        QVERIFY(std::abs(pixel.red()-128) <= 1 && pixel.green() == 0 &&
                                std::abs(pixel.blue()-127) <= 1 && pixel.alpha() == 255);
                    } else {
                        QCOMPARE(pixel, QColor(Qt::blue));
                    }
                }
            }
            if (generation == 0)
                layer.contextLost();
            else
                layer.release();
            gl.glDeleteBuffers(1,&buffer);
            gl.glDeleteVertexArrays(1,&vao);
        }
    }
};

QTEST_MAIN(NativeOverlayTest)
#include "native_overlay_test.moc"
