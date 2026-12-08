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
            if (!renderer_.upload(chart_->vertices(view, settings, palette), error)) return false;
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
    renderer_.draw(frame);
    return true;
}

void ChartBaseLayer::release() { lastView_.reset(); renderer_.release(); }
void ChartBaseLayer::contextLost() { lastView_.reset(); renderer_.contextLost(); }
}
