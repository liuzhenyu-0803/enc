// 使用宿主提供的 GL 入口，将海图三角形直接合成到当前颜色附件。
#include <enc/gl/overlay_renderer.h>
#include "frame_profile.h"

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
#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <map>
#include <string_view>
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
    F(BlendEquationSeparate) F(BlendFuncSeparate) F(Uniform1i) F(UniformMatrix4fv) F(Uniform2fv) F(DrawArrays) \
    F(ActiveTexture) F(GenTextures) F(DeleteTextures) F(BindTexture) F(TexParameteri) F(TexImage2D) \
    F(PixelStorei) F(GetFloatv) F(LineWidth) F(Uniform4fv)
#define ENC_DECLARE(name) decltype(&::gl##name) name = nullptr;
    ENC_GL_FUNCTIONS(ENC_DECLARE)
#undef ENC_DECLARE

    decltype(&::glBindSampler) BindSampler = nullptr;
    decltype(&::glGenFramebuffers) GenFramebuffers = nullptr;
    decltype(&::glDeleteFramebuffers) DeleteFramebuffers = nullptr;
    decltype(&::glBindFramebuffer) BindFramebuffer = nullptr;
    decltype(&::glFramebufferTexture2D) FramebufferTexture2D = nullptr;
    decltype(&::glCheckFramebufferStatus) CheckFramebufferStatus = nullptr;
#if defined(_WIN32)
    using TextureLevelQuery = void (__stdcall *)(GLenum, GLint, GLenum, GLint*);
#else
    using TextureLevelQuery = void (*)(GLenum, GLint, GLenum, GLint*);
#endif
    TextureLevelQuery GetTexLevelParameteriv = nullptr;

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

// 桌面 3.3 之前采样器对象是可选扩展，只有实际支持时才保存/解绑宿主采样器。
bool samplerObjects(const Gl& gl, const ResolveProc& resolve, bool es, std::string_view version)
{
    if (es || version[0] > '3' || (version[0] == '3' && version.size() > 2 && version[2] >= '3'))
        return true;
    constexpr std::string_view name = "GL_ARB_sampler_objects";
    if (version[0] == '3') {
        auto getStringi = reinterpret_cast<decltype(&::glGetStringi)>(resolve("glGetStringi"));
        GLint count = 0;
        gl.GetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; getStringi && i < count; ++i) {
            const auto* ext = reinterpret_cast<const char*>(getStringi(GL_EXTENSIONS, i));
            if (ext && name == ext) return true;
        }
        return false;
    }
    const auto* extensions = reinterpret_cast<const char*>(gl.GetString(GL_EXTENSIONS));
    std::string_view list = extensions ? extensions : "";
    while (!list.empty()) {
        const auto space = list.find(' ');
        if (list.substr(0, space) == name) return true;
        if (space == list.npos) break;
        list.remove_prefix(space + 1);
    }
    return false;
}

constexpr char vertexBody[] = R"(
ENC_IN vec2 aWorld;
ENC_IN vec2 aOffset;
ENC_IN vec4 aColor;
ENC_IN vec2 aUv;
ENC_IN vec4 aDash;
ENC_OUT vec4 vDash;
ENC_OUT vec4 vColor;
ENC_OUT vec2 vUv;
uniform bool uLine;
uniform mat4 uLocalToClip;
uniform mat4 uLineView;
uniform mat4 uLineModel;
uniform vec2 uSymbolToClip;
void main() {
    vec4 clip = uLocalToClip * vec4(aWorld, 0.0, 1.0);
    clip.xy += aOffset * uSymbolToClip * clip.w;
    gl_Position = uLine ? vec4(aWorld * uSymbolToClip + vec2(-1.,1.),0.,1.) : clip;
    if (uLine && aUv.x == -1.25) gl_Position=uLineView * uLineModel * vec4(aWorld,0.,1.);
    vColor = aColor;
    vUv = aUv;
    vDash = aDash;
}
)";

