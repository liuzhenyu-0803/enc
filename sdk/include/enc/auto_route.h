// 离线候选航线。用户指定的点必须依次经过，不自动调整船况或移动端点。
#pragma once
#include "enc/route_check.h"
#include <cmath>

namespace enc::nav {
// 停止原因区分资料、输入、搜索预算、复查失败与用户取消。
enum class PlanStatus { Ready, InvalidInput, NoData, BlockedPoint, NoPath, Limit, VerificationFailed, Cancelled, Error,
                        NeedsReview };
enum class PlanStage { Checking, Building, Searching, Verifying };

// 默认要求水深可核实。仅模拟可显式允许跨阈值的水深区间，缺图和未测区始终阻断。
enum class DepthPolicy { RequireVerified, AllowUncertain };

// 第二轮只尝试删除自动转向点。偏好长度以米计，0 关闭；代价增幅相对原始格网轨迹。
struct ShortLegOptions {
    double preferredMeters = 460.;
    double maxExtraCost = .25;

    // 允许收紧代价上限，不允许突破 25% 或使用无效的长度。
    bool valid() const {
        return std::isfinite(preferredMeters) && preferredMeters>=0 &&
               maxExtraCost>=0 && maxExtraCost<=.25;
    }
};

// Ready 和 NeedsReview 含候选点及复查结果，距离单位米。后者保留待核实的阻断记录。
struct RoutePlan {
    PlanStatus status = PlanStatus::Error;
    Ring points;
    std::vector<std::size_t> requiredIndices; // 用户指定点在候选中的下标，重算时只锁定这些点。
    RiskReport verification;
    double lengthMeters = 0;
    std::size_t addedPoints = 0;
    std::size_t avoidedItems = 0; // 原直连阻断记录数，不能据此推断候选已消除全部风险。
    std::string message;
    // 失败时定位原始指定点序列，序号从零起算。仅有网格推断时不虚构海图记录。
    std::optional<std::size_t> blockedWaypoint;
    std::optional<RiskItem> conflict;
    // 指定点或搜索受阻时可附完整的指定点直连报告。含旧自动点的原稿须另查。
    std::shared_ptr<const RiskReport> directCheck;
    // 两类结果均可预览，调用者仍需区分待核实状态。
    bool hasCandidate() const { return status==PlanStatus::Ready || status==PlanStatus::NeedsReview; }
};
using PlanProgress = std::function<void(PlanStage,std::size_t,std::size_t)>;

// 每个航段先直连检查，必要时建图搜索。完成后再对整条候选按原始图幅做几何复查。
RoutePlan planRoute(const Catalog& catalog, const Ring& required, RiskOptions options,
                    const std::function<bool()>& cancelled = {}, const PlanProgress& progress = {},
                    DepthPolicy depthPolicy = DepthPolicy::RequireVerified, ShortLegOptions shortLegs = {});
} // namespace enc::nav
