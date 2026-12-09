// 从同一份 chartsymbols.xml 构建各色表的通用面图案、复合线与颜色映射。
#include "area_graphics_data.h"
#include <cmath>
#include <map>
#include <mutex>
#include <stdexcept>

namespace enc::gl {
struct AreaGraphics::Data {
    std::map<std::string,std::array<std::uint8_t,3>,std::less<>> colors;
    std::map<std::string,hpgl::Graphic,std::less<>> patterns,lines;
    LineGraphic missingLine;
    // 每个图案只缓存最近密度，插拔显示器或 Mapbox 像素比改变时替换该项。
    struct Cached { float density; std::shared_ptr<const SymbolAtlas> texture; };
    mutable std::mutex mutex;
    mutable std::map<std::string,Cached,std::less<>> cache;
};

AreaGraphics::AreaGraphics(const std::filesystem::path& directory,ColorScheme scheme):data_(std::make_unique<Data>()) {
    CPLXMLTreeCloser tree(CPLParseXMLFile((directory/"chartsymbols.xml").u8string().c_str()));
    if (!tree) throw std::runtime_error("Cannot read chartsymbols.xml");
    const auto* root=CPLGetXMLNode(tree.get(),"=chartsymbols");
    if (!root) throw std::runtime_error("Missing chartsymbols root");
    constexpr std::array palettes{"DAY_BRIGHT","DUSK","NIGHT"};
    const auto name=palettes.at(static_cast<std::size_t>(scheme));
    const auto* tables=CPLGetXMLNode(root,"color-tables");
    for (auto* t=tables?tables->psChild:nullptr;t;t=t->psNext) {
        if (t->eType!=CXT_Element || std::string_view(CPLGetXMLValue(t,"name",""))!=name) continue;
        for (auto* c=t->psChild;c;c=c->psNext) {
            if (c->eType!=CXT_Element || std::string_view(c->pszValue)!="color") continue;
            std::array<std::uint8_t,3> rgb{};
            constexpr std::array channels{"r","g","b"};
            for (std::size_t i=0;i<rgb.size();++i) {
                const int v=std::stoi(CPLGetXMLValue(c,channels[i],"-1"));
                if (v<0 || v>255) throw std::runtime_error("Invalid chart color");
                rgb[i]=std::uint8_t(v);
            }
            data_->colors[CPLGetXMLValue(c,"name","")]=rgb;
        }
        break;
    }
    for (bool pattern:{false,true}) {
        const auto* group=CPLGetXMLNode(root,pattern?"patterns":"line-styles");
        for (auto* g=group?group->psChild:nullptr;g;g=g->psNext) {
            if (g->eType!=CXT_Element || std::string_view(g->pszValue)!=(pattern?"pattern":"line-style")) continue;
            const auto* id=CPLGetXMLValue(g,"name","");
            (pattern?data_->patterns:data_->lines)[id]=hpgl::read(g,pattern);
        }
    }
    const auto* symbols=CPLGetXMLNode(root,"symbols");
    for (auto* g=symbols?symbols->psChild:nullptr;g;g=g->psNext)
        if (g->eType==CXT_Element && std::string_view(CPLGetXMLValue(g,"name",""))=="QUESMRK1")
            data_->missingLine=hpgl::pointAsLine(g);
    if (data_->colors.empty() || data_->patterns.empty() || data_->lines.empty())
        throw std::runtime_error("Incomplete chart area graphics");
}
AreaGraphics::~AreaGraphics()=default;
std::optional<std::array<std::uint8_t,3>> AreaGraphics::color(std::string_view name) const {
    const auto it=data_->colors.find(name);
    return it==data_->colors.end()?std::nullopt:std::optional(it->second);
}
std::array<std::uint8_t,3> AreaGraphics::instructionColor(std::string_view name) const {
    return color(name.substr(0,5)).value_or(std::array<std::uint8_t,3>{});
}
const LineGraphic* AreaGraphics::line(std::string_view name) const {
    const auto it=data_->lines.find(name);
    return it==data_->lines.end()?nullptr:&it->second.line;
}
const LineGraphic* AreaGraphics::instructionLine(std::string_view name) const {
    const auto* style=line(name.substr(0,8));
    return style ? style : &data_->missingLine;
}
std::shared_ptr<const SymbolAtlas> AreaGraphics::tile(std::string_view name,double density,const SymbolAtlas& atlas) const {
    auto it=data_->patterns.find(name.substr(0,8));
    if (it==data_->patterns.end()) it=data_->patterns.find("QUESMRK1V");
    if (it==data_->patterns.end() || !std::isfinite(density) || density<=0 || density>65536) return {};
    std::lock_guard<std::mutex> lock(data_->mutex);
    const float physical=float(density);
    auto cached=data_->cache.find(it->first);
    if (cached!=data_->cache.end() && cached->second.density==physical) return cached->second.texture;
    auto texture=hpgl::raster(it->second,physical,*this,atlas);
    if (texture) data_->cache[it->first]={physical,texture};
    return texture;
}
}
