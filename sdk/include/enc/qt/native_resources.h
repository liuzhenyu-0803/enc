// 桌面宿主为无 Qt 的原生海图层准备同版符号与 Windows 字形。
#pragma once
#include <enc/gl/point_marks.h>

namespace enc::qt {
// 桌面回放和 Demo 共用环境变量、应用资源目录和构建配置的选择顺序。
std::filesystem::path portrayalDataDirectory();
// 使用宿主实际字体、逻辑 DPI 和设备像素比生成具有物理像素定位的透明文字纹理。
std::shared_ptr<const gl::WreckLabelImage> nativeChartText(const gl::ChartTextRequest&, ColorScheme, double physicalDpi);
struct NativeGlyphCacheStats { std::size_t bytes,budgetBytes,entries,evictions; };
// 当前宿主渲染线程的字形缓存开销，供性能路线核对。
NativeGlyphCacheStats nativeGlyphCacheStats();
std::shared_ptr<const gl::WreckLabelImage> nativeWreckLabel(double logicalDpi, double ratio, ColorScheme scheme);
}
