// 使用 PC 的屏幕字体度量和真实字形生成普通 SOUNDG 专用纹理。
#pragma once
#include <enc/gl/sounding_font.h>
namespace enc::qt {
std::shared_ptr<const gl::SoundingFont> nativeSoundingFont(double physicalDpi,double pixelsPerMm);
}
