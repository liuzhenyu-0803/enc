// 从宿主相机直接绘制完整单元的水深面、陆面、岸线和等深线；接口无需窗口框架。
#pragma once
#include <cstdint>
#include <enc/color_scheme.h>
#include <enc/gl/chart_base.h>
#include <optional>

namespace enc::gl {
// 图幅可由后台构建。每个宿主 GL 上下文独占一个图层实例。
class ChartBaseLayer {
public:
    explicit ChartBaseLayer(std::shared_ptr<const ChartBase> chart);
    bool initialize(const ResolveProc& resolve, bool openGles, std::string& error);
    // view 对应当前 GL viewport；scissor 使用宿主 FBO 物理坐标。固定相机重复绘制复用已有 VBO。
    bool draw(const ChartBaseView& view, const std::array<int,4>& scissor,
              const DepthDisplaySettings& settings, ColorScheme scheme, std::string& error);
    // 查询最后成功绘制帧的源对象，坐标相对当前 GL viewport 左上角，以物理像素计。
    // 返回值按最上层笔迹优先排列，与相机、比例尺、航海员设置和宿主剪裁一致。
    std::vector<FeatureInfo> featuresAt(double x, double y) const;
    const std::string& cellId() const { return chart_->cellId(); }
    // 释放仍有效的上下文资源，或在宿主已丢失上下文时清空句柄。
    void release();
    void contextLost();
private:
    std::shared_ptr<const ChartBase> chart_;
    OverlayRenderer renderer_;
    std::optional<ChartBaseView> lastView_;
    ChartBaseMesh mesh_;
    std::array<int,4> clip_{};
    DepthDisplaySettings lastSettings_;
    std::int64_t lastDate_ = 0;
    ColorScheme lastScheme_ = ColorScheme::Day;
};
}
