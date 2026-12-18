// 在内存海图中验证按图幅分配、保守栅格化、海图障碍与缺深规则，不依赖用户目录。
#include "../sdk/src/planning_grid.h"
#include <ogr_geometry.h>
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace enc;
using namespace enc::nav;
using namespace enc::nav::detail;
constexpr RiskOptions options{2,.5,15};

// Release 环境同样保留断言。
void require(bool valid,const char* message)
{
    if (!valid) throw std::runtime_error(message);
}

// 格坐标直接表示测试位置。日期线样本复用相同图形，仅平移窗口中心。
struct Scene {
    PlanningGrid grid{31,21,{0,0},1,111195.,111195.,{}};
    DayChart chart;

    // 构造格心、格角或格内任意地理位置。
    GeoPoint at(double x,double y) const { return grid.unproject({x,y}); }

    // 面故意不重复首点，检查读入时的闭环。
    Polygon box(double a=-5,double b=35,double top=-5,double bottom=25) const
    {
        return {{at(a,top),at(b,top),at(b,bottom),at(a,bottom)},{}};
    }

    // 用一幅图覆盖完整测试窗口。
    Cell cell(const std::string& id="A",int scale=5000) const
    {
        Cell c;
        c.id=id;
        c.scale=scale;
        c.coverage={box()};
        return c;
    }

    // 添加一条 DEPARE，允许显式缺深。
    void depth(const Polygon& p,std::optional<double> minimum)
    {
        auto& f=chart.features.emplace_back();
        f.depthMin=minimum;
        f.areas={p};
    }

    // 构造附带属性的通用点线面记录。
    ChartGeometry& object(const std::string& name,const std::string& key={},const std::string& value={})
    {
        auto& f=chart.lookupFeatures.emplace_back();
        f.objectIndex=static_cast<int>(chart.objects.size());
        auto& info=chart.objects.emplace_back();
        info.objectClass=name;
        if (!key.empty()) info.attributes={{key,value}};
        return f;
    }

    // 使用生产格网逻辑，仅将图幅读取换成内存回调。
    void run()
    {
        Catalog catalog;
        catalog.cells={cell()};
        buildWaterGrid(grid,catalog,options,{},[&](const auto&,const auto&){return chart;});
    }

    // 行向南、列向东，九宫格同样可检查角点接触。
    WaterCell get(int x,int y=10) const { return grid.cells.at(std::size_t(y)*grid.width+x); }
};

// 低优先级图只能补齐覆盖空洞，不得填补高优先级图内缺少深度的水域。
void coverage()
{
    Scene s;
    auto fine=s.cell("H"),coarse=s.cell("C",100000);
    fine.coverage.front().holes.push_back(s.box(2,6,2,16).outer);
    fine.exclusions={s.box(11,14)};
    s.depth(s.box(-5,20),6.);
    DayChart fallback;
    fallback.features.emplace_back().object=DayObject::LandArea;
    fallback.features.back().areas={s.box()};
    Catalog catalog;
    catalog.cells={coarse,fine};
    std::string order;
    const LoadChart load=[&](const Cell& c,const auto&){order+=c.id;return c.id=="H"?s.chart:fallback;};
    buildWaterGrid(s.grid,catalog,options,{},load);
    require(order=="HC" && s.get(4)==WaterCell::Land && s.get(12)==WaterCell::Land,"孔洞和排除面未由次图补齐");
    require(s.get(4,19)==WaterCell::Water && s.get(9)==WaterCell::Water && s.get(22)==WaterCell::Unknown,
            "高优先级图内缺深或选图规则错误");
    catalog.cells={fine};
    buildWaterGrid(s.grid,catalog,options,{},load);
    require(s.get(4)==WaterCell::Unknown && s.get(12)==WaterCell::Unknown,"无图覆盖区域未保留");
    fine.exclusions=fine.coverage;
    catalog.cells={fine,coarse};
    order.clear();
    buildWaterGrid(s.grid,catalog,options,{},load);
    require(order=="C" && s.get(8)==WaterCell::Land,"完全排除的图幅仍被读取");
    fine=s.cell("H");
    fine.usage=6;
    coarse.scale=fine.scale;
    catalog.cells={coarse,fine};
    order.clear();
    buildWaterGrid(s.grid,catalog,options,{},load);
    require(order=="H","相同比例尺未优先选择用途更详细的图幅");
}

