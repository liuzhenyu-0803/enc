// 使用米制内存图验证规划闭环。图幅解码与真实入口分离，其余全部走生产逻辑。
#include "../sdk/src/planning_grid.h"
#include <enc/navigation.h>
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace enc;
using namespace enc::nav;
constexpr RiskOptions options{2,.5,15};

// 断言与优化级别无关。
void require(bool valid,const char* message)
{
    if (!valid) throw std::runtime_error(message);
}

// 仅平移经度即可构造日期线样本。默认图幅宽 4 公里，两端位于赤道附近。
struct SampleChart {
    double origin=0;
    Catalog catalog;
    DayChart source;
    Ring route;

    // 米制测试坐标换算到赤道附近的地理坐标。
    GeoPoint at(double east,double north=0) const
    {
        return {std::remainder(origin+east/111195.08023,360.),north/111195.08023};
    }

    // 组织局部矩形、深度区或屏障。
    Polygon box(double west,double east,double south,double north) const
    {
        return {{at(west,south),at(east,south),at(east,north),at(west,north)},{}};
    }

    // 默认全域有充分水深。
    explicit SampleChart(double lon=0):origin(lon)
    {
        auto& cell=catalog.cells.emplace_back();
        cell.id="PORT";
        cell.coverage={box(-2000,2000,-2000,2000)};
        auto& area=source.features.emplace_back();
        area.areas=cell.coverage;
        area.depthMin=6.;
        route={at(-350),at(350)};
    }

    // 测试陆地与限制区可以独立阻断，也可与其他水深面共存。
    void land(const Polygon& shape)
    {
        auto& obstacle=source.features.emplace_back();
        obstacle.object=DayObject::LandArea;
        obstacle.areas={shape};
    }

    // 可在执行中改变图幅内容，确认发布前确实重读。
    RoutePlan run(const PlanProgress& progress={},const detail::CancelCheck& stop={},ShortLegOptions shortLegs={}) const
    {
        return detail::plan(catalog,route,options,stop,progress,[this](const auto&,const auto&){return source;},
                            DepthPolicy::RequireVerified,shortLegs);
    }
};

// 所有失败都必须丢弃部分航线及报告。
void expectFailure(const RoutePlan& plan,PlanStatus expected)
{
    if (plan.status!=expected) std::cerr<<plan.message<<std::endl;
    require(plan.status==expected && !plan.message.empty() && plan.points.empty() &&
            plan.requiredIndices.empty() && plan.verification.cellsRead==0,"失败原因或结果清理错误");
}

// 独立核对端点与指定途经点，不能通过移动原始位置解决绕障。
void checkReady(const SampleChart& chart,const RoutePlan& plan)
{
    if (plan.status!=PlanStatus::Ready) std::cerr<<plan.message<<std::endl;
    require(plan.status==PlanStatus::Ready && plan.points.size()==chart.route.size()+plan.addedPoints &&
            plan.requiredIndices.size()==chart.route.size(),"没有完整候选");
    require(plan.verification.cellsRead==1 && plan.verification.items.empty() &&
            !plan.verification.cancelled && plan.verification.error.empty(),"未按原图复查");
    require(simulate(plan.points,1.,0).totalMeters==plan.lengthMeters,"发布里程与回放不符");
    require(plan.requiredIndices.front()==0 && plan.requiredIndices.back()+1==plan.points.size(),"规划自动改动端点");
    for (std::size_t i=0;i<chart.route.size();++i) {
        const auto p=plan.points.at(plan.requiredIndices[i]);
        require(p.lon==chart.route[i].lon && p.lat==chart.route[i].lat,"指定点漂移");
    }
}

