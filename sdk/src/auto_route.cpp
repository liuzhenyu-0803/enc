// 离线规划只生成候选。搜索读栅格，最终发布依赖独立重读的原始矢量检查。
#include "planning_grid.h"
#include <enc/navigation.h>
#include <algorithm>
#include <stdexcept>

namespace enc::nav::detail {
namespace {
constexpr double rad=3.14159265358979323846/180.;
constexpr double metersPerDegree=6371008.8*rad;
constexpr double maxLeg=100000.; // 米，超过局部投影预算时由用户指定分段。
constexpr double maxTrip=500000.;
constexpr std::size_t maxCandidate=512;

// 任何非成功状态都不带半成品，避免调用者误把已完成的前几段当成完整航线。
RoutePlan failed(PlanStatus status,std::string message)
{
    RoutePlan result;
    result.status=status;
    result.message=std::move(message);
    return result;
}

// 缺图、读图出错与检查执行失败是不同问题，均不能当成空报告放行。
std::optional<RoutePlan> checkFailure(const RiskReport& report)
{
    if (report.cancelled) return failed(PlanStatus::Cancelled,"已取消规划");
    if (!report.error.empty()) return failed(PlanStatus::Error,"海图检查未完成 · "+report.error);
    for (const auto& item:report.items)
        if (item.kind==RiskKind::DataError)
            return failed(PlanStatus::NoData,"图幅读取失败 · "+item.cellId+" "+item.note);
    if (report.cellsRead==0 && report.items.empty())
        return failed(PlanStatus::NoData,"缺少有效海图覆盖，请检查所选海图目录和航点。");
    return {};
}

// 局部展开经度，围绕短弧中点建图。先限定物理范围，再由总格数和最长边反推最小格距。
PlanningGrid window(const Ring& leg,double length,double margin,double requestedStep)
{
    PlanningGrid grid;
    grid.center=simulate(leg,1.,length*1800./1852.).position;
    grid.metersPerLat=metersPerDegree;
    grid.metersPerLon=metersPerDegree*std::cos(grid.center.lat*rad);
    double x=0,y=0;
    for (auto p:leg) {
        x=std::max(x,std::abs(std::remainder(p.lon-grid.center.lon,360.))*grid.metersPerLon);
        y=std::max(y,std::abs(p.lat-grid.center.lat)*grid.metersPerLat);
    }
    const double width=2*(x+margin),height=2*(y+margin);
    grid.step=std::max({requestedStep,std::sqrt(width*height/1180000.),width/2000.,height/2000.});
    grid.width=static_cast<int>(std::ceil(width/grid.step))+1;
    grid.height=static_cast<int>(std::ceil(height/grid.step))+1;
    return grid;
}

// 用整条航线中的身份替代歧义的“本段终点”，不把自动转向点算入指定点。
std::string waypoint(std::size_t index,std::size_t last)
{
    if (!index) return "起点";
    if (index==last) return "终点";
    return "指定途经点 "+std::to_string(index);
}

// 同处有多条记录时，已知危险优先，其次是具体的障碍或通行限制，最后才用资料缺口。
bool depthOrCoverageGap(const RiskItem& item)
{
    return item.kind==RiskKind::NoCoverage || item.kind==RiskKind::NoDepth ||
           (item.kind==RiskKind::ShallowArea && item.level==RiskLevel::Unknown);
}

// 只根据结构化分类选取一条主因。其他问题仍保留在原航线的完整报告中。
void prefer(const RiskItem*& current,const RiskItem& item)
{
    const auto rank=[](const RiskItem& r) {
        if (r.level==RiskLevel::Danger) return 0;
        if (!depthOrCoverageGap(r)) return 1;
        return r.kind==RiskKind::ShallowArea?2:3;
    };
    if (!current || rank(item)<rank(*current)) current=&item;
}

// 指定点不可自动移动。保留图幅、区间和实际航点位置，供界面核对和重选。
RoutePlan blockedPoint(const Ring& required,std::size_t index,const RiskItem& item)
{
    auto result=failed(depthOrCoverageGap(item)?PlanStatus::NoData:PlanStatus::BlockedPoint,
                       "第 "+std::to_string(item.leg+1)+" 段 · "+waypoint(index,required.size()-1)+
                       " · "+(item.title.empty()?item.note:item.title));
    result.blockedWaypoint=index;
    result.conflict=item;
    result.conflict->position=required[index];
    return result;
}

// 仅在原始直连有问题时搜索。近岸端点优先细化，通道中断再扩大绕行范围。
RoutePlan detour(const Catalog& catalog,const Ring& leg,RiskOptions options,const CancelCheck& stop,
                 const PlanProgress& notify,const LoadChart& load,std::size_t index,std::size_t count)
{
    const double length=simulate(leg,1.,0).totalMeters;
    const double radius=options.halfWidth();
    const double margin=std::max({200.,length*.45,radius*5.});
    const double step=std::max(1.,length/420.);
    RoutePlan last;
    bool refine=false;
    for (int pass=0;pass<3;++pass) {
        if (stop()) return failed(PlanStatus::Cancelled,"已取消规划");
        // 第一次取常规窗口；后两次分别细查窄道、扩大绕行范围，绝不缩小用户的检查带。
        const bool fine=pass==1?refine:pass==2 && !refine;
        const double pad=pass==0?margin:fine?std::max(3*radius,margin*.55):margin*3;
        auto grid=window(leg,length,pad,fine?std::max(.5,step*.5):step);
        if (notify) notify(PlanStage::Building,index,count);
        try {
            buildWaterGrid(grid,catalog,options,stop,load);
        } catch (const std::runtime_error& error) {
            if (stop()) return failed(PlanStatus::Cancelled,"已取消规划");
            return failed(PlanStatus::NoData,std::string("水域建图未完成 · ")+error.what());
        }
        if (stop()) return failed(PlanStatus::Cancelled,"已取消规划");
        if (notify) notify(PlanStage::Searching,index,count);
        const auto path=searchGrid(grid,grid.project(leg.front()),grid.project(leg.back()),
                                   radius,stop);
        if (pass==0) refine=path.status==PlanStatus::BlockedPoint || path.status==PlanStatus::NoData;
        if (stop() || path.status==PlanStatus::Cancelled) return failed(PlanStatus::Cancelled,"已取消规划");
        if (path.status!=PlanStatus::Ready) {
            if (pass==0 || fine || path.status==PlanStatus::NoPath) {
                last=failed(path.status,path.message);
                if (path.endpoint) {
                    last.blockedWaypoint=index-1+*path.endpoint;
                    last.message=waypoint(*last.blockedWaypoint,count)+path.message;
                }
            }
            if (pass==1 && refine && path.status!=PlanStatus::NoPath) break;
            continue;
        }
        if (path.points.size()<2 || path.points.size()>maxCandidate)
            return failed(PlanStatus::Limit,"拐点数量超出预算，请增设途经点分段规划。");
        RoutePlan result;
        result.points.push_back(leg.front());
        for (std::size_t i=1;i+1<path.points.size();++i)
            result.points.push_back(grid.unproject(path.points[i]));
        result.points.push_back(leg.back());
        try {
            simulate(result.points,1.,0);
        } catch (const std::invalid_argument&) {
            last=failed(PlanStatus::VerificationFailed,"转向点过近，无法形成有效航段。");
            continue;
        }
        result.status=PlanStatus::Ready;
        return result;
    }
    return last;
}
} // namespace

// 一次读取整条输入，按原始段号定位需要重算的航段；人工点逐个原样写回。
RoutePlan plan(const Catalog& catalog,const Ring& required,RiskOptions options,
               const CancelCheck& cancelled,const PlanProgress& progress,const LoadChart& load)
{
    bool aborted=false;
    const CancelCheck stop=[&] { return aborted || (aborted=cancelled && cancelled()); };
    try {
        if (stop()) return failed(PlanStatus::Cancelled,"已取消规划");
        if (!validOptions(options) || options.corridor<=0)
            return failed(PlanStatus::InvalidInput,"请核对船况参数。自动规划要求单侧距离大于 0 米。");
        if (required.size()>128 || simulate(required,1.,0).totalMeters>maxTrip)
            return failed(PlanStatus::Limit,"本次规划超过 128 个指定点或 500 公里，请拆分航程。");
        if (catalog.cells.empty() || !catalog.errors.empty())
            return failed(PlanStatus::NoData,catalog.errors.empty()?"海图目录为空，请先加载海图。":
                          "海图目录不完整 · "+catalog.errors.front());
        const auto count=required.size()-1;
        for (std::size_t i=1;i<=count;++i) {
            const auto length=simulate({required[i-1],required[i]},1.,0).totalMeters;
            if (length>maxLeg)
                return failed(PlanStatus::Limit,"第 "+std::to_string(i)+" 段超过 100 公里，请增加途经点。");
        }
        if (progress) progress(PlanStage::Checking,0,count);
        auto original=inspect(catalog,required,options,stop,load);
        if (auto error=checkFailure(original)) return *error;
        std::vector<const RiskItem*> blocked(count),atPoint(required.size());
        RoutePlan result;
        for (const auto& item:original.items) {
            if (!item.blocksPlanning) continue;
            ++result.avoidedItems;
            prefer(blocked.at(item.leg),item);
            if (item.touchesStart) prefer(atPoint[item.leg],item);
            if (item.touchesEnd) prefer(atPoint[item.leg+1],item);
        }
        for (std::size_t i=0;i<atPoint.size();++i) {
            if (!atPoint[i]) continue;
            auto failure=blockedPoint(required,i,*atPoint[i]);
            failure.directCheck=std::make_shared<RiskReport>(std::move(original));
            return failure;
        }
        result.points.push_back(required.front());
        result.requiredIndices.push_back(0);
        for (std::size_t i=1;i<=count;++i) {
            if (stop()) return failed(PlanStatus::Cancelled,"已取消规划");
            if (!blocked[i-1]) {
                result.points.push_back(required[i]);
                result.requiredIndices.push_back(result.points.size()-1);
                continue;
            }
            auto path=detour(catalog,{required[i-1],required[i]},options,stop,progress,load,i,count);
            if (path.status!=PlanStatus::Ready) {
                path.message="第 "+std::to_string(i)+" 段 · "+path.message;
                if (path.status==PlanStatus::NoPath) {
                    path.conflict=*blocked[i-1];
                    path.message+="。下方为原直连航段的检查记录";
                }
                if (path.status==PlanStatus::NoPath || path.blockedWaypoint)
                    path.directCheck=std::make_shared<RiskReport>(std::move(original));
                return path;
            }
            result.points.insert(result.points.end(),path.points.begin()+1,path.points.end());
            result.requiredIndices.push_back(result.points.size()-1);
            if (result.points.size()>maxCandidate)
                return failed(PlanStatus::Limit,"转向点过多，请拆分航程。");
        }
        result.lengthMeters=simulate(result.points,1.,0).totalMeters;
        if (result.lengthMeters>maxTrip) return failed(PlanStatus::Limit,"绕行后超过 500 公里，请拆分航程。");

        // 无论是否直达，都复查实际要交给模拟器的整条球面折线，包含每个转角的检查带。
        if (progress) progress(PlanStage::Verifying,count,count);
        auto report=inspect(catalog,result.points,options,stop,load);
        if (stop()) return failed(PlanStatus::Cancelled,"已取消规划");
        if (auto failure=checkFailure(report)) return *failure;
        const RiskItem* conflict=nullptr;
        for (const auto& hit:report.items)
            if (hit.blocksPlanning) prefer(conflict,hit);
        if (conflict) {
            auto failure=failed(PlanStatus::VerificationFailed,"候选第 "+std::to_string(conflict->leg+1)+
                                " 段复查未通过，请调整航点后重试。");
            failure.conflict=*conflict;
            return failure;
        }
        result.verification=std::move(report);
        result.addedPoints=result.points.size()-required.size();
        result.status=PlanStatus::Ready;
        result.message=result.addedPoints?"已生成绕行方案":"指定航点间可直连";
        return result;
    } catch (const std::invalid_argument& error) {
        return failed(PlanStatus::InvalidInput,error.what());
    } catch (const std::exception& error) {
        return failed(PlanStatus::Error,error.what());
    }
}
} // namespace enc::nav::detail

// 每次检查均由 SDK 核对图幅版次和更新链指纹，不复用屏幕缓存或搜索阶段的几何。
enc::nav::RoutePlan enc::nav::planRoute(const Catalog& catalog,const Ring& required,RiskOptions options,
                                        const std::function<bool()>& cancelled,const PlanProgress& progress)
{
    return detail::plan(catalog,required,options,cancelled,progress,[](const Cell& cell,const detail::CancelCheck& stop) {
        return readDayChart(cell,stop);
    });
}