// 共享深水边不能阻断，浅水、未测区、疏浚区与低测深点不被其他深水面覆盖。
void depths()
{
    Scene s;
    s.depth(s.box(-5,8),2.51);
    s.depth(s.box(8,18),6.);
    s.depth(s.box(1,3),2.5);
    s.depth(s.box(4,6),{});
    s.object("UNSARE").areas={s.box(10,12)};
    s.object("DRGARE","DRVAL1","3.7").areas={s.box(18,25)};
    s.object("DRGARE","DRVAL1","9m").areas={s.box(19,21)};
    s.object("DRGARE","DRVAL1","0").areas={s.box(23,24)};
    s.chart.soundings.emplace_back().points={{s.at(13,10),2.6},{s.at(15,10),2.5},{s.at(17,10),-1}};
    s.run();
    require(s.get(0)==WaterCell::Water && s.get(2)==WaterCell::UncertainDepth && s.get(5)==WaterCell::Unknown,
            "缺深与阈值比较异常");
    require(s.get(8)==WaterCell::Water && s.get(11)==WaterCell::Unknown && s.get(18)==WaterCell::Water,
            "深水共享边或未测区错误");
    require(s.get(13)==WaterCell::Water && s.get(15)==WaterCell::Shallow && s.get(17)==WaterCell::Shallow,
            "漏检同一组低测深点");
    require(s.get(20)==WaterCell::Unknown && s.get(22)==WaterCell::Water && s.get(23)==WaterCell::UncertainDepth &&
            s.get(27)==WaterCell::Unknown,"疏浚区或缺深余区错误");
}

// 角点和亚格小岛都不能从格网中消失。按真实几何处理岛中湖、岩礁、线状碍航物及沉船。
void shapes()
{
    Scene s;
    s.depth(s.box(),10.);
    auto island=s.box(2,12,2,18);
    island.holes.push_back(s.box(5,9,6,14).outer);
    auto& land=s.chart.features.emplace_back();
    land.object=DayObject::LandArea;
    land.areas={island,s.box(13.1,13.2,10.1,10.2)};
    auto& rock=s.chart.obstructions.emplace_back();
    rock.kind=HazardKind::Rock;
    rock.position=s.at(15.5,10.5);
    rock.depth=8;
    auto& line=s.chart.obstructions.emplace_back();
    line.geometry=HazardGeometry::Line;
    line.edges.emplace_back().points={s.at(18.5,1),s.at(18.5,18)};
    auto& wreck=s.chart.wrecks.emplace_back();
    wreck.geometry=HazardGeometry::Area;
    wreck.areas={s.box(21,25,3,17)};
    s.object("LNDARE").lines={{s.at(27,1),s.at(27,18)}};
    s.run();
    require(s.get(3)==WaterCell::Land && s.get(7)==WaterCell::Water && s.get(13)==WaterCell::Land,
            "面内环或小于一个格子的陆地丢失");
    for (int y=10;y<=11;++y) for (int x=15;x<=16;++x)
        require(s.get(x,y)==WaterCell::Hazard,"格角上的岩礁未阻断相邻四格");
    require(s.get(18)==WaterCell::Hazard && s.get(19)==WaterCell::Hazard && s.get(23)==WaterCell::Hazard &&
            s.get(27)==WaterCell::Land,"线状或面状障碍错误");
}

