// 纹理上传与共享组的延迟回收。调用方必须持有当前上下文。
#pragma once
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QPointer>
#include <QImage>
#include <atomic>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
namespace enc::qt {
// 某个 Qt 上下文已关闭时，可由同一共享组下一次 GPU 绘制回收它的纹理。
struct RetiredTextures {
    std::mutex mutex;
    std::vector<GLuint> names;
    std::atomic_bool pending{false};
    void defer(GLuint name)
    {
        const std::lock_guard<std::mutex> guard(mutex);
        names.push_back(name);
        pending = true;
    }
    void collect(QOpenGLFunctions& gl)
    {
        if (!pending)
            return;
        const std::lock_guard<std::mutex> guard(mutex);
        gl.glDeleteTextures(GLsizei(names.size()), names.data());
        names.clear();
        pending = false;
    }
};

// 共享组只登记待删除的名字，绝不在无 GPU 栅栏的不同上下文之间复用刚上传的纹理。
inline std::shared_ptr<RetiredTextures> deletionQueue(QOpenGLContextGroup* group)
{
    static std::mutex lock;
    static std::map<QOpenGLContextGroup*, std::shared_ptr<RetiredTextures>> groups;
    const std::lock_guard<std::mutex> guard(lock);
    auto& cache = groups[group];
    if (!cache) {
        cache = std::make_shared<RetiredTextures>();
        QObject::connect(group, &QObject::destroyed, [group] {
            const std::lock_guard<std::mutex> guard(lock);
            groups.erase(group);
        });
    }
    return cache;
}

// 活动上下文中的 LRU 淘汰立即释放。整个共享组已经关闭时，驱动已释放组中全部纹理。
struct Texture {
    GLuint name = 0;
    QSize extent;
    QPointer<QOpenGLContextGroup> group;
    std::shared_ptr<RetiredTextures> retired;
    ~Texture()
    {
        if (!name || !group)
            return;
        auto* ctx = QOpenGLContext::currentContext();
        if (ctx && ctx->shareGroup() == group)
            ctx->functions()->glDeleteTextures(1, &name);
        else
            retired->defer(name);
    }
};

// 源行使用连续 RGBA 字节，即使宿主上一条命令使用过 PBO 或非默认行跨度也能正确上传。
inline void uploadTightRgba(QOpenGLExtraFunctions& gl, bool pixelBuffer, bool rowLength, const QImage& image)
{
    GLint alignment, row = 0, x = 0, y = 0, buffer = 0;
    gl.glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    if (pixelBuffer) {
        gl.glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
        gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    }
    if (rowLength) {
        gl.glGetIntegerv(GL_UNPACK_ROW_LENGTH, &row);
        gl.glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &x);
        gl.glGetIntegerv(GL_UNPACK_SKIP_ROWS, &y);
        gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        gl.glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        gl.glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    }
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, image.width(), image.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                    image.constBits());
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
    if (rowLength) {
        gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, row);
        gl.glPixelStorei(GL_UNPACK_SKIP_PIXELS, x);
        gl.glPixelStorei(GL_UNPACK_SKIP_ROWS, y);
    }
    if (pixelBuffer)
        gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);
}

}
