// 为当前宿主上下文管理可见基础海图的顶点缓存、显示设置和绘制。
#include <enc/chart_palette.h>
#include <enc/gl/chart_base_layer.h>
#include <enc/gl/color.h>
#include <cmath>
#include <stdexcept>

namespace enc::gl {
// 世界相机完全相等才允许重用屏内裁剪、实宽线段和按比例尺选择的顶点。
static bool sameCamera(const ChartBaseView& a, const ChartBaseView& b)
{
    return a.centerX == b.centerX && a.centerY == b.centerY && a.worldPixels == b.worldPixels &&
           a.width == b.width && a.height == b.height && a.scaleDenominator == b.scaleDenominator;
}

ChartBaseLayer::ChartBaseLayer(std::shared_ptr<const ChartBase> chart) : chart_(std::move(chart))
{
    if (!chart_) throw std::invalid_argument("Missing chart");
}

bool ChartBaseLayer::initialize(const ResolveProc& resolve, bool openGles, std::string& error)
{
    lastView_.reset();
    mesh_ = {};
    clip_ = {};
    return renderer_.initialize(resolve, openGles, error);
}

bool ChartBaseLayer::draw(const ChartBaseView& view, const std::array<int,4>& scissor,
                          const DepthDisplaySettings& settings, ColorScheme scheme, std::string& error)
{
    if (!(view.width > 0 && view.height > 0 && view.worldPixels > 0 && view.scaleDenominator > 0) ||
        !std::isfinite(view.centerX) || !std::isfinite(view.centerY) ||
        !std::isfinite(view.width + view.height + view.worldPixels + view.scaleDenominator)) {
        error = "Invalid host camera";
        return false;
    }
    if (!lastView_ || !sameCamera(*lastView_,view) || lastCategory_ != settings.displayCategory ||
        lastContour_ != settings.safetyContour || lastPixelsPerMm_ != settings.displayPixelsPerMm || lastScheme_ != scheme) {
        ChartPalette palette{};
        for (std::size_t i = 0; i < palette.size(); ++i) {
            auto rgb = colorRgb(scheme, static_cast<ChartColor>(i));
            for (auto& c : rgb) c = shaderColorByte(c);
            palette[i] = rgb;
        }
        try {
            auto mesh = chart_->mesh(view,settings,palette,true,AreaClip::Gpu);
            if (!renderer_.upload(mesh.vertices,error)) return false;
            mesh_ = std::move(mesh);
        } catch (const std::exception& failure) {
            error = failure.what();
            return false;
        }
        lastView_ = view;
        lastCategory_ = settings.displayCategory;
        lastContour_ = settings.safetyContour;
        lastPixelsPerMm_ = settings.displayPixelsPerMm;
        lastScheme_ = scheme;
    }
    Frame frame;
    frame.localToClip = {float(2*view.worldPixels/view.width),0,0,0, 0,float(-2*view.worldPixels/view.height),0,0,
                         0,0,1,0, 0,0,0,1};
    frame.scissor = scissor;
    renderer_.drawRange(frame,0,mesh_.vertices.size(),&clip_);
    return true;
}

std::vector<FeatureInfo> ChartBaseLayer::featuresAt(double x, double y) const
{
    std::vector<FeatureInfo> result;
    if (!lastView_ || !(x >= clip_[0] && x < double(clip_[0])+clip_[2] &&
                        y >= clip_[1] && y < double(clip_[1])+clip_[3])) return result;
    const auto& view = *lastView_;
    for (int id : mesh_.objectsAt((x-view.width/2)/view.worldPixels,(y-view.height/2)/view.worldPixels)) {
        if (const auto* feature = chart_->feature(id)) result.push_back(*feature);
    }
    return result;
}

void ChartBaseLayer::release() { lastView_.reset(); mesh_ = {}; renderer_.release(); }
void ChartBaseLayer::contextLost() { lastView_.reset(); mesh_ = {}; renderer_.contextLost(); }
}