// 清洁直连无需建图。重复规划不会将先前转向点变成必经点。
void directAndVia()
{
    SampleChart chart;
    std::vector<PlanStage> stages;
    auto plan=chart.run([&](auto stage,auto,auto){stages.push_back(stage);});
    checkReady(chart,plan);
    require(!plan.addedPoints && !plan.avoidedItems &&
        stages==std::vector<PlanStage>{PlanStage::Checking,PlanStage::Verifying},"直达流程不符");
    chart.land(chart.box(-240,-140,-50,70));
    chart.route.insert(chart.route.begin()+1,chart.at(15));
    plan=chart.run();
    checkReady(chart,plan);
    require(plan.avoidedItems && plan.addedPoints && plan.requiredIndices[1]==plan.points.size()-2,
            "清洁航段被改变或绕行丢失");
    chart.land(chart.box(120,140,-2000,2000));
    expectFailure(chart.run(),PlanStatus::NoPath);
}

// 两个相距十米的指定点不能被合并。自动点可删，绕岛的必要航段必须留到原图复查。
void shortLegPreference()
{
    SampleChart chart;
    chart.land(chart.box(-250,-210,-60,60));
    chart.route.push_back(chart.at(360));
    const auto first=chart.run({},{},{0.});
    const auto merged=chart.run();
    checkReady(chart,first);
    checkReady(chart,merged);
    require(merged.addedPoints>0 && merged.addedPoints<first.addedPoints &&
            merged.requiredIndices[1]+2==merged.points.size(),"短航段简化未生效或改动人工航点");
    // 障碍居中时两个转向都不可少，强行合并会切入岸线或检查带。
    chart.source.features.resize(1);
    chart.land(chart.box(-40,40,-70,70));
    const auto necessary=chart.run();
    checkReady(chart,necessary);
    require(necessary.addedPoints==2,"删掉了必要的绕行点");
    expectFailure(planRoute(chart.catalog,chart.route,options,{},{},DepthPolicy::RequireVerified,{-1.}),
                  PlanStatus::InvalidInput);
}

// 日期线展开、扩大窗口、从无测深孔洞绕行以及进入限制都必须经过全程复查。
void detours()
{
    SampleChart chart(180.);
    chart.land(chart.box(-25,25,-420,420));
    const auto wide=chart.run();
    checkReady(chart,wide);
    require(wide.addedPoints && wide.lengthMeters>1000,"没有扩大绕行窗口");
    SampleChart gap;
    gap.catalog.cells.front().exclusions={gap.box(-40,60,-30,30)};
    const auto around=gap.run();
    checkReady(gap,around);
    require(around.addedPoints>0,"不能穿越覆盖空洞");
    SampleChart limits;
    auto& info=limits.source.objects.emplace_back();
    info.objectClass="RESARE";
    info.attributes.emplace_back("RESTRN","1,7");
    auto& shape=limits.source.lookupFeatures.emplace_back();
    shape.primitive=3;
    shape.objectIndex=0;
    shape.areas={limits.box(-80,80,-100,80)};
    const auto restricted=limits.run();
    checkReady(limits,restricted);
    require(restricted.addedPoints>0,"进入限制被直连跳过");
    info.attributes.front().second="17";
    const auto transit=limits.run();
    require(transit.status==PlanStatus::Ready && !transit.addedPoints,"枚举列表被错误地按子串匹配");
    info.objectClass="BRIDGE";
    require(limits.run().addedPoints>0,"没有桥下净空条件仍然穿桥");
}

// 原来最大的局部窗口向两侧各延伸 945 米，必须在更远处找到绕行通道。
void beyondLocalWindow()
{
    SampleChart chart(180.);
    chart.land(chart.box(-45,45,-1400,1400));
    chart.route.push_back(chart.at(700));
    int builds=0;
    const auto route=chart.run([&](auto stage,auto,auto){if (stage==PlanStage::Building) ++builds;});
    checkReady(chart,route);
    require(builds>=6 && route.requiredIndices[1]+2==route.points.size() &&
            std::any_of(route.points.begin(),route.points.end(),[](GeoPoint p) {
                return std::abs(p.lat)*111195.08023>1415.;
            }),"未绕过长障碍或改变了后续直达段");
    // 三次局部尝试及一次广域引导后，第二个精搜窗口取消，不能交付前半程。
    builds=0;
    expectFailure(chart.run([&](auto stage,auto,auto){if (stage==PlanStage::Building) ++builds;},
                            [&]{return builds>=6;}),PlanStatus::Cancelled);
    const auto late=chart.run([&](auto stage,auto,auto){
        if (stage==PlanStage::Verifying) chart.land(chart.box(-5,5,-2000,2000));
    });
    expectFailure(late,PlanStatus::VerificationFailed);
}

