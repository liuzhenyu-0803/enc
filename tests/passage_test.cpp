// 独立核对直检、绕行、候选复核和历史图幅中的指定点诊断。
#include "../sdk/src/planning_grid.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace enc;
using namespace enc::nav;
constexpr RiskOptions vessel{1,.4,1,4,6,1};

// 失败直接给出规则名称，Release 配置同样执行。
void require(bool condition,const char* reason)
{
    if (!condition) throw std::runtime_error(reason);
}

// 赤道附近的米制测试坐标。
GeoPoint at(double x,double y)
{
    return {x/111195.08,y/111195.08};
}

// 不闭合的海图外环由正式投影层闭合。
Polygon box(double west,double east,double south,double north)
{
    return {{at(west,south),at(east,south),at(east,north),at(west,north)},{}};
}

// 水深充足且桥梁横跨整个图幅，不能从图外偷绕。
struct Scene {
    Catalog catalog;
    DayChart chart;
    Ring route{at(-120,0),at(120,0)};

    // 构建完整图源，垂直和测深基准互不替代。
    Scene()
    {
        auto& cell=catalog.cells.emplace_back();
        cell.id="TEST";
        cell.coverage={box(-500,500,-500,500)};
        auto& sea=chart.features.emplace_back();
        sea.areas=cell.coverage;
        sea.depthMin=10;
        chart.verticalDatum=16;
    }

    // 一个海图记录配一份独立的点或面几何。
    ChartGeometry& add(const char* name,int id)
    {
        auto& info=chart.objects.emplace_back();
        info.objectClass=name;
        info.recordId=id;
        auto& f=chart.lookupFeatures.emplace_back();
        f.objectIndex=int(chart.objects.size()-1);
        f.primitive=3;
        return f;
    }

    // 样本中的两座桥墩和固定桥同图、同位，净宽略小于支点间距。
    void bridge()
    {
        add("BRIDGE",1).areas={box(-5,5,-500,500)};
        chart.objects.front().attributes={{"CATBRG","1"},{"VERCLR","8"},{"HORCLR","49"}};
        for (int y:{-25,25}) {
            auto& pier=add("PYLONS",y+50);
            pier.primitive=1;
            pier.anchor=at(0,y);
            chart.objects.back().attributes={{"CATPYL","5"}};
        }
    }

    // 只替换数据源，保留实际的搜索器和原图复查。
    RoutePlan plan(RiskOptions values=vessel,const PlanProgress& progress={}) const
    {
        return detail::plan(catalog,route,values,{},progress,[this](const auto&,const auto&){return chart;});
    }

    // 直检不能继承自动搜索用的格网。
    RiskReport check(RiskOptions values=vessel) const
    {
        return detail::inspect(catalog,route,values,{},[this](const auto&,const auto&){return chart;});
    }
};

// 明确的非通行类限制保留提示，禁入优先，未知值不默许，航点不能静默迁移。
void restrictionCases()
{
    Scene s;
    s.add("RESARE",2208).areas={box(-30,30,-80,80)};
    s.chart.objects[0].attributes={{"RESTRN","1,3,13"}};
    auto& code=s.chart.objects[0].attributes[0].second;
    auto result=s.plan();
    require(result.status==PlanStatus::Ready && !result.addedPoints && !result.avoidedItems &&
            result.verification.items.size()==1,"作业限制不应迫使单纯经过的船舶绕行");
    const auto& notice=result.verification.items.front();
    require(notice.level==RiskLevel::Caution && !notice.blocksPlanning &&
            notice.title.find("禁止造波")!=std::string::npos,"注意项未保留");
    for (auto value:{"","8","14","17,8","99","1,,3","8,7"}) {
        code=value;
        auto report=s.check();
        require(report.items.size()==1 && report.items.front().blocksPlanning,"存在未核实条件时放行");
        require(report.items.front().level==(code=="8,7"?RiskLevel::Danger:RiskLevel::Unknown),"禁入优先级错误");
    }
    code="8";
    const auto around=s.plan();
    require(around.status==PlanStatus::Ready && around.addedPoints && around.avoidedItems==1,"未绕开限制区");
    s.route.insert(s.route.begin()+1,at(0,0));
    const auto failure=s.plan();
    require(failure.status==PlanStatus::BlockedPoint && failure.blockedWaypoint==1 && failure.conflict &&
            failure.conflict->recordId==2208 && failure.conflict->areas && failure.conflict->position.lon==0 &&
            failure.message.find("途经点 1")!=std::string::npos && failure.points.empty(),"未准确定位到指定途经点");
    s.route.erase(s.route.begin()+1);
    code="13";
    const auto changed=s.plan(vessel,[&](auto stage,auto,auto){if (stage==PlanStage::Verifying) code="7";});
    require(changed.status==PlanStatus::VerificationFailed && changed.conflict && changed.points.empty(),
            "原图条件改变后沿用了直检时的放行结论");
}

