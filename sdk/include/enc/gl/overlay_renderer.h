// 海图 GPU 绘制入口。宿主拥有当前上下文、帧缓冲、视口与呈现时机。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace enc::gl {

// x/y 是相对场景原点的 Web Mercator 世界坐标；dx/dy 是向右、向下的 96 DPI 符号像素。
// r/g/b/a 为 0 到 1 的非预乘颜色，三角形按传入顺序叠放。
struct Vertex {
    float x, y, dx, dy, r, g, b, a;
    // u 为负时使用纯色，否则对符号图集采样。v 从图集顶行向下增加。
    float u = -1, v = -1;
    // LS 虚线按片元至源线段起点的物理距离裁去空隙，实线的周期为零。
    float dashX = 0, dashY = 0, dashPeriod = 0, dashFraction = 0;
};

// 按行紧密排列的非预乘 RGBA8 图集，空图集用于只有纯色三角形的场景。
struct SymbolAtlas {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
    bool repeat = false;  // 上游文字使用补齐的二次幂纹理并在边缘回绕。
    bool nearest = false; // 平铺图案以最近纹素采样。
    // 矩形覆盖直接转为宿主剪刀框，坐标从视口左上角起算。
    std::optional<std::array<int,4>> clipRectangle;
};

// 矩阵按 OpenGL 列主序排列，将场景局部坐标变为裁剪坐标。符号位移换算到 NDC，
// 其中 Y 的换算因子通常为负。裁剪框采用帧缓冲物理像素，左下原点，顺序为 x/y/宽/高。
struct Frame {
    std::array<float, 16> localToClip{};
    std::array<float, 2> symbolToClip{};
    std::array<int, 4> scissor{};
    std::array<float,16> lineView{},lineModel{}; // SENC 固定位移与浮点米坐标沿用原版矩阵次序。
};

// 由宿主从当前 GL 上下文取得函数地址。例如 Qt 主机可传入 getProcAddress 的包装。
using Proc = void (*)();
using ResolveProc = std::function<Proc(const char*)>;

// 只在宿主渲染线程使用，一个实例对应一个上下文。支持 OpenGL ES 3、桌面 GL 3+
// 与提供 VAO 的桌面 GL 2.1。销毁仍有效的上下文前调用 release()。
class OverlayRenderer final {
public:
    OverlayRenderer();
    ~OverlayRenderer();
    OverlayRenderer(const OverlayRenderer&) = delete;
    OverlayRenderer& operator=(const OverlayRenderer&) = delete;

    // 在当前上下文编译程序；失败时返回诊断，随后可直接重试。
    bool initialize(const ResolveProc& resolve, bool openGLES, std::string& error);
    // 替换有序网格。可传空数组撤下图层，上传失败时继续使用上一批三角形。
    bool upload(const std::vector<Vertex>& vertices, std::string& error, const SymbolAtlas& atlas = {});
    // 共享不可变的原始 OpenCPN 直通道图集；相机更新只替换顶点，纹理可跨帧复用。
    bool uploadStraight(const std::vector<Vertex>& vertices, std::string& error, std::shared_ptr<const SymbolAtlas> atlas);
    // 在已绑定的帧缓冲内绘制，叠加宿主已有裁剪；可按显示比例尺仅绘制前缀中的完整三角形。
    void draw(const Frame& frame, std::size_t vertexLimit = (std::numeric_limits<std::size_t>::max)()) const;
    // 在一批已经上传的三角形中绘制连续区间，供不同优先级交错提交。可取回相对于
    // GL viewport 左上角的实际物理像素裁剪框，点选沿用宿主与海图裁剪的交集。
    bool prepareAtlas(std::shared_ptr<const SymbolAtlas> atlas, std::string& error);
    void discardExtraAtlases();
    void retainAtlases(const std::vector<const SymbolAtlas*>& active);
    void drawRange(const Frame& frame, std::size_t first, std::size_t count,
                   std::array<int,4>* viewportClip = nullptr, const SymbolAtlas* preparedAtlas = nullptr,
                   float lineWidth = 0, const SymbolAtlas* screenMask = nullptr) const;
    bool supportsLineWidth(float width) const;
    // 原来的上下文仍为当前上下文时释放 GPU 对象。
    void release();
    // 原来的上下文已经丢失时，只丢弃本地句柄；新上下文须重新初始化和上传。
    void contextLost();

private:
    bool uploadMesh(const std::vector<Vertex>&, std::string&, const SymbolAtlas&, std::shared_ptr<const SymbolAtlas>);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace enc::gl
