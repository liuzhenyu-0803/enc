// 水深区间贯穿原图检查、搜索格网、指定点诊断和候选复核，最后用真实图幅还原截图。
#include "../sdk/src/planning_grid.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using namespace enc;
using namespace enc::nav;
using detail::WaterCell;
constexpr RiskOptions vessel{1,.2,2,5,10,10};

// Release 下也保留断言和失败场景。
void require(bool valid,const std::string& reason)
{
    if (!valid) throw std::runtime_error(reason);
}

// 赤道附近按米布置航点和窄带。
GeoPoint at(double x,double y=0)
{
    return {x/111195.08,y/111195.08};
}

// 同一个矩形用于图幅覆盖或水深区。
Polygon box(double west=-500,double east=500,double south=-500,double north=500)
{
    return {{at(west,south),at(east,south),at(east,north),at(west,north)},{}};
}

// 仅替换图幅来源，三个入口共用同一套原始记录。
struct Scene {
    Catalog catalog;
    DayChart chart,coarse;
    Ring route{at(-120),at(120)};
    RiskOptions options=vessel;

    // 默认整条路线都在详细图内。
    Scene()
    {
        auto& cell=catalog.cells.emplace_back();
        cell.id="FINE";
        cell.scale=5000;
        cell.coverage={box()};
    }

    // 还原 DEPARE 解析后的可空数值，保留原始记录号。
    void depth(std::optional<double> lo,std::optional<double> hi={},const Polygon& area=box())
    {
        auto& f=chart.features.emplace_back();
        f.objectIndex=int(chart.objects.size());
        auto& info=chart.objects.emplace_back();
        info.objectClass="DEPARE";
        info.recordId=f.objectIndex+1;
        f.areas={area};
        f.depthMin=lo;
        f.depthMax=hi;
    }

    // DRGARE 保留原始属性文本，以覆盖缺值、单位混入和非数。
    void area(const char* name,const char* lo=nullptr,const char* hi=nullptr)
    {
        auto& f=chart.lookupFeatures.emplace_back();
        f.objectIndex=int(chart.objects.size());
        f.primitive=3;
        f.areas={box()};
        auto& info=chart.objects.emplace_back();
        info.objectClass=name;
        info.recordId=f.objectIndex+1;
        if (lo) info.attributes.emplace_back("DRVAL1",lo);
        if (hi) info.attributes.emplace_back("DRVAL2",hi);
    }

    // 候选复查重新读取时允许测试改变数据。
    detail::LoadChart loader() const
    {
        return [this](const Cell& c,const auto&){return c.id=="FINE"?chart:coarse;};
    }

    // 单独读格心，验证原图分类与搜索阶段一致。
    WaterCell center() const
    {
        detail::PlanningGrid grid{11,11,{0,0},1,111195.08,111195.08,{}};
        detail::buildWaterGrid(grid,catalog,options,{},loader());
        return grid.cells.at(grid.cells.size()/2);
    }

    // 在原始航线或传入的候选上独立直检。
    RiskReport check(const Ring& points) const
    {
        auto result=detail::inspect(catalog,points,options,{},loader());
        require(result.error.empty() && !result.cancelled,"原图检查未完成 "+result.error);
        return result;
    }

    // 用产品规划器验证指定点定位和最终候选。
    RoutePlan plan(const PlanProgress& progress={}) const
    {
        return detail::plan(catalog,route,options,{},progress,loader());
    }

    // 一条面记录完整覆盖两端。缺少下限时不能把上限当作可用的水深。
    void expect(WaterCell expected,const std::string& label,
                std::optional<double> lo={},std::optional<double> hi={}) const
    {
        require(center()==expected,label+" 格网分类错误");
        const auto report=check(route);
        const auto result=plan();
        if (expected==WaterCell::Water) {
            require(report.items.empty() && result.status==PlanStatus::Ready && !result.addedPoints &&
                    result.points.size()==2 && result.verification.items.empty(),label+" 充足水深未能直连");
            return;
        }
        const auto kind=expected==WaterCell::Unknown?RiskKind::NoDepth:RiskKind::ShallowArea;
        const auto level=expected==WaterCell::Shallow?RiskLevel::Danger:RiskLevel::Unknown;
        const auto status=expected==WaterCell::Shallow?PlanStatus::BlockedPoint:PlanStatus::NoData;
        require(report.items.size()==1 && result.status==status && result.conflict &&
                result.blockedWaypoint==0 && result.points.empty(),label+" 未正确定位起点或发布了候选");
        for (const auto* item:{&report.items.front(),&*result.conflict}) {
            require(item->kind==kind && item->level==level && item->blocksPlanning &&
                    item->cellId=="FINE" && item->recordId==(chart.objects.empty()?0:1),
                    label+" 风险级别或来源错误");
            if (kind==RiskKind::ShallowArea)
                require(item->depth==lo && item->depthMax==hi,label+" 区间上下限丢失或被替换");
        }
    }
};