constexpr char fragmentBody[] = R"(
ENC_IN vec4 vColor;
ENC_IN vec2 vUv;
ENC_IN vec4 vDash;
uniform sampler2D uAtlas;
uniform sampler2D uCoverage;
uniform bool uStraight;
uniform bool uLine;
uniform bool uLineMask;
uniform vec4 uViewport;
void main() {
    vec2 screen = vec2(gl_FragCoord.x-uViewport.x,uViewport.y+uViewport.w-gl_FragCoord.y);
    if (uLineMask && ENC_SAMPLE(uCoverage,screen/uViewport.zw).a < .5) discard;
    if (vUv.x < -1.5) {
        const float tau = 6.283185307179586;
        vec2 center = uViewport.xy + vDash.xy;
        vec2 delta = gl_FragCoord.xy-center;
        float angle = tau*.25-atan(delta.y,delta.x);
        if (angle < 0.) angle += tau;
        if (!((angle > vDash.z && angle < vDash.w) || (vDash.w > tau && angle < vDash.w-tau))) discard;
        float d = distance(gl_FragCoord.xy,center);
        float halfWidth = (-2.-vUv.x)*.5;
        float outer = vUv.y+halfWidth;
        float inner = vUv.y-halfWidth;
        if (d > outer || d <= inner-.9) discard;
        float alpha = d > vUv.y ? 1.-smoothstep(outer-.9,outer,d) : smoothstep(inner-.9,inner,d);
        ENC_COLOR = vec4(uStraight ? vColor.rgb : vColor.rgb*alpha,alpha);
        return;
    }
    vec2 delta = vDash.xy;
    if (uLine) delta=screen-vDash.xy;
    if (vDash.z > 0. && mod(length(delta), vDash.z) / vDash.z >= vDash.w) discard;
    vec4 color = uStraight ? vColor : vec4(vColor.rgb * vColor.a, vColor.a);
    if (vUv.x >= 0.0)
        color *= ENC_SAMPLE(uAtlas, vUv);
    ENC_COLOR = color;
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
        syntax = legacy ? "#define ENC_IN varying\n#define ENC_COLOR gl_FragColor\n#define ENC_SAMPLE texture2D\n" :
                          "#define ENC_IN in\nout vec4 encColor;\n#define ENC_COLOR encColor\n#define ENC_SAMPLE texture\n";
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
        gl.BindAttribLocation(program, 3, "aUv");
        gl.BindAttribLocation(program, 4, "aDash");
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
    GLint activeTexture = 0, texture = 0, sampler = 0, maskTexture=0, maskSampler=0;
    bool masked=false;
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
    void apply(const Gl& gl, const std::array<int, 4>& clip, GLuint atlas, bool straight,GLuint coverage)
    {
        gl.GetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
        masked=coverage!=0;
        if (masked) {
            gl.ActiveTexture(GL_TEXTURE1);
            gl.GetIntegerv(GL_TEXTURE_BINDING_2D,&maskTexture);
            if (gl.BindSampler) {gl.GetIntegerv(GL_SAMPLER_BINDING,&maskSampler);gl.BindSampler(1,0);}
            gl.BindTexture(GL_TEXTURE_2D,coverage);
        }
        gl.ActiveTexture(GL_TEXTURE0);
        gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        if (gl.BindSampler) {
            gl.GetIntegerv(GL_SAMPLER_BINDING, &sampler);
            gl.BindSampler(0, 0);
        }
        gl.BindTexture(GL_TEXTURE_2D, atlas);
        for (int i = 0; i < flagCount; ++i) {
            const bool desired = i < 2;
            if (desired != bool(enabled[i]))
                (desired ? gl.Enable : gl.Disable)(flags[i]);
        }
        gl.Scissor(clip[0], clip[1], clip[2], clip[3]);
        gl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        gl.BlendFuncSeparate(straight ? GL_SRC_ALPHA : GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    // 还原图集占用的零号纹理单元、采样器以及宿主原活动单元。
    void restore(const Gl& gl) const
    {
        gl.BindTexture(GL_TEXTURE_2D, texture);
        if (gl.BindSampler) gl.BindSampler(0, sampler);
        if (masked) {
            gl.ActiveTexture(GL_TEXTURE1);
            gl.BindTexture(GL_TEXTURE_2D,maskTexture);
            if (gl.BindSampler) gl.BindSampler(1,maskSampler);
        }
        gl.ActiveTexture(activeTexture);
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

// 校验已分配的图像，避免消费宿主已有的 GL 错误。ES 3.0 通过临时颜色附件检查。
bool hasImageStorage(const Gl& gl, GLuint texture, GLint expectedWidth)
{
    if (gl.GetTexLevelParameteriv) {
        GLint width = 0;
        constexpr GLenum textureWidth = 0x1000; // GL_TEXTURE_WIDTH 由桌面 GL 提供。
        gl.GetTexLevelParameteriv(GL_TEXTURE_2D, 0, textureWidth, &width);
        return width == expectedWidth;
    }
    GLint saved = 0;
    GLuint test = 0;
    gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &saved);
    gl.GenFramebuffers(1, &test);
    if (!test) return false;
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, test);
    gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    const bool ok = gl.CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, saved);
    gl.DeleteFramebuffers(1, &test);
    return ok;
}

// 新图集单独创建，原先展示的网格及纹理到上传全部成功后才替换。
GLuint uploadAtlas(const Gl& gl, const SymbolAtlas& atlas, bool straight)
{
    profile::Timer uploadTimer(profile::AtlasUpload);
    profile::Timer glyphTimer(profile::GlyphUpload,profile::textPass && profile::textMask!=&atlas);
    // 先预乘、再线性过滤；透明像素中残留的 RGB 不能给相邻的笔画染色。
    std::vector<std::uint8_t> premultiplied;
    try {
        if (!straight) premultiplied = atlas.rgba;
    } catch (const std::bad_alloc&) {
        return 0;
    }
    for (std::size_t i = 0; i < premultiplied.size(); i += 4) {
        const auto alpha = premultiplied[i + 3];
        for (std::size_t channel = i; channel < i + 3; ++channel)
            premultiplied[channel] = static_cast<std::uint8_t>((premultiplied[channel] * alpha + 127) / 255);
    }
    GLuint texture = 0;
    gl.GenTextures(1, &texture);
    if (!texture) return 0;
    GLint previous = 0, pbo = 0, unpack[4]{};
    constexpr GLenum fields[] = {GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS};
    gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    gl.GetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &pbo);
    for (int i = 0; i < 4; ++i) {
        gl.GetIntegerv(fields[i], &unpack[i]);
        gl.PixelStorei(fields[i], i == 0 ? 1 : 0);
    }
    gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    gl.BindTexture(GL_TEXTURE_2D, texture);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, atlas.nearest ? GL_NEAREST : GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, atlas.nearest ? GL_NEAREST : GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, atlas.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, atlas.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, atlas.width, atlas.height, 0,
                  GL_RGBA, GL_UNSIGNED_BYTE, straight ? atlas.rgba.data() : premultiplied.data());
    const bool ok = hasImageStorage(gl, texture, atlas.width);
    gl.BindTexture(GL_TEXTURE_2D, previous);
    gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
    for (int i = 0; i < 4; ++i) gl.PixelStorei(fields[i], unpack[i]);
    if (!ok) {
        gl.DeleteTextures(1, &texture);
        return 0;
    }
    return texture;
}
} // namespace