// 穿过固定桥孔、偏离桥孔和压上桥墩必须产生不同的判断。
void bridgeCases()
{
    Scene s;
    s.bridge();
    auto plan=s.plan();
    require(plan.status==PlanStatus::Ready && !plan.addedPoints && plan.verification.items.size()==1 &&
            plan.verification.items[0].level==RiskLevel::Clear && !plan.verification.items[0].areas,
            "应只放行明确桥孔，不能高亮整座桥");
    s.route={at(-120,45),at(120,45)};
    const auto detour=s.plan();
    require(detour.status==PlanStatus::Ready && detour.addedPoints && detour.avoidedItems==1 &&
            !detour.verification.items.empty(),"未通过局部桥孔绕航");
    for (const auto& item:detour.verification.items)
        require(!item.blocksPlanning && item.level==RiskLevel::Clear,"绕行穿越非通航桥体");
    s.route={at(0,0),at(0,70)};
    const auto along=s.check();
    require(std::any_of(along.items.begin(),along.items.end(),[](const auto& item) {
        return item.kind==RiskKind::Bridge && item.blocksPlanning && item.fromMeters>20.;
    }),"从桥孔内出发后触及桥体，不应把起点本身判为受阻");
    s.route={at(-120,22.5),at(120,22.5)};
    const auto pier=s.check();
    require(std::any_of(pier.items.begin(),pier.items.end(),[](const auto& item) {
        return item.kind==RiskKind::Pier && item.level==RiskLevel::Danger;
    }),"船舷外检查带压到支柱仍放行");
    s.route={at(-120,0),at(120,0)};
    auto test=[&](RiskOptions p,RiskLevel level) {
        const auto report=s.check(p);
        require(report.items.size()==1 && report.items.front().level==level &&
                report.items.front().blocksPlanning,"净宽、净高、基准或桥孔位置判定不符");
    };
    test({1,.4,1},RiskLevel::Unknown);
    test({1,.4,1,4,7,1},RiskLevel::Danger);
    test({1,.4,1,47,6,1},RiskLevel::Danger);
    require(s.plan({1,.4,1,4,7,1}).status==PlanStatus::NoPath,"净高不足仍从桥下通过");
    s.chart.verticalDatum=0;
    test(vessel,RiskLevel::Unknown);
    s.chart.verticalDatum=999;
    test(vessel,RiskLevel::Unknown);
    s.chart.verticalDatum=16;
    auto& attrs=s.chart.objects[0].attributes;
    attrs[0].second="2";
    test(vessel,RiskLevel::Unknown);
    attrs[0].second="1";
    attrs[1].second="8ft";
    test(vessel,RiskLevel::Unknown);
    attrs[1].second="8";
    attrs.emplace_back("VERACC","1");
    test(vessel,RiskLevel::Danger);
    attrs.back()={"HORACC","?"};
    test(vessel,RiskLevel::Unknown);
    attrs.pop_back();
    s.chart.lookupFeatures[0].visibleEdgeQualities={0,4};
    test(vessel,RiskLevel::Unknown);
    s.chart.lookupFeatures[0].visibleEdgeQualities.clear();
    s.chart.lookupFeatures.pop_back();
    test(vessel,RiskLevel::Unknown);
    require(s.plan().status==PlanStatus::NoPath,"缺失桥孔时意外开放了整桥");
    for (auto p:{RiskOptions{1,0,1,-1},RiskOptions{1,0,1,4,301},RiskOptions{1,0,1,4,6,-.02},
                 RiskOptions{1,0,1,std::numeric_limits<double>::infinity()}})
        require(s.plan(p).status==PlanStatus::InvalidInput && !s.check(p).error.empty(),"未拦截非法船况");
}

