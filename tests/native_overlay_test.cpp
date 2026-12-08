// 在宿主创建的 GL 上下文和颜色附件内复验裁剪、颜色合成、状态隔离和上下文重建。
#include <enc/gl/overlay_renderer.h>
#include <enc/gl/map_camera.h>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QtTest>

namespace {
using enc::gl::Frame;
using enc::gl::OverlayRenderer;
using enc::gl::SymbolAtlas;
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
                       GL_BLEND_SRC_ALPHA, GL_BLEND_DST_ALPHA, GL_BLEND_EQUATION_ALPHA,
                       GL_ACTIVE_TEXTURE, GL_TEXTURE_BINDING_2D, GL_SAMPLER_BINDING,
                       GL_PIXEL_UNPACK_BUFFER_BINDING, GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH,
                       GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SKIP_ROWS}) {
        GLint value;
        gl.glGetIntegerv(key, &value);
        values.push_back(value);
    }
    // 绘制临时选择零号单元；宿主的活动单元可能是另一个，两个都要核对。
    GLint active = 0, texture = 0, sampler = 0;
    gl.glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    gl.glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
    gl.glActiveTexture(active);
    values.push_back(texture);
    values.push_back(sampler);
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
    // 一倍与二倍密度、非中心锚点和跨日期线的相机使用同一套世界与比例尺换算。
    void mapCamera() {
        using enc::gl::northUpMercatorView;
        const auto equator=northUpMercatorView({180,0},{200,150},400,300,2,1,96,0,0);
        QVERIFY(equator);
        QCOMPARE(equator->worldPixels,2048.);
        QCOMPARE(equator->centerX,1.); QCOMPARE(equator->centerY,.5);
        const auto retina=northUpMercatorView({180,0},{400,300},800,600,2,2,192,360,0);
        QVERIFY(retina); QCOMPARE(retina->scaleDenominator,equator->scaleDenominator);
        const auto offset=northUpMercatorView({540,0},{99,162},400,300,2,1,96,0,0);
        QVERIFY(offset);
        QCOMPARE((2.-offset->centerX)*2048.+200.,99.);
        QCOMPARE((.5-offset->centerY)*2048.+150.,162.);
        QVERIFY(!northUpMercatorView({0,86},{0,0},1,1,2,2,192,0,0));
        QVERIFY(!northUpMercatorView({0,0},{0,0},1,1,2,2,192,15,0));
        QVERIFY(!northUpMercatorView({0,0},{0,0},1,1,2,2,192,0,30));
    }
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
            QVERIFY(layer.supportsLineWidth(1.f));
            if (!es) {
                GLint flags=0;
                gl.glGetIntegerv(0x821e,&flags); // GL_CONTEXT_FLAGS，桌面 GL 3+。
                if (flags & 1) QVERIFY(!layer.supportsLineWidth(2.f));
            }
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

            // 两行两列的源图检验顶部方位、半透明预乘、全透明与线性插值。
            const SymbolAtlas atlas{2, 2, {255,0,0,128, 0,255,0,128, 255,0,255,0, 255,255,255,255}};
            auto textured = quad();
            for (auto& vertex : textured) {
                vertex.r = vertex.g = vertex.b = vertex.a = 1;
                vertex.u = (vertex.x + 1) * .5f;
                vertex.v = (1 - vertex.y) * .5f;
            }
            // 同一批次再追加小块绿底，验证纯色指令不会意外采样图集。
            for (auto vertex : quad()) {
                vertex.x *= .1f;
                vertex.y = vertex.y * .1f - .65f;
                vertex.r = 0;
                vertex.g = vertex.a = 1;
                textured.push_back(vertex);
            }
            QVERIFY(fbo.bind());
            gl.glDisable(GL_SCISSOR_TEST);
            gl.glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
            gl.glClearColor(0,0,1,1);
            gl.glClear(GL_COLOR_BUFFER_BIT);
            GLuint hostTextures[2]{}, sampler = 0, pbo = 0;
            gl.glGenTextures(2, hostTextures);
            gl.glGenSamplers(1, &sampler);
            gl.glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            gl.glActiveTexture(GL_TEXTURE0);
            gl.glBindTexture(GL_TEXTURE_2D, hostTextures[0]);
            gl.glBindSampler(0, sampler);
            gl.glActiveTexture(GL_TEXTURE2);
            gl.glBindTexture(GL_TEXTURE_2D, hostTextures[1]);
            gl.glGenBuffers(1, &pbo);
            gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
            gl.glBufferData(GL_PIXEL_UNPACK_BUFFER, 64, nullptr, GL_STATIC_DRAW);
            gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
            gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, 5);
            gl.glPixelStorei(GL_UNPACK_SKIP_PIXELS, 1);
            gl.glPixelStorei(GL_UNPACK_SKIP_ROWS, 2);
            const auto beforeTexture = state(gl);
            QVERIFY2(layer.upload(textured, error, atlas), error.c_str());
            QCOMPARE(state(gl), beforeTexture);
            QVERIFY(!layer.upload(textured, error, {2,2,{255}}));
            QVERIFY(!layer.upload(textured, error));
            Frame whole = frame;
            whole.scissor = {0,0,64,64};
            layer.draw(whole);
            QCOMPARE(state(gl), beforeTexture);
            QCOMPARE(gl.glGetError(), GLenum(GL_NO_ERROR));
            const auto sampled = fbo.toImage();
            const auto red = sampled.pixelColor(4,4), green = sampled.pixelColor(59,4);
            QVERIFY(std::abs(red.red()-128) <= 1 && red.green()==0 && std::abs(red.blue()-127) <= 1);
            QVERIFY(green.red()==0 && std::abs(green.green()-128) <= 1 && std::abs(green.blue()-127) <= 1);
            const auto middle = sampled.pixelColor(31,4);
            QVERIFY(std::abs(middle.red()-66) <= 2 && std::abs(middle.green()-62) <= 2);
            QCOMPARE(sampled.pixelColor(4,59), QColor(Qt::blue));
            // 左侧红色和全透明的洋红色之间，过滤只减弱红色，透明像素自身的蓝色不渗出。
            const auto fade = sampled.pixelColor(4,31);
            QVERIFY(std::abs(fade.red()-66) <= 2 && fade.green()==0 && std::abs(fade.blue()-189) <= 2);
            QCOMPARE(sampled.pixelColor(59,59), QColor(Qt::white));
            QCOMPARE(sampled.pixelColor(32,53), QColor(0,255,0));
            gl.glDeleteBuffers(1,&pbo);
            gl.glDeleteTextures(2,hostTextures);
            gl.glDeleteSamplers(1,&sampler);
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