// 这些名称只属于创建它们的 GL 上下文，不能跨上下文执行删除。
struct OverlayRenderer::Impl {
    Gl gl;
    GLuint program = 0, vao = 0, buffer = 0, texture = 0;
    GLint matrix = -1, symbolScale = -1, straight = -1, line = -1, lineMask = -1, viewport = -1, coverageSampler = -1, lineView=-1,lineModel=-1;
    GLfloat widthRange[2]{1,1};
    std::shared_ptr<const SymbolAtlas> sharedAtlas;
    std::map<std::shared_ptr<const SymbolAtlas>,GLuint,std::owner_less<>> extraAtlases;
    GLsizei count = 0;
    bool hasLightArcs = false;
    bool legacy = false;

    // 删除上一批顶点及其属性布局。当前上下文由调用方保证。
    void freeMesh(bool keepTexture = false) const
    {
        if (vao) gl.DeleteVertexArrays(1, &vao);
        if (buffer) gl.DeleteBuffers(1, &buffer);
        if (texture && !keepTexture) gl.DeleteTextures(1, &texture);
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
    if (samplerObjects(gl, resolve, openGLES, version)) {
        gl.BindSampler = reinterpret_cast<decltype(gl.BindSampler)>(resolve("glBindSampler"));
        if (!gl.BindSampler) {
            error = "Missing GL function: glBindSampler";
            return false;
        }
    }
    if (openGLES) {
#define ENC_FRAMEBUFFER_PROC(name) \
        gl.name = reinterpret_cast<decltype(gl.name)>(resolve("gl" #name)); \
        if (!gl.name) { error = "Missing GL function: gl" #name; return false; }
        ENC_FRAMEBUFFER_PROC(GenFramebuffers)
        ENC_FRAMEBUFFER_PROC(DeleteFramebuffers)
        ENC_FRAMEBUFFER_PROC(BindFramebuffer)
        ENC_FRAMEBUFFER_PROC(FramebufferTexture2D)
        ENC_FRAMEBUFFER_PROC(CheckFramebufferStatus)
#undef ENC_FRAMEBUFFER_PROC
    } else {
        gl.GetTexLevelParameteriv = reinterpret_cast<Gl::TextureLevelQuery>(resolve("glGetTexLevelParameteriv"));
        if (!gl.GetTexLevelParameteriv) {
            error = "Missing GL function: glGetTexLevelParameteriv";
            return false;
        }
    }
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
    state->straight = gl.GetUniformLocation(state->program, "uStraight");
    state->line = gl.GetUniformLocation(state->program,"uLine");
    state->lineMask = gl.GetUniformLocation(state->program,"uLineMask");
    state->viewport = gl.GetUniformLocation(state->program,"uViewport");
    state->lineView=gl.GetUniformLocation(state->program,"uLineView");
    state->lineModel=gl.GetUniformLocation(state->program,"uLineModel");
    state->coverageSampler=gl.GetUniformLocation(state->program,"uCoverage");
    gl.GetFloatv(GL_ALIASED_LINE_WIDTH_RANGE,state->widthRange);
    if (!openGLES && !state->legacy) {
        // 前向兼容桌面上下文可能仍报告兼容模式的宽线范围，但只接受宽度 1。
        constexpr GLenum contextFlags=0x821e;
        constexpr GLint forwardCompatibleBit=0x1;
        GLint flags=0;
        gl.GetIntegerv(contextFlags,&flags);
        if (flags & forwardCompatibleBit)
            state->widthRange[0]=state->widthRange[1]=1;
    }
    if (state->matrix < 0 || state->symbolScale < 0 || state->straight < 0) {
        error = "Missing chart transform uniforms";
        gl.DeleteProgram(state->program);
        return false;
    }
    impl_ = std::move(state);
    return true;
}

bool OverlayRenderer::upload(const std::vector<Vertex>& vertices, std::string& error, const SymbolAtlas& atlas)
{
    return uploadMesh(vertices,error,atlas,{});
}

bool OverlayRenderer::uploadStraight(const std::vector<Vertex>& vertices, std::string& error,
                                     std::shared_ptr<const SymbolAtlas> atlas)
{
    static const SymbolAtlas empty;
    return uploadMesh(vertices,error,atlas ? *atlas : empty,atlas);
}

bool OverlayRenderer::uploadMesh(const std::vector<Vertex>& vertices, std::string& error, const SymbolAtlas& atlas,
                                std::shared_ptr<const SymbolAtlas> shared)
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
    const auto& gl = s.gl;
    const bool hasAtlas = atlas.width != 0 || atlas.height != 0 || !atlas.rgba.empty();
    if (hasAtlas) {
        GLint maxDimension = 0;
        gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &maxDimension);
        if (atlas.width <= 0 || atlas.height <= 0 || atlas.width > maxDimension || atlas.height > maxDimension ||
            std::uint64_t(atlas.width) * atlas.height * 4 != atlas.rgba.size()) {
            error = "Invalid chart symbol atlas dimensions or RGBA size";
            return false;
        }
    } else if (std::any_of(vertices.begin(), vertices.end(), [](const Vertex& v) { return v.u >= 0; })) {
        error = "Chart texture coordinates require a symbol atlas";
        return false;
    }
    if (vertices.empty()) {
        s.freeMesh();
        s.vao = s.buffer = s.texture = 0;
        s.sharedAtlas.reset();
        s.count = 0;
        return true;
    }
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
        gl.VertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, u)));
        gl.VertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, dashX)));
        for (GLuint i = 0; i < 5; ++i)
            gl.EnableVertexAttribArray(i);
        gl.BindVertexArray(oldVao);
        gl.BindBuffer(GL_ARRAY_BUFFER, oldBuffer);
    }
    const bool reuse = shared && s.texture && s.sharedAtlas == shared;
    const auto texture = reuse ? s.texture : size == bytes && hasAtlas ? uploadAtlas(gl, atlas, bool(shared)) : 0;
    if (size != bytes || (hasAtlas && !texture)) {
        gl.DeleteVertexArrays(1, &vao);
        gl.DeleteBuffers(1, &buffer);
        error = size != bytes ? "Could not allocate chart triangle buffer" : "Could not allocate chart symbol atlas";
        return false;
    }
    s.freeMesh(reuse);
    s.sharedAtlas = std::move(shared);
    s.vao = vao;
    s.buffer = buffer;
    s.texture = texture;
    s.count = static_cast<GLsizei>(vertices.size());
    s.hasLightArcs = std::any_of(vertices.begin(),vertices.end(),[](const Vertex& v){return v.u < -1.5f;});
    return true;
}