// 基准采用物标、局部区域、图幅的顺序。不同基准跨过同一桥体时不猜测。
void datumCases()
{
    Scene s;
    s.bridge();
    s.add("M_VDAT",2).areas={box(-200,200,-600,600)};
    s.chart.objects.back().attributes={{"VERDAT","30"}};
    auto check=[&](RiskLevel expected,const char* note) {
        const auto report=s.check();
        require(report.items.size()==1 && report.items.front().level==expected &&
                report.items.front().note.find(note)!=std::string::npos,"未按覆盖范围采用垂直基准");
    };
    check(RiskLevel::Clear,"垂直基准 30");
    s.chart.lookupFeatures.back().areas={box(-200,200,0,600)};
    check(RiskLevel::Unknown,"垂直基准 未知");
    s.chart.objects[0].attributes.emplace_back("VERDAT","21");
    check(RiskLevel::Clear,"垂直基准 21");
    s.chart.objects[0].attributes.pop_back();
    s.chart.lookupFeatures.back().areas={box(100,200,0,600)};
    check(RiskLevel::Clear,"垂直基准 16");
}

// 按截图参照物还原近似航点，判断依赖海图记录，不把坐标或编号写入产品规则。
void chesapeake()
{
    const auto catalog=readCatalog(std::filesystem::u8path(ENC_QUILT_FIXTURE_DIR));
    const Ring route{{-76.44728,38.78325},{-76.45299,38.74257},{-76.35540,39.01814}};
    const RiskOptions values{.2,.2,1,3,4,1};
    const auto report=checkRoute(catalog,route,values);
    require(report.error.empty() && report.items.size()>=4,"未读取历史海图中的风险");
    for (int id:{2208,790,787}) {
        const auto item=std::find_if(report.items.begin(),report.items.end(),[&](const auto& r) {
            return r.cellId=="US3MD1AA" && r.recordId==id;
        });
        require(item!=report.items.end() && item->areas && item->blocksPlanning,"历史记录遗漏或误放行");
        if (id==2208) require(item->kind==RiskKind::Restriction && item->note.find("334.170")!=std::string::npos,
                              "限制原文丢失");
        else require(item->kind==RiskKind::Bridge && item->title=="桥孔位置待核实" &&
                     item->note.find(id==790?"17.60":"55.40")!=std::string::npos,"未标明各桥梁记录的净空或错误放行");
    }
    const auto failure=planRoute(catalog,route,{.2,.2,1});
    require(failure.status==PlanStatus::BlockedPoint && failure.blockedWaypoint==1 && failure.conflict &&
            failure.conflict->recordId==2208 && failure.conflict->level==RiskLevel::Unknown &&
            failure.conflict->cellId=="US3MD1AA","规划提示未对应真实限制区");
    std::cout<<failure.message<<" · "<<failure.conflict->cellId<<" #"<<failure.conflict->recordId<<std::endl;
}
} // namespace

// 按层验证枚举、几何和真实图源，任一项失败均返回非零。
int main()
{
    try {
        restrictionCases();
        bridgeCases();
        datumCases();
        chesapeake();
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<std::endl;
        return 1;
    }
    return 0;
}