// 即使航段长达十公里，常规局部搜索可行时也不扩大范围。
void localFirst()
{
    SampleChart chart;
    auto& coverage=chart.catalog.cells.front().coverage;
    coverage={chart.box(-12000,12000,-12000,12000)};
    chart.source.features.front().areas=coverage;
    chart.route={chart.at(-5000),chart.at(5000)};
    chart.land(chart.box(-120,120,-1300,1300));
    int builds=0;
    const auto route=chart.run([&](auto stage,auto,auto){if (stage==PlanStage::Building) ++builds;});
    checkReady(chart,route);
    require(builds==1 && route.addedPoints,"已有局部绕行路线，仍然启动广域搜索");
}

// 粗格会封闭仅宽 70 米的通道，必须保留原有的局部细查机会。
void narrowPassage()
{
    SampleChart chart;
    chart.route={chart.at(-1500),chart.at(1500)};
    chart.land(chart.box(-50,50,-2000,150));
    chart.land(chart.box(-50,50,220,2000));
    checkReady(chart,chart.run());
}

// 路径搜索与原始几何复查不能共享一次成功判定。
void verifyAgain()
{
    SampleChart chart;
    const auto late=chart.run([&](PlanStage stage,auto,auto) {
        if (stage==PlanStage::Verifying) chart.land(chart.box(-.02,.02,7,8));
    });
    expectFailure(late,PlanStatus::VerificationFailed);
    const auto changed=chart.run([&](PlanStage stage,auto,auto) {
        if (stage==PlanStage::Verifying) chart.source.error="更新链已变化";
    });
    expectFailure(changed,PlanStatus::NoData);
    for (auto at:{PlanStage::Checking,PlanStage::Building,PlanStage::Searching,PlanStage::Verifying}) {
        SampleChart sample;
        sample.land(sample.box(-10,10,-5,5));
        bool stop=false;
        expectFailure(sample.run([&](auto stage,auto,auto){ stop=stage==at; },[&]{return stop;}),PlanStatus::Cancelled);
    }
}

// 未填参数、无图、无水深和起点受阻都不能生成降级直线。
void unavailable()
{
    SampleChart chart;
    expectFailure(planRoute(chart.catalog,chart.route,{2,.5,0}),PlanStatus::InvalidInput);
    expectFailure(planRoute(chart.catalog,chart.route,{2,.5,std::numeric_limits<double>::quiet_NaN()}),PlanStatus::InvalidInput);
    expectFailure(planRoute({},chart.route,options),PlanStatus::NoData);
    expectFailure(planRoute(chart.catalog,{{0,0},{1,0}},options),PlanStatus::Limit);
    chart.land(chart.box(-360,-330,-32,20));
    expectFailure(chart.run(),PlanStatus::BlockedPoint);
    chart.source.features.resize(1);
    chart.source.features.front().depthMin.reset();
    expectFailure(chart.run(),PlanStatus::NoData);
    chart.source.features.front().depthMin=2.5;
    expectFailure(chart.run(),PlanStatus::NoData);
    chart.source.features.front().depthMax=2.5;
    expectFailure(chart.run(),PlanStatus::BlockedPoint);
    chart.catalog.errors.emplace_back("缺少更新");
    expectFailure(chart.run(),PlanStatus::NoData);
}
} // namespace

// 核心用例可在无 Qt 环境单独运行。
int main()
{
    try {
        directAndVia();
        shortLegPreference();
        detours();
        beyondLocalWindow();
        localFirst();
        narrowPassage();
        verifyAgain();
        unavailable();
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<std::endl;
        return 1;
    }
    return 0;
}
