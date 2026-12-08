// 将已度量的 Wk 直通道字形打包成与 OpenCPN 文字 pass 相同的二次幂纹理。
#include <enc/qt/native_resources.h>
#include "hazard_portrayal.h"
#include <algorithm>
#include <cstring>
#include "lookup_text.h"
#include "../gl/frame_profile.h"
#include <map>
#include <list>
#include <QColor>
#include <tuple>
#include <stdexcept>

namespace enc::qt {
namespace {
using GlyphKey=std::tuple<std::string,std::string,int,int,int,int,int,int,ColorScheme,double>;
using Glyph=std::shared_ptr<const gl::WreckLabelImage>;
// 同一屏可出现数百个文字请求。按物理纹理字节逐条回收，保留最近访问的字形与其共享身份。
struct GlyphCache {
    struct Entry { Glyph glyph; std::size_t bytes; std::list<GlyphKey>::iterator position; };
    explicit GlyphCache(std::size_t limit):budget(limit) {}
    const std::size_t budget;
    std::list<GlyphKey> recent;
    std::map<GlyphKey,Entry> entries;
    std::size_t bytes=0,evictions=0;
    Glyph find(const GlyphKey& key) {
        const auto it=entries.find(key);
        if (it==entries.end()) return {};
        recent.splice(recent.begin(),recent,it->second.position);
        return it->second.glyph;
    }
    void retain(const GlyphKey& key,const Glyph& glyph) {
        const auto keys=2*(sizeof(GlyphKey)+std::get<0>(key).capacity()+std::get<1>(key).capacity());
        const auto providerBytes=glyph->texture ? keys/2+sizeof(LookupTextSpec)+sizeof(QColor)+sizeof(double) : 0;
        const auto cost=keys+sizeof(Entry)+5*sizeof(void*)+sizeof(*glyph)+glyph->image.rgba.capacity()+providerBytes;
        if (cost>budget) return;
        recent.push_front(key);
        try {entries.emplace(key,Entry{glyph,cost,recent.begin()});}
        catch (...) {recent.pop_front(); throw;}
        bytes+=cost;
        while (bytes>budget) {
            const auto victim=entries.find(recent.back());
            bytes-=victim->second.bytes;
            entries.erase(victim);
            recent.pop_back();
            ++evictions;
        }
    }
};
thread_local GlyphCache metrics{2u*1024u*1024u},glyphs{62u*1024u*1024u};
std::shared_ptr<gl::WreckLabelImage> placement(const LookupTextImage& run,double ratio) {
    auto result=std::make_shared<gl::WreckLabelImage>();
    result->image.width=run.textureExtent.width();
    result->image.height=run.textureExtent.height();
    result->image.repeat=true;
    result->left=run.bounds.left()*ratio;
    result->top=run.bounds.top()*ratio;
    result->collisionWidth=run.collisionBounds.width()*ratio;
    result->collisionHeight=run.collisionBounds.height()*ratio;
    return result;
}
}
NativeGlyphCacheStats nativeGlyphCacheStats() {
    return {metrics.bytes+glyphs.bytes,metrics.budget+glyphs.budget,glyphs.entries.size(),glyphs.evictions};
}
static std::shared_ptr<const gl::WreckLabelImage> packGlyph(const LookupTextImage& run,double ratio)
{
    const auto image=run.image.convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull()) throw std::runtime_error("Cannot rasterize Wk with the host font");
    QImage padded(run.textureExtent,QImage::Format_RGBA8888);
    if (padded.isNull()) throw std::runtime_error("Cannot allocate Wk texture");
    auto transparent=image.pixelColor(0,0);
    transparent.setAlpha(0);
    padded.fill(transparent);
    const auto bytes=std::size_t(std::min(image.width(),padded.width()))*4;
    for (int row=0;row<std::min(image.height(),padded.height());++row)
        std::memcpy(padded.scanLine(row),image.constScanLine(row),bytes);
    auto result=placement(run,ratio);
    result->image.rgba.assign(padded.constBits(),padded.constBits()+padded.sizeInBytes());
    return result;
}

std::shared_ptr<const gl::WreckLabelImage> nativeWreckLabel(double dpi,double ratio,ColorScheme scheme)
{
    return packGlyph(wreckLabel(dpi,ratio,scheme,true),ratio);
}

// 平台执行真实的字体度量和字形栅格化。相同颜色、文字、尺寸和布局可在连续帧中复用。
std::shared_ptr<const gl::WreckLabelImage> nativeChartText(const gl::ChartTextRequest& r,ColorScheme scheme,double dpi)
{
    const auto key=std::make_tuple(r.text,r.colorName,r.bodyPoints,r.weight,r.horizontal,r.vertical,
                                   r.xOffset,r.yOffset,scheme,dpi);
    if (auto layout=metrics.find(key)) return layout;
    static thread_local std::map<ColorScheme,std::unique_ptr<gl::AreaGraphics>> resources;
    auto& table=resources[scheme];
    if (!table) table=std::make_unique<gl::AreaGraphics>(portrayalDataDirectory(),scheme);
    const auto rgb=table->color(r.colorName);
    if (!rgb) return {};
    const LookupTextSpec spec{r.bodyPoints,r.weight,r.horizontal,r.vertical,r.xOffset,r.yOffset};
    const QColor color((*rgb)[0],(*rgb)[1],(*rgb)[2]);
    const auto measured=lookupTextImage(QString::fromStdString(r.text),spec,color,dpi,1,false);
    if (measured.bounds.isEmpty()) return {};
    auto layout=placement(measured,1);
    layout->texture=[key,spec,color,dpi]() -> std::shared_ptr<const gl::SymbolAtlas> {
        auto image=glyphs.find(key);
        if (!image) {
            gl::profile::Timer rasterTimer(gl::profile::RasterGlyph);
            const auto run=lookupTextImage(QString::fromStdString(std::get<0>(key)),spec,color,dpi,1,true);
            if (run.image.isNull()) return {};
            image=packGlyph(run,1);
            glyphs.retain(key,image);
        }
        return {image,&image->image};
    };
    metrics.retain(key,layout);
    return layout;
}
}