// 上限与阈值相等仍过浅，下限与阈值相等不能证明整片区域过浅。
void ranges()
{
    const double nan=std::numeric_limits<double>::quiet_NaN();
    const double inf=std::numeric_limits<double>::infinity();
    const auto dep=[](std::optional<double> lo,std::optional<double> hi,WaterCell cell,const char* name) {
        Scene s;
        s.depth(lo,hi);
        s.expect(cell,name,lo,hi);
    };
    dep(1.21,2,WaterCell::Water,"下限充足");
    dep(1.21,{},WaterCell::Water,"仅有充足下限");
    dep(0,1.2,WaterCell::Shallow,"上限等于阈值");
    dep(-1,0,WaterCell::Shallow,"干出水域");
    dep(1.2,3,WaterCell::UncertainDepth,"下限等于阈值");
    dep(0,5.4,WaterCell::UncertainDepth,"区间跨阈值");
    dep(.5,{},WaterCell::UncertainDepth,"仅有不足下限");
    dep({},1,WaterCell::Unknown,"仅有上限");
    dep(8,2,WaterCell::Unknown,"上下限倒置");
    dep(nan,2,WaterCell::Unknown,"下限非数");
    dep(8,inf,WaterCell::Unknown,"上限无穷大");
    Scene boundary;
    boundary.options={.7,.1,2};
    boundary.depth(.8,2);
    boundary.expect(WaterCell::UncertainDepth,"十进制下限相等",.8,2);
    boundary.chart.features.front().depthMin=0;
    boundary.chart.features.front().depthMax=.8;
    boundary.expect(WaterCell::Shallow,"十进制上限相等",0,.8);
}

// 疏浚区和水深区按相同规则判定，未测区与图内资料缺口保留未知。
void dredged()
{
    Scene deep,shallow,uncertain;
    deep.area("DRGARE","2");
    deep.expect(WaterCell::Water,"疏浚深水");
    shallow.area("DRGARE","0","1.1");
    shallow.expect(WaterCell::Shallow,"疏浚浅水",0,1.1);
    uncertain.area("DRGARE","0","5.4");
    uncertain.expect(WaterCell::UncertainDepth,"疏浚区间",0,5.4);
    for (auto hi:{"1","3m","NaN","inf"}) {
        Scene invalid;
        invalid.area("DRGARE","2",hi);
        invalid.expect(WaterCell::Unknown,std::string("疏浚上限异常 ")+hi);
    }
    Scene invalid;
    invalid.area("DRGARE","1m","1.1");
    invalid.expect(WaterCell::Unknown,"疏浚下限异常");
    Scene unmeasured;
    unmeasured.area("UNSARE");
    unmeasured.expect(WaterCell::Unknown,"未测水域");
    Scene{}.expect(WaterCell::Unknown,"覆盖内无水深面");
}

// 一处深点不能推断整面可走，一处浅点应作为独立风险保留。
void evidence()
{
    Scene s;
    s.depth(0,5.4);
    s.chart.soundings.emplace_back().points={{at(0),10}};
    s.expect(WaterCell::UncertainDepth,"面内深点",0,5.4);
    s.chart.soundings.front().points.push_back({at(20),.5});
    const auto hits=s.check(s.route);
    require(hits.items.size()==2 && hits.items[0].kind==RiskKind::ShallowArea &&
            hits.items[0].level==RiskLevel::Unknown && hits.items[1].kind==RiskKind::Sounding &&
            hits.items[1].depth==.5 && hits.items[1].blocksPlanning,"浅点与区间风险应各自保留");

    // 粗图先列出且深度充足，详细图覆盖处不允许回退到粗图。
    Scene maps;
    maps.depth(10);
    std::swap(maps.coarse,maps.chart);
    auto coarse=maps.catalog.cells.front();
    coarse.scale=50000;
    coarse.id="COARSE";
    maps.catalog.cells.insert(maps.catalog.cells.begin(),coarse);
    maps.depth(0,5.4);
    maps.expect(WaterCell::UncertainDepth,"重叠图优先",0,5.4);
    maps.chart={};
    maps.expect(WaterCell::Unknown,"详细图缺深");
}