// 长斜边、凹角和孔洞逐格与独立的 GEOS 相交判定比对，检查扫描线没有漏格或额外封堵。
void slanted()
{
    Scene s;
    s.depth(s.box(),5.);
    Polygon island;
    OGRPolygon reference;
    const auto append=[&](Ring& ring,std::initializer_list<GridPoint> points) {
        OGRLinearRing outline;
        for (auto p : points) {
            ring.push_back(s.at(p.x,p.y));
            outline.addPoint(p.x,p.y);
        }
        outline.closeRings();
        require(reference.addRing(&outline)==OGRERR_NONE,"独立参照环无效");
    };
    append(island.outer,{{.3,1.1},{25.4,3.2},{28.2,18.8},{16.2,12.2},{5.3,19.2}});
    append(island.holes.emplace_back(),{{6.3,4.9},{12.9,6.4},{7.3,12.2}});
    auto& land=s.chart.features.emplace_back();
    land.object=DayObject::LandArea;
    land.areas={island};
    s.run();
    for (int y=0;y<s.grid.height;++y) for (int x=0;x<s.grid.width;++x) {
        OGRLinearRing box;
        box.addPoint(x-.5,y-.5);
        box.addPoint(x+.5,y-.5);
        box.addPoint(x+.5,y+.5);
        box.addPoint(x-.5,y+.5);
        box.closeRings();
        OGRPolygon square;
        require(square.addRing(&box)==OGRERR_NONE,"独立参照方格无效");
        require(s.get(x,y)==(reference.Intersects(&square)?WaterCell::Land:WaterCell::Water),
                "斜边覆盖与实际相交结果不符");
    }
}

// 岸工和进入限制为阻塞物，其他作业限制维持原检查器的分类。
void restricted()
{
    Scene s;
    s.depth(s.box(),8.);
    auto& pier=s.object("SLCONS");
    pier.primitive=1;
    pier.anchor=s.at(3,10);
    s.object("BRIDGE").lines={{s.at(6,1),s.at(6,19)}};
    s.object("RESARE","RESTRN","1,7").areas={s.box(10,12)};
    s.object("RESARE","RESTRN","14").areas={s.box(14,16)};
    s.object("RESARE","RESTRN","8").areas={s.box(18,20)};
    s.object("RESARE","RESTRN","1,3").areas={s.box(22,24)};
    s.run();
    for (const int x : {3,6,11,15,19}) require(s.get(x)==WaterCell::Restricted,"遗漏进入限制或构筑物");
    require(s.get(23)==WaterCell::Water,"错误扩展限制类别");
}

// 同一跨日期线图幅在当地连续，在相反经度不得跨越本初子午线产生伪影。
void antimeridian()
{
    Scene s;
    s.grid.center.lon=179.99999;
    s.depth(s.box(),6.);
    auto& land=s.chart.features.emplace_back();
    land.object=DayObject::LandArea;
    land.areas={s.box(13,20)};
    s.run();
    require(s.get(10)==WaterCell::Water && s.get(16)==WaterCell::Land && s.get(25)==WaterCell::Water,
            "日期线跨幅投影错误");
    Catalog catalog;
    catalog.cells={s.cell()};
    s.grid.center.lon=0.;
    buildWaterGrid(s.grid,catalog,options,{},[](const auto&,const auto&)->DayChart {
        throw std::runtime_error("窗口外的图幅被误读");
    });
    require(std::all_of(s.grid.cells.begin(),s.grid.cells.end(),[](WaterCell c){return c==WaterCell::Unknown;}),
            "没有海图时发布了水域");
}

// 加载失败和中途取消都不能发布旧格网或半成品。
void failures()
{
    Scene s;
    s.depth(s.box(),5.);
    s.run();
    Catalog catalog;
    catalog.cells={s.cell(),s.cell("B",9000)};
    bool stop=false;
    buildWaterGrid(s.grid,catalog,options,[&]{return stop;},[&](const auto&,const auto&){stop=true;return s.chart;});
    require(stop && s.get(6)==WaterCell::Unknown,"取消后发布了部分水域");
    bool failed=false;
    try {
        buildWaterGrid(s.grid,catalog,options,{},[&](const Cell& cell,const auto&){
            auto chart=s.chart;
            if (cell.id=="A") chart.error="图幅已变化";
            return chart;
        });
    } catch (const std::runtime_error& e) { failed=std::string(e.what()).find("图幅已变化")!=std::string::npos; }
    require(failed && s.get(6)==WaterCell::Unknown,"图幅读取失败后错误回落到粗图");
}
} // namespace

// 独立测试只链接 SDK，便于在无界面的环境核对。
int main()
{
    try {
        coverage();
        depths();
        shapes();
        slanted();
        restricted();
        antimeridian();
        failures();
    } catch (const std::exception& ex) {
        std::cerr<<ex.what()<<std::endl;
        return 1;
    }
    return 0;
}
