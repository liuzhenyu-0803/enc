// 原生 GL 线的覆盖纹理。跨界笔迹可完整绘制，其余片元按当前图幅的有效多边形裁剪。
#pragma once
#include <enc/gl/chart_base.h>
namespace enc::gl {
// 合成“本单元或所有海图以外”的准入范围，空纹理表示视口全覆盖。
std::shared_ptr<const SymbolAtlas> exteriorCoverage(const std::shared_ptr<const SymbolAtlas>& own,
                                                    const std::shared_ptr<const SymbolAtlas>& all);
bool coveragePixel(const std::shared_ptr<const SymbolAtlas>&,double x,double y,const ChartBaseView&);
class StrokeCoverage {
public:
    explicit StrokeCoverage(const Cell&);
    std::size_t estimatedCpuBytes() const;
    std::shared_ptr<const SymbolAtlas> texture(const ChartBaseView&) const;
private:
    // 双精度、归一化墨卡托坐标；世界副本在确定视口后选取。
    struct Edge {double x1,y1,x2,y2;};
    std::vector<Edge> edges_;
    double west_=1,east_=0;
};
}
