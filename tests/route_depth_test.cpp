// 水深区间贯穿原图检查、搜索格网、指定点诊断和候选复核，最后用真实图幅还原截图。
#include "../sdk/src/planning_grid.h"
#include <algorithm>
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

// 待核实候选必须保留指定坐标和完整风险，只有无法确定的水深区间可以随候选发布。
void expectReview(const RoutePlan& result,const Ring& required)
{
    require(result.status==PlanStatus::NeedsReview && result.requiredIndices.size()==required.size() &&
            result.points.size()==required.size()+result.addedPoints && !result.blockedWaypoint &&
            !result.verification.cancelled && result.verification.error.empty() && result.verification.cellsRead,
            "未生成完整待核实候选 "+result.message);
    for (std::size_t i=0;i<required.size();++i) {
        const auto p=result.points.at(result.requiredIndices[i]);
        require(p.lon==required[i].lon && p.lat==required[i].lat,"生成待核实候选时移动了指定点");
    }
    bool found=false;
    for (const auto& item:result.verification.items) {
        if (item.kind==RiskKind::ShallowArea && item.level==RiskLevel::Unknown) {
            require(item.blocksPlanning && item.depth && item.leg+1<result.points.size(),"待核实项被清除或降级");
            found=true;
        } else require(!item.blocksPlanning,"待核实候选仍带有其他阻断项");
    }
    require(found,"候选缺少待核实航段");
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

    // 仅模拟场景显式允许带水深待核实项的候选。
    RoutePlan preview(const PlanProgress& progress={}) const
    {
        return detail::plan(catalog,route,options,{},progress,loader(),DepthPolicy::AllowUncertain);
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
        const auto simulated=preview();
        if (expected==WaterCell::UncertainDepth) {
            expectReview(simulated,route);
            const auto& first=simulated.verification.items.front();
            require(first.cellId=="FINE" && first.recordId==1 && first.depth==lo && first.depthMax==hi &&
                    first.touchesStart && simulated.verification.items.back().touchesEnd,
                    label+" 候选遗漏首尾水深范围或来源");
        } else require(simulated.status==status && simulated.points.empty(),label+" 误放行明确浅水或无效资料");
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
    const auto preferred=s.preview();
    require(preferred.status==PlanStatus::Ready && preferred.addedPoints && s.check(preferred.points).items.empty(),
            "能完全绕开时仍留下待核实航段");
    s.route.insert(s.route.begin()+1,at(0));
    const auto blocked=s.plan();
    require(blocked.status==PlanStatus::NoData && blocked.blockedWaypoint==1 && blocked.conflict &&
            blocked.conflict->recordId==2 && blocked.points.empty(),"侧带受阻时遗漏指定途经点");
    expectReview(s.preview(),s.route);
    s.route.pop_back();
    expectReview(s.preview(),s.route);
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

// 指定点位于区间内时尽早离开。中间存在贯穿整幅图的待核实带时，保留实际相交范围。
void preferKnownDepth()
{
    Scene s;
    s.depth(6);
    s.depth(0,5.4,box(-200,20,-10,10));
    const auto exit=s.preview();
    expectReview(exit,s.route);
    double exposure=0;
    for (const auto& hit:s.check(exit.points).items) exposure+=hit.toMeters-hit.fromMeters;
    require(exposure>0 && exposure<70,"明明能就近进入已知深水，仍在待核实区直行约 140 米");

    s.chart.features.back().areas={box(-20,20)};
    const auto cross=s.preview();
    expectReview(cross,s.route);
    const auto& items=cross.verification.items;
    require(items.front().fromMeters>0 && items.back().toMeters<cross.lengthMeters,
            "中间待核实区间被误标成指定起终点风险");
}

// 先在广域寻找可核实的绕行，只有严格搜索无解时才允许保留待核实区间。
void wideDepthDetour()
{
    Scene s;
    const auto coverage=box(-2000,2000,-2000,2000);
    s.catalog.cells.front().coverage={coverage};
    s.route={at(-350),at(350)};
    s.depth(6,{},coverage);
    s.depth(0,5.4,box(-45,45,-1400,1400));
    const auto clear=s.preview();
    require(clear.status==PlanStatus::Ready && clear.addedPoints && clear.verification.items.empty(),
            "可以扩大范围绕开待核实水深，却优先穿越");

    // 过浅屏障仅能从局部窗口外绕过，且绕过去仍要穿过待核实带。
    s.chart.features.back().areas={box(-45,45,-2000,2000)};
    s.depth(0,1,box(-20,20,-1400,1400));
    require(s.plan().status==PlanStatus::NoPath,"严格搜索穿过了贯穿整图的待核实水域");
    const auto review=s.preview();
    expectReview(review,s.route);
    require(review.addedPoints && review.lengthMeters>2800,"广域加权搜索未避开已知过浅区");
}

// 首段不可避免的待核实水深不应使下一段直接放弃绕行，复查也只允许首段保留该类记录。
void mixedLegs()
{
    Scene s;
    s.depth(6);
    s.route={at(-180),at(0),at(180)};
    s.depth(0,3,box(-200,-150));
    s.depth(0,3,box(50,100,-40,40));
    const auto preview=s.preview();
    expectReview(preview,s.route);
    const auto via=preview.requiredIndices[1];
    require(via+2<preview.points.size() &&
            std::all_of(preview.verification.items.begin(),preview.verification.items.end(),
                        [via](const auto& item){return item.leg<via;}),
            "已有待核实航段导致下一段没有绕开区间");
    const auto late=s.preview([&](PlanStage stage,auto,auto) {
        if (stage==PlanStage::Verifying) s.depth(0,3,box(130,150));
    });
    require(late.status==PlanStatus::VerificationFailed && late.points.empty() && late.conflict &&
            late.conflict->level==RiskLevel::Unknown && late.conflict->leg>=via,
            "其他航段复查中新发现的风险被首段豁免");
}

// 水深范围与其他风险重叠时，指定点、搜索格网和发布前的独立复核都不能放过硬性阻断。
void hardConflicts()
{
    Scene s;
    s.depth(0,5.4);
    s.chart.soundings.emplace_back().points={{s.route.back(),.5}};
    const auto shallow=s.preview();
    require(shallow.status==PlanStatus::BlockedPoint && shallow.blockedWaypoint==1 && shallow.conflict &&
            shallow.conflict->kind==RiskKind::Sounding && shallow.points.empty(),"起点待核实掩盖了终点浅测点");
    s.chart.soundings.clear();
    s.catalog.cells.front().exclusions={box(-200,-90)};
    const auto gap=s.preview();
    require(gap.status==PlanStatus::NoData && gap.points.empty(),"允许了缺图的起点");
    s.catalog.cells.front().exclusions.clear();
    s.area("RESARE");
    const auto restricted=s.preview();
    require(restricted.status==PlanStatus::BlockedPoint && restricted.points.empty() && restricted.conflict &&
            restricted.conflict->kind==RiskKind::Restriction,"把未注明限制条件的区域当作待核实水深放行");
    s.chart.objects.back().objectClass="UNSARE";
    s.chart.lookupFeatures.back().areas={box(-20,20,-40,40)};
    const auto around=s.preview();
    expectReview(around,s.route);
    require(around.addedPoints,"待核实区内的未测区未被避开");
    const auto late=s.preview([&](PlanStage stage,auto,auto) {
        if (stage==PlanStage::Verifying) s.depth(0,1);
    });
    require(late.status==PlanStatus::VerificationFailed && late.points.empty() && late.conflict &&
            late.conflict->level==RiskLevel::Danger,"复查新发现明确浅水仍发布候选");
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
    // 远端在跨湾桥另一侧。允许待核实水深后应进入搜索，不能同时豁免桥梁和陆地。
    const auto far=planRoute(catalog,route,vessel,{},{},DepthPolicy::AllowUncertain);
    require(far.status==PlanStatus::NoPath && far.points.empty() && !far.blockedWaypoint &&
            far.message.find("已将水深待核实区纳入模拟搜索")!=std::string::npos &&
            far.directCheck && far.conflict && far.conflict->kind==RiskKind::Land,
            "跨湾原稿仍在起点被拒绝或越过其他障碍");
    const auto crossing=checkRoute(catalog,{{-76.395,38.96},{-76.395,39.02}},vessel);
    for (int id:{790,787}) {
        require(crossing.error.empty() && std::any_of(crossing.items.begin(),crossing.items.end(),[id](const auto& item){
            return item.kind==RiskKind::Bridge && item.blocksPlanning && item.recordId==id &&
                   item.level==(id==790?RiskLevel::Danger:RiskLevel::Unknown);
        }),"跨湾水道检查缺失净高或桥孔位置阻断");
    }
    // 保留同一起点，在桥前结束，原直线仍穿陆。候选必须同时绕陆并保留待核实风险。
    const Ring nearRoute{route.front(),{-76.395,38.96}};
    const auto preview=planRoute(catalog,nearRoute,vessel,{},{},DepthPolicy::AllowUncertain);
    expectReview(preview,nearRoute);
    const auto original=checkRoute(catalog,nearRoute,vessel);
    require(std::any_of(original.items.begin(),original.items.end(),[](const auto& item){
        return item.kind==RiskKind::Land && item.level==RiskLevel::Danger;
    }),"桥前原稿没有复现直线穿陆");
    const auto checked=checkRoute(catalog,preview.points,vessel);
    require(preview.addedPoints && checked.error.empty() && checked.items.size()==preview.verification.items.size() &&
            std::none_of(checked.items.begin(),checked.items.end(),[](const auto& item){return item.kind==RiskKind::Land;}),
            "截图航线的候选未绕开陆地或复查记录不全");
    const auto& items=preview.verification.items;
    require(std::any_of(items.begin(),items.end(),[&](const auto& item){
        return item.cellId==hit.cellId && item.recordId==hit.recordId && item.depth==hit.depth &&
               item.depthMax==hit.depthMax && item.leg==0 && item.touchesStart;
    }),"绕行后遗漏 #1317 起点水深风险");
    // 使用 PC 新建小艇的默认船况复验同一近岸起点。
    const RiskOptions smallBoat{.8,.2,2,2.5,1.6,.5};
    expectReview(planRoute(catalog,nearRoute,smallBoat,{},{},DepthPolicy::AllowUncertain),nearRoute);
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
        preferKnownDepth();
        wideDepthDetour();
        mixedLegs();
        hardConflicts();
        chesapeake();
    } catch (const std::exception& ex) {
        std::cerr<<ex.what()<<std::endl;
        return 1;
    }
    return 0;
}
