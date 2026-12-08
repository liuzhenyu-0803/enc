// 可选的线程局部阶段计时，只在性能工具显式启用时读取时钟，不改变渲染结果。
#pragma once
#include <array>
#include <chrono>

namespace enc::gl::profile {
enum Stage { BaseMesh, ClipMarks, FillArea, CoverageTest, Geometry, HazardEdges, HazardMarks, Points, Upload, Submit,
             FrameBuild, BaseStrokes, Lights, Glyphs, Mask, AttachLayer, DetachLayer, RasterGlyph, AtlasUpload, GlyphUpload, Count };
constexpr std::array names{"base_mesh","clip_marks","fill_area","coverage_test","geometry","hazard_edges","hazard_marks","points","upload","submit",
                           "frame_build","base_strokes","lights","glyphs","mask","attach_layer","detach_layer","glyph_raster","texture_upload","glyph_texture_upload"};
struct Counter { double ms=0; std::size_t calls=0; };
using Totals=std::array<Counter,Count>;
inline thread_local Totals* active=nullptr;
// 文字通路的覆盖掩膜也会上传，在独立的字形纹理计数中排除它。
inline thread_local bool textPass=false;
inline thread_local const void* textMask=nullptr;
struct TextUploadScope {
    explicit TextUploadScope(const void* mask) {textPass=true; textMask=mask;}
    ~TextUploadScope() {textPass=false; textMask=nullptr;}
};
// 内层（裁剪、面填充）也计入调用它的外层，其数值不可直接相加。
struct Timer {
    Counter* out;
    using Clock=std::chrono::steady_clock;
    Clock::time_point from{};
    explicit Timer(Stage stage,bool enabled=true):out(active && enabled ? &(*active)[stage] : nullptr) {if(out) from=Clock::now();}
    ~Timer() {if(out) {++out->calls;out->ms+=std::chrono::duration<double,std::milli>(Clock::now()-from).count();}}
};
}