bool OverlayRenderer::prepareAtlas(std::shared_ptr<const SymbolAtlas> atlas, std::string& error)
{
    if (!impl_ || !atlas || atlas->width<=0 || atlas->height<=0 ||
        std::uint64_t(atlas->width)*atlas->height*4!=atlas->rgba.size()) {
        error="Invalid chart pattern atlas";
        return false;
    }
    if (impl_->extraAtlases.count(atlas)) return true;
    auto texture=uploadAtlas(impl_->gl,*atlas,true);
    if (!texture) { error="Could not allocate chart pattern atlas"; return false; }
    impl_->extraAtlases.emplace(std::move(atlas),texture);
    return true;
}

void OverlayRenderer::retainAtlases(const std::vector<const SymbolAtlas*>& active)
{
    if (!impl_) return;
    for (auto it=impl_->extraAtlases.begin();it!=impl_->extraAtlases.end();) {
        if (std::find(active.begin(),active.end(),it->first.get())!=active.end()) {++it;continue;}
        impl_->gl.DeleteTextures(1,&it->second);
        it=impl_->extraAtlases.erase(it);
    }
}

void OverlayRenderer::discardExtraAtlases()
{
    if (!impl_) return;
    for (const auto& item:impl_->extraAtlases) impl_->gl.DeleteTextures(1,&item.second);
    impl_->extraAtlases.clear();
}

