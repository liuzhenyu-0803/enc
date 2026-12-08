// 使用宿主提供的 GL 入口，将海图三角形直接合成到当前颜色附件。
#include <enc/gl/overlay_renderer.h>

// 部分 Khronos 头默认只给出函数指针类型；这里以原型取得精确的平台调用约定。
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES
#endif
#if __has_include(<GLES3/gl3.h>)
#include <GLES3/gl3.h>
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GL/glcorearb.h>
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace enc::gl {
namespace {

// 只从当前上下文解析本后端实际使用的 GL 函数，桌面与 ES 共用同一套调用。
struct Gl {
#define ENC_GL_FUNCTIONS(F) \
    F(GetString) F(CreateShader) F(ShaderSource) F(CompileShader) F(GetShaderiv) F(GetShaderInfoLog) \
    F(DeleteShader) F(CreateProgram) F(AttachShader) F(BindAttribLocation) F(LinkProgram) \
    F(GetProgramiv) F(GetProgramInfoLog) F(GetUniformLocation) F(DeleteProgram) F(UseProgram) \
    F(GenVertexArrays) F(DeleteVertexArrays) F(BindVertexArray) F(GenBuffers) F(DeleteBuffers) \
    F(BindBuffer) F(BufferData) F(GetBufferParameteriv) F(VertexAttribPointer) F(EnableVertexAttribArray) \
    F(GetIntegerv) F(GetBooleanv) F(IsEnabled) F(Enable) F(Disable) F(Scissor) F(ColorMask) \
    F(BlendEquationSeparate) F(BlendFuncSeparate) F(UniformMatrix4fv) F(Uniform2fv) F(DrawArrays)
#define ENC_DECLARE(name) decltype(&::gl##name) name = nullptr;
    ENC_GL_FUNCTIONS(ENC_DECLARE)
#undef ENC_DECLARE

    // 指出缺少的具体入口，便于宿主区别上下文能力与着色器错误。
    bool load(const ResolveProc& resolve, std::string& error)
    {
#define ENC_RESOLVE(name) \
        name = reinterpret_cast<decltype(name)>(resolve("gl" #name)); \
        if (!name) { error = "Missing GL function: gl" #name; return false; }
        ENC_GL_FUNCTIONS(ENC_RESOLVE)
#undef ENC_RESOLVE
        return true;
    }
#undef ENC_GL_FUNCTIONS
};

constexpr char vertexBody[] = R"(
ENC_IN vec2 aWorld;
ENC_IN vec2 aOffset;
ENC_IN vec4 aColor;
ENC_OUT vec4 vColor;
uniform mat4 uLocalToClip;
uniform vec2 uSymbolToClip;
void main() {
    vec4 clip = uLocalToClip * vec4(aWorld, 0.0, 1.0);
    clip.xy += aOffset * uSymbolToClip * clip.w;
    gl_Position = clip;
    vColor = aColor;
}
)";

constexpr char fragmentBody[] = R"(
ENC_IN vec4 vColor;
void main() {
    ENC_COLOR = vec4(vColor.rgb * vColor.a, vColor.a);
}
)";

// 按宿主的着色语言编译相同的运算；旧桌面兼容上下文沿用 GLSL 1.20。
GLuint compileShader(const Gl& gl, GLenum type, const char* version, bool legacy, std::string& error)
{
    const bool vertex = type == GL_VERTEX_SHADER;
    const char* syntax = nullptr;
    if (vertex)
        syntax = legacy ? "#define ENC_IN attribute\n#define ENC_OUT varying\n" :
                          "#define ENC_IN in\n#define ENC_OUT out\n";
    else
        syntax = legacy ? "#define ENC_IN varying\n#define ENC_COLOR gl_FragColor\n" :
                          "#define ENC_IN in\nout vec4 encColor;\n#define ENC_COLOR encColor\n";
    const char* source[] = {version, syntax, vertex ? vertexBody : fragmentBody};
    const GLuint shader = gl.CreateShader(type);
    if (!shader) {
        error = "Could not create chart shader";
        return 0;
    }
    gl.ShaderSource(shader, 3, source, nullptr);
    gl.CompileShader(shader);
    GLint compiled = 0;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled)
        return shader;
    GLchar log[2048]{};
    gl.GetShaderInfoLog(shader, sizeof(log), nullptr, log);
    error = std::string(vertex ? "Vertex shader: " : "Fragment shader: ") + log;
    gl.DeleteShader(shader);
    return 0;
}

// 创建图层私有的着色程序，固定属性下标以便在网格上传时建立 VAO。
GLuint createProgram(const Gl& gl, const char* version, bool legacy, std::string& error)
{
    const auto vertex = compileShader(gl, GL_VERTEX_SHADER, version, legacy, error);
    if (!vertex)
        return 0;
    const auto fragment = compileShader(gl, GL_FRAGMENT_SHADER, version, legacy, error);
    if (!fragment) {
        gl.DeleteShader(vertex);
        return 0;
    }
    const GLuint program = gl.CreateProgram();
    if (program) {
        gl.AttachShader(program, vertex);
        gl.AttachShader(program, fragment);
        gl.BindAttribLocation(program, 0, "aWorld");
        gl.BindAttribLocation(program, 1, "aOffset");
        gl.BindAttribLocation(program, 2, "aColor");
        gl.LinkProgram(program);
    }
    gl.DeleteShader(vertex);
    gl.DeleteShader(fragment);
    if (!program) {
        error = "Could not create chart program";
        return 0;
    }
    GLint linked = 0;
    gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked)
        return program;
    GLchar log[2048]{};
    gl.GetProgramInfoLog(program, sizeof(log), nullptr, log);
    error = std::string("Chart program link: ") + log;
    gl.DeleteProgram(program);
    return 0;
}

// 共用宿主帧缓冲时，图层只能缩小已启用的剪裁范围。用宽整型计算两个上界之差。
std::array<int, 4> clipRect(std::array<int, 4> area, const GLint* host)
{
    for (int axis = 0; axis < 2; ++axis) {
        const int start = std::max(area[axis], host[axis]);
        const auto end = std::min(std::int64_t(area[axis]) + area[axis + 2],
                                  std::int64_t(host[axis]) + host[axis + 2]);
        area[axis] = start;
        area[axis + 2] = static_cast<int>(std::max<std::int64_t>(0, end - start));
    }
    return area;
}

// 暂存图层会修改的渲染状态。私有 VAO 隔离属性指针、使能位和索引缓冲。
struct DrawState {
    GLint program = 0, vao = 0, blend[6]{}, scissor[4]{};
    GLboolean colorMask[4]{}, enabled[8]{};
    static constexpr GLenum flags[] = {GL_BLEND, GL_SCISSOR_TEST, GL_DEPTH_TEST, GL_STENCIL_TEST,
        GL_CULL_FACE, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_COVERAGE, GL_RASTERIZER_DISCARD};
    const int flagCount;

    // GL 2.1 没有变换反馈光栅丢弃开关；其它开关两种 API 都支持。
    DrawState(const Gl& gl, bool legacy) : flagCount(legacy ? 7 : 8)
    {
        gl.GetIntegerv(GL_CURRENT_PROGRAM, &program);
        gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        gl.GetIntegerv(GL_SCISSOR_BOX, scissor);
        gl.GetBooleanv(GL_COLOR_WRITEMASK, colorMask);
        constexpr GLenum fields[] = {GL_BLEND_EQUATION_RGB, GL_BLEND_EQUATION_ALPHA, GL_BLEND_SRC_RGB,
                                     GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA, GL_BLEND_DST_ALPHA};
        for (int i = 0; i < 6; ++i)
            gl.GetIntegerv(fields[i], &blend[i]);
        for (int i = 0; i < flagCount; ++i)
            enabled[i] = gl.IsEnabled(flags[i]);
    }

    // 打开颜色合成和剪裁，关掉会依赖上一图层配置的深度、模板、面剔除与采样掩膜。
    void apply(const Gl& gl, const std::array<int, 4>& clip) const
    {
        for (int i = 0; i < flagCount; ++i) {
            const bool desired = i < 2;
            if (desired != bool(enabled[i]))
                (desired ? gl.Enable : gl.Disable)(flags[i]);
        }
        gl.Scissor(clip[0], clip[1], clip[2], clip[3]);
        gl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        gl.BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    // 不触及宿主 FBO、视口、纹理与深度/模板写掩码。
    void restore(const Gl& gl) const
    {
        gl.UseProgram(program);
        gl.BindVertexArray(vao);
        gl.Scissor(scissor[0], scissor[1], scissor[2], scissor[3]);
        gl.ColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
        gl.BlendEquationSeparate(blend[0], blend[1]);
        gl.BlendFuncSeparate(blend[2], blend[3], blend[4], blend[5]);
        for (int i = 0; i < flagCount; ++i) {
            if (bool(enabled[i]) != (i < 2))
                (enabled[i] ? gl.Enable : gl.Disable)(flags[i]);
        }
    }
};
} // namespace

// 这些名称只属于创建它们的 GL 上下文，不能跨上下文执行删除。
struct OverlayRenderer::Impl {
    Gl gl;
    GLuint program = 0, vao = 0, buffer = 0;
    GLint matrix = -1, symbolScale = -1;
    GLsizei count = 0;
    bool legacy = false;

    // 删除上一批顶点及其属性布局。当前上下文由调用方保证。
    void freeMesh() const
    {
        if (vao) gl.DeleteVertexArrays(1, &vao);
        if (buffer) gl.DeleteBuffers(1, &buffer);
    }
};

OverlayRenderer::OverlayRenderer() = default;
OverlayRenderer::~OverlayRenderer() = default;

bool OverlayRenderer::initialize(const ResolveProc& resolve, bool openGLES, std::string& error)
{
    error.clear();
    if (impl_)
        return true;
    if (!resolve) {
        error = "Missing GL function resolver";
        return false;
    }
    auto state = std::make_unique<Impl>();
    auto& gl = state->gl;
    if (!gl.load(resolve, error))
        return false;
    const auto version = reinterpret_cast<const char*>(gl.GetString(GL_VERSION));
    if (!version || !*version) {
        error = "No current GL context";
        return false;
    }
    state->legacy = !openGLES && version[0] == '2';
    const char* shaderVersion = "#version 300 es\nprecision highp float;\n";
    if (!openGLES) {
        shaderVersion = "#version 150\n";
        if (state->legacy)
            shaderVersion = "#version 120\n";
        else if (version[0] == '3' && version[1] == '.' && version[2] < '2')
            shaderVersion = "#version 130\n";
    }
    state->program = createProgram(gl, shaderVersion, state->legacy, error);
    if (!state->program)
        return false;
    state->matrix = gl.GetUniformLocation(state->program, "uLocalToClip");
    state->symbolScale = gl.GetUniformLocation(state->program, "uSymbolToClip");
    if (state->matrix < 0 || state->symbolScale < 0) {
        error = "Missing chart transform uniforms";
        gl.DeleteProgram(state->program);
        return false;
    }
    impl_ = std::move(state);
    return true;
}

bool OverlayRenderer::upload(const std::vector<Vertex>& vertices, std::string& error)
{
    error.clear();
    if (!impl_) {
        error = "Chart GL context is not initialized";
        return false;
    }
    if (vertices.size() % 3 || vertices.size() > std::numeric_limits<GLint>::max() / sizeof(Vertex)) {
        error = "Invalid chart triangle count or size";
        return false;
    }
    auto& s = *impl_;
    if (vertices.empty()) {
        s.freeMesh();
        s.vao = s.buffer = 0;
        s.count = 0;
        return true;
    }
    const auto& gl = s.gl;
    GLint oldBuffer = 0, oldVao = 0;
    gl.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
    gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVao);
    GLuint vao = 0, buffer = 0;
    gl.GenVertexArrays(1, &vao);
    gl.GenBuffers(1, &buffer);
    GLint size = 0;
    const auto bytes = static_cast<GLint>(vertices.size() * sizeof(Vertex));
    if (vao && buffer) {
        gl.BindVertexArray(vao);
        gl.BindBuffer(GL_ARRAY_BUFFER, buffer);
        gl.BufferData(GL_ARRAY_BUFFER, bytes, vertices.data(), GL_STATIC_DRAW);
        gl.GetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &size);
        static_assert(std::is_standard_layout_v<Vertex>);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
        gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, dx)));
        gl.VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, r)));
        for (GLuint i = 0; i < 3; ++i)
            gl.EnableVertexAttribArray(i);
        gl.BindVertexArray(oldVao);
        gl.BindBuffer(GL_ARRAY_BUFFER, oldBuffer);
    }
    if (size != bytes) {
        gl.DeleteVertexArrays(1, &vao);
        gl.DeleteBuffers(1, &buffer);
        error = "Could not allocate chart triangle buffer";
        return false;
    }
    s.freeMesh();
    s.vao = vao;
    s.buffer = buffer;
    s.count = static_cast<GLsizei>(vertices.size());
    return true;
}

