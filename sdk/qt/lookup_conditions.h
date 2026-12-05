// 顶标的同位平台判断由上层传入，NEWOBJ 编码仅作为有界图形指令解释。
#pragma once
#include <QString>
#include <optional>

namespace enc { struct FeatureInfo; }
namespace enc::qt {
// 返回 nullopt 供其他条件过程继续处理；已识别的空结果会抑制该过程自身的绘制。
std::optional<QString> lookupCondition(const QString& procedure, const FeatureInfo& feature,
                                       bool floatingPlatform, int primitive);
}