void OverlayRenderer::draw(const Frame& frame, std::size_t vertexLimit) const
{
    drawRange(frame,0,vertexLimit);
}

bool OverlayRenderer::supportsLineWidth(float width) const
{
    return impl_ && width>=impl_->widthRange[0] && width<=impl_->widthRange[1];
}

void OverlayRenderer::drawRange(const Frame& frame, std::size_t first, std::size_t vertexLimit,
                               std::array<int,4>* viewportClip, const SymbolAtlas* preparedAtlas, float lineWidth, const SymbolAtlas* screenMask) const
{
    if (viewportClip) *viewportClip = {};
    if (!impl_ || (lineWidth!=0 && !supportsLineWidth(lineWidth)) || frame.scissor[2] <= 0 || frame.scissor[3] <= 0)
        return;
    const auto& s = *impl_;
    if (first >= static_cast<std::size_t>(s.count)) return;
    const unsigned stride=lineWidth>0 ? 2 : 3;
    const auto limit = std::min(vertexLimit, static_cast<std::size_t>(s.count)-first);
    const auto count = static_cast<GLsizei>(limit - limit % stride);
    if (!count)
        return;
    const auto& gl = s.gl;
    DrawState saved(gl, s.legacy);
    auto clip = saved.enabled[1] ? clipRect(frame.scissor, saved.scissor) : frame.scissor;
    if (!clip[2] || !clip[3])
        return;
    if (viewportClip) {
        GLint viewport[4]{};
        gl.GetIntegerv(GL_VIEWPORT,viewport);
        const auto region = clipRect(clip,viewport);
        *viewportClip = {region[0]-viewport[0],viewport[3]-(region[1]-viewport[1])-region[3],region[2],region[3]};
    }
    GLuint texture=s.texture;
    if (preparedAtlas) {
        const auto it=std::find_if(s.extraAtlases.begin(),s.extraAtlases.end(),
                                   [&](const auto& p){return p.first.get()==preparedAtlas;});
        if (it==s.extraAtlases.end()) return;
        texture=it->second;
    }
    GLuint coverage=0;
    if (screenMask && screenMask->clipRectangle) {
        GLint v[4]{};
        gl.GetIntegerv(GL_VIEWPORT,v);
        const auto& r=*screenMask->clipRectangle;
        const GLint box[4]={v[0]+r[0],v[1]+v[3]-r[1]-r[3],r[2],r[3]};
        clip=clipRect(clip,box);
        if (!clip[2] || !clip[3]) return;
        screenMask=nullptr;
    }
    if (screenMask) {
        const auto it=std::find_if(s.extraAtlases.begin(),s.extraAtlases.end(),[&](const auto& p){return p.first.get()==screenMask;});
        if (it==s.extraAtlases.end()) return;
        coverage=it->second;
    }
    saved.apply(gl, clip, texture, preparedAtlas || bool(s.sharedAtlas),coverage);
    gl.UseProgram(s.program);
    gl.Uniform1i(s.straight,preparedAtlas || s.sharedAtlas ? 1 : 0);
    gl.UniformMatrix4fv(s.matrix, 1, GL_FALSE, frame.localToClip.data());
    gl.Uniform2fv(s.symbolScale, 1, frame.symbolToClip.data());
    gl.BindVertexArray(s.vao);
    gl.Uniform1i(s.line,lineWidth>0 ? 1 : 0);
    gl.Uniform1i(s.lineMask,screenMask ? 1 : 0);
    gl.Uniform1i(s.coverageSampler,1);
    if (lineWidth>0 || screenMask || s.hasLightArcs) {
        GLint v[4]{};
        gl.GetIntegerv(GL_VIEWPORT,v);
        const GLfloat viewport[]{float(v[0]),float(v[1]),float(v[2]),float(v[3])};
        gl.Uniform4fv(s.viewport,1,viewport);
    }
    if (lineWidth>0) {
        GLfloat width{};
        gl.UniformMatrix4fv(s.lineModel,1,GL_FALSE,frame.lineModel.data());
        gl.UniformMatrix4fv(s.lineView,1,GL_FALSE,frame.lineView.data());
        gl.GetFloatv(GL_LINE_WIDTH,&width);
        gl.LineWidth(lineWidth);
        gl.DrawArrays(GL_LINES,static_cast<GLint>(first),count);
        gl.LineWidth(width);
    } else gl.DrawArrays(GL_TRIANGLES, static_cast<GLint>(first), count);
    saved.restore(gl);
}

void OverlayRenderer::release()
{
    if (impl_) {
        discardExtraAtlases();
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