void OverlayRenderer::draw(const Frame& frame, std::size_t vertexLimit) const
{
    if (!impl_ || frame.scissor[2] <= 0 || frame.scissor[3] <= 0)
        return;
    const auto& s = *impl_;
    const auto limit = std::min(vertexLimit, static_cast<std::size_t>(s.count));
    const auto count = static_cast<GLsizei>(limit - limit % 3);
    if (!count)
        return;
    const auto& gl = s.gl;
    const DrawState saved(gl, s.legacy);
    const auto clip = saved.enabled[1] ? clipRect(frame.scissor, saved.scissor) : frame.scissor;
    if (!clip[2] || !clip[3])
        return;
    saved.apply(gl, clip);
    gl.UseProgram(s.program);
    gl.UniformMatrix4fv(s.matrix, 1, GL_FALSE, frame.localToClip.data());
    gl.Uniform2fv(s.symbolScale, 1, frame.symbolToClip.data());
    gl.BindVertexArray(s.vao);
    gl.DrawArrays(GL_TRIANGLES, 0, count);
    saved.restore(gl);
}

void OverlayRenderer::release()
{
    if (impl_) {
        impl_->freeMesh();
        impl_->gl.DeleteProgram(impl_->program);
        impl_.reset();
    }
}

void OverlayRenderer::contextLost()
{
    impl_.reset();
}

} // namespace enc::gl
