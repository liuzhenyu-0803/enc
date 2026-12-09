// 固定版 OpenCPN 的要素显隐和日期条件。无图形系统依赖。
#pragma once

#include <set>
#include <cstdint>
#include <string>
#include <string_view>

namespace enc {
struct DepthDisplaySettings;
struct FeatureInfo;

struct FeatureVisibilityOptions {
    bool useScamin = true;
    bool useSuperScamin = false;
    int zoomModifier = 0;
    bool showLights = true; // 对应 ChartCanvas 的灯光图形及灯质总开关。
    int date = 0; // YYYYMMDD，按指定日期的本地中午评估。0 使用宿主当前时间。
    std::set<std::string, std::less<>> marinerClasses;
    int effectiveDate() const;
    std::int64_t effectiveDateKey() const;
    bool operator==(const FeatureVisibilityOptions& other) const;
    bool operator!=(const FeatureVisibilityOptions& other) const { return !(*this == other); }
};

// 日期解析一次，过滤遵循本地午夜和上游的 24 小时结束边界。
struct FeaturePeriod {
    int start = 0, end = 0;
    static FeaturePeriod from(const FeatureInfo&);
    bool allows(const FeatureVisibilityOptions&) const;
};

// 不可见时返回 0。放宽 SCAMIN 时返回 OpenCPN 画符号采用的比例。
double featureScale(const DepthDisplaySettings&, std::string_view objectClass, int lookupCategory,
                    int lookupPriority, int effectiveCategory, int scamin, double denominator,
                    int compilationScale, bool firstAreaColor = false);
} // namespace enc
