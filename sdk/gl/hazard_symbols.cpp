// 从固定版 chartsymbols.xml 和实际 PNG 读取点危险物的图块、定位点及测量修饰笔迹。
#include <enc/gl/hazard_marks.h>
#include "../src/gdal_drivers.h"
#include "point_symbol_geometry.h"
#include <cpl_minixml.h>
#include <gdal_priv.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>
#include <limits>
#include <stdexcept>

namespace enc::gl {
namespace {
// XML 必填坐标直接转为整数，损坏的图集不能用全零字段代替。
int number(const CPLXMLNode* node, const char* key)
{
    const char* value = CPLGetXMLValue(node,key,nullptr);
    int n = 0;
    if (value) {
        const auto end = value + std::char_traits<char>::length(value);
        const auto parsed = std::from_chars(value,end,n);
        if (parsed.ec == std::errc{} && parsed.ptr == end) return n;
    }
    throw std::runtime_error(std::string("Invalid symbol coordinate: ") + key);
}

// 逐行直接读入非预乘 RGBA，保留透明纹素的颜色供 GL_LINEAR 采样。
SymbolAtlas readPng(const std::filesystem::path& path)
{
    registerChartDrivers();
    const char* drivers[] = {"PNG",nullptr};
    std::unique_ptr<GDALDataset,decltype(&GDALClose)> image(
        static_cast<GDALDataset*>(GDALOpenEx(path.u8string().c_str(),GDAL_OF_RASTER,drivers,nullptr,nullptr)),GDALClose);
    if (!image || image->GetRasterCount() != 4)
        throw std::runtime_error("Expected RGBA8 chart atlas: " + path.u8string());
    SymbolAtlas atlas;
    atlas.width = image->GetRasterXSize();
    atlas.height = image->GetRasterYSize();
    constexpr GDALColorInterp channels[]{GCI_RedBand,GCI_GreenBand,GCI_BlueBand,GCI_AlphaBand};
    for (int i = 0; i < 4; ++i) {
        auto* band = image->GetRasterBand(i+1);
        if (band->GetRasterDataType() != GDT_Byte || band->GetColorInterpretation() != channels[i])
            throw std::runtime_error("Unexpected chart atlas channels: " + path.u8string());
    }
    atlas.rgba.resize(std::size_t(atlas.width)*atlas.height*4);
    int bands[] = {1,2,3,4};
    if (image->RasterIO(GF_Read,0,0,atlas.width,atlas.height,atlas.rgba.data(),atlas.width,atlas.height,
                        GDT_Byte,4,bands,4,GSpacing(atlas.width)*4,1,nullptr) != CE_None)
        throw std::runtime_error("Cannot read chart atlas: " + path.u8string());
    return atlas;
}

// 标深中仅三个修饰符是 HPGL 矢量。按其 PU、PD、CI 指令读取原始几何，尺寸单位为毫米。
template<class Line> void soundingStrokes(const CPLXMLNode* vector,Line add)
{
    constexpr double pi = 3.14159265358979323846;
    const int px = number(vector,"pivot.x"), py = number(vector,"pivot.y");
    double x = 0,y = 0,width = .30;
    std::istringstream commands(CPLGetXMLValue(vector,"HPGL",""));
    std::string command;
    while (std::getline(commands,command,';')) {
        if (command.empty()) continue;
        const auto verb = command.substr(0,2);
        std::string arg = command.substr(2);
        if (verb == "SP") continue;
        if (verb == "SW") {
            width = .30*std::max(1,std::stoi(arg));
        } else if (verb == "CI") {
            const double radius = .01*std::stod(arg);
            // 圆周保留足够细的分段，按实际屏幕密度放大时仍为连续笔迹。
            constexpr int steps = 96;
            for (int i = 0; i < steps; ++i) {
                const double a = 2*pi*i/steps, b = 2*pi*(i+1)/steps;
                add(x+radius*std::cos(a),y+radius*std::sin(a),x+radius*std::cos(b),y+radius*std::sin(b),width);
            }
        } else if (verb == "PU" || verb == "PD") {
            std::replace(arg.begin(),arg.end(),',',' ');
            std::istringstream coords(arg);
            int xx,yy;
            while (coords >> xx >> yy) {
                const double nextX = .01*(xx-px), nextY = .01*(yy-py);
                if (verb == "PD") add(x,y,nextX,nextY,width);
                x = nextX; y = nextY;
            }
        } else throw std::runtime_error("Unsupported HPGL sounding modifier: " + command);
    }
}
}

HazardSymbols HazardSymbols::load(const std::filesystem::path& directory,ColorScheme scheme)
{
    CPLXMLTreeCloser tree(CPLParseXMLFile((directory/"chartsymbols.xml").u8string().c_str()));
    if (!tree) throw std::runtime_error("Cannot parse chartsymbols.xml");
    const auto* root = CPLGetXMLNode(tree.get(),"=chartsymbols");
    if (!root) throw std::runtime_error("Missing chartsymbols root");
    const auto* tables = CPLGetXMLNode(root,"color-tables");
    constexpr std::array colors{"DAY_BRIGHT","DUSK","NIGHT"};
    const auto palette = colors.at(static_cast<std::size_t>(scheme));
    const char* filename = nullptr;
    for (auto* table = tables ? tables->psChild : nullptr; table; table = table->psNext) {
        if (table->eType == CXT_Element && std::string_view(CPLGetXMLValue(table,"name","")) == palette) {
            filename = CPLGetXMLValue(table,"graphics-file.name",nullptr);
        }
    }
    if (!filename) throw std::runtime_error("Missing color atlas");
    HazardSymbols result;
    result.scheme_ = scheme;
    result.directory_ = directory;
    result.rules_ = std::make_shared<LookupRules>(directory/"chartsymbols.xml");
    result.areas_=std::make_shared<AreaGraphics>(directory,scheme);
    result.atlas_ = readPng(directory/std::filesystem::u8path(filename));
    const auto* symbols = CPLGetXMLNode(root,"symbols");
    for (auto* symbol = symbols ? symbols->psChild : nullptr; symbol; symbol = symbol->psNext) {
        if (symbol->eType != CXT_Element || std::string_view(symbol->pszValue) != "symbol") continue;
        const std::string name = CPLGetXMLValue(symbol,"name","");
        const bool sounding = name.compare(0,6,"SOUNDS") == 0 || name.compare(0,6,"SOUNDG") == 0;
        const auto* bitmap=CPLGetXMLNode(symbol,"bitmap");
        const auto* vector=CPLGetXMLNode(symbol,"vector");
        const std::string_view prefer=CPLGetXMLValue(symbol,"prefer-bitmap","yes");
        if (!sounding && vector && (!bitmap || prefer=="no" || prefer=="false")) {
            auto mesh=compilePointSymbol(symbol,*result.areas_);
            for (const auto& v:mesh) result.reach96_=std::max(result.reach96_,std::hypot(v.dx,v.dy)*96./25.4);
            result.vectors_[name]=std::move(mesh);
        }
        if (bitmap) {
            const AtlasMark mark{{number(bitmap,"graphics-location.x"),number(bitmap,"graphics-location.y"),
                                  number(bitmap,"width"),number(bitmap,"height")},number(bitmap,"pivot.x"),number(bitmap,"pivot.y")};
            const auto& box = mark.source;
            if (box.left < 0 || box.top < 0 || box.width <= 0 || box.height <= 0 ||
                box.left > result.atlas_.width-box.width || box.top > result.atlas_.height-box.height)
                throw std::runtime_error("Invalid atlas rectangle for " + name);
            result.symbols_[name] = mark;
            // 原版 PASTRK/PLNPOS 等七个非 ENC 图块的 pivot 是 INT_MIN。纹素存在，
            // 但不能按海图标位放置，保留资源记录而不把它们纳入视口空间查询半径。
            if (mark.pivotX==std::numeric_limits<int>::min() || mark.pivotY==std::numeric_limits<int>::min()) continue;
            result.reach96_ = std::max({result.reach96_,std::abs(double(mark.pivotX)),std::abs(double(mark.pivotY)),
                                        std::abs(double(box.width)-mark.pivotX),std::abs(double(box.height)-mark.pivotY)});
        } else if (sounding) {
            if (!vector) throw std::runtime_error("Missing sounding geometry: " + name);
            auto& strokes = result.strokes_[name];
            strokes.clear();
            soundingStrokes(vector,[&](double x,double y,double xx,double yy,double w) {
                strokes.push_back({x,y,xx,yy,w});
                const double reach = std::max({std::abs(x),std::abs(y),std::abs(xx),std::abs(yy)}) + w*.5;
                result.reach96_ = std::max(result.reach96_,reach*96./25.4);
            });
        }
    }
    if (!result.find("QUESMRK1")) throw std::runtime_error("Missing QUESMRK1 chart symbol");
    return result;
}

// 只有实际图块返回可取样区域，缺项由绘制指令选择固定版缺省符号。
const AtlasMark* HazardSymbols::find(const std::string& name) const
{
    const auto it = symbols_.find(name);
    return it != symbols_.end() ? &it->second : nullptr;
}
}
