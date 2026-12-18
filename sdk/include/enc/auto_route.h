// 离线候选航线。用户指定的点必须依次经过，不自动调整船况或移动端点。
#pragma once
#include "enc/route_check.h"

namespace enc::nav {
// 停止原因区分资料、输入、搜索预算、复查失败与用户取消。
enum class PlanStatus { Ready, InvalidInput, NoData, BlockedPoint, NoPath, Limit, VerificationFailed, Cancelled, Error };
enum class PlanStage { Checking, Building, Searching, Verifying };

// 只有 Ready 含可预览的候选点及复查结果，距离单位米。
struct RoutePlan {
    PlanStatus status = PlanStatus::Error;
    Ring points;
    std::vector<std::size_t> requiredIndices; // 用户指定点在候选中的下标，重算时只锁定这些点。
    RiskReport verification;
    double lengthMeters = 0;
    std::size_t addedPoints = 0;
    std::size_t avoidedItems = 0;
    std::string message;
    // 失败时定位原始指定点序列，序号从零起算。仅有网格推断时不虚构海图记录。
    std::optional<std::size_t> blockedWaypoint;
    std::optional<RiskItem> conflict;
    // 指定点或搜索受阻时可附完整的指定点直连报告。含旧自动点的原稿须另查。
    std::shared_ptr<const RiskReport> directCheck;
};
using PlanProgress = std::function<void(PlanStage,std::size_t,std::size_t)>;

// 每个航段先直连检查，必要时建图搜索。完成后再对整条候选按原始图幅做几何复查。
RoutePlan planRoute(const Catalog& catalog, const Ring& required, RiskOptions options,
                    const std::function<bool()>& cancelled = {}, const PlanProgress& progress = {});
} // namespace enc::nav