// 原图初检可能提前返回，单独触发格网的端点和侧向距离检查。
void searchEndpoints()
{
    detail::PlanningGrid grid{21,21,{0,0},1,111195.08,111195.08,{}};
    grid.cells.assign(grid.width*grid.height,WaterCell::Water);
    grid.cells.at(10*grid.width+15)=WaterCell::UncertainDepth;
    for (double x:{15.,13.}) {
        const auto path=detail::searchGrid(grid,{5,10},{x,10},1,{});
        require(path.status==PlanStatus::NoData && path.endpoint==1 && path.points.empty(),
                "终点或其检查带内的水深区间被误判为确认过浅");
    }
}

// 区间触及检查带外缘也要绕行。将受阻位置锁成途经点或终点时不能擅自移动。
void detour()
{
    Scene s;
    s.depth(6);
    s.depth(1.1,3,box(-20,20,4,60));
    const auto hit=s.check(s.route);
    require(hit.items.size()==1 && hit.items.front().blocksPlanning && hit.items.front().level==RiskLevel::Unknown &&
            hit.items.front().recordId==2,"漏检仅进入船舷外预留带的水深区");
    const auto around=s.plan();
    require(around.status==PlanStatus::Ready && around.addedPoints && around.verification.items.empty() &&
            s.check(around.points).items.empty(),"绕行缩窄检查带或放宽吃水预留");
    s.route.insert(s.route.begin()+1,at(0));
    const auto blocked=s.plan();
    require(blocked.status==PlanStatus::NoData && blocked.blockedWaypoint==1 && blocked.conflict &&
            blocked.conflict->recordId==2 && blocked.points.empty(),"侧带受阻时遗漏指定途经点");
    s.route.pop_back();
    s.chart.features.back().depthMax=1.2;
    const auto end=s.plan();
    require(end.status==PlanStatus::BlockedPoint && end.blockedWaypoint==1 && end.conflict &&
            end.conflict->level==RiskLevel::Danger && end.points.empty(),"终点侧带确认过浅仍放行");

    // 初次直检和绕行均可成功，复查时新出现的区间必须撤销候选。
    s.route={at(-120),at(120)};
    s.chart.features.back().depthMax=3;
    const auto changed=s.plan([&](auto stage,auto,auto) {
        if (stage==PlanStage::Verifying) s.chart.features.front().depthMin=1.1;
    });
    require(changed.status==PlanStatus::VerificationFailed && changed.conflict &&
            changed.conflict->level==RiskLevel::Unknown && changed.points.empty(),"复查忽略最新水深下限");
}

// 从截图近似还原 10.57 海里、方位 61 度的原稿，按来源记录检查真实范围。
void chesapeake()
{
    const auto catalog=readCatalog(std::filesystem::u8path(ENC_QUILT_FIXTURE_DIR));
    const Ring route{{-76.48684,38.91588},{-76.28871,39.00106}};
    const auto result=planRoute(catalog,route,vessel);
    require(result.status==PlanStatus::NoData && result.blockedWaypoint==0 && result.points.empty() &&
            result.conflict,"截图航线未正确定位到水深待核实的起点");
    const auto& hit=*result.conflict;
    require(hit.cellId=="US3MD1AA" && hit.recordId==1317 && hit.kind==RiskKind::ShallowArea &&
            hit.level==RiskLevel::Unknown && hit.blocksPlanning && hit.depth==0 && hit.depthMax &&
            std::abs(*hit.depthMax-5.4)<1.e-6 && hit.position.lon==route.front().lon &&
            hit.position.lat==route.front().lat,"截图航线起点来源、范围或坐标不符");
    require(result.directCheck && std::any_of(result.directCheck->items.begin(),result.directCheck->items.end(),
            [](const RiskItem& item){
                return item.kind==RiskKind::Land && item.level==RiskLevel::Danger &&
                       item.fromMeters>700 && item.fromMeters<850;
            }),"起点待核实不应掩盖后续直线穿陆");
}
} // namespace

// 内存规则与真实样本均须通过。
int main()
{
    try {
        ranges();
        dredged();
        evidence();
        searchEndpoints();
        detour();
        chesapeake();
    } catch (const std::exception& ex) {
        std::cerr<<ex.what()<<std::endl;
        return 1;
    }
    return 0;
}
