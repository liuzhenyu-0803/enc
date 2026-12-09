// OpenCPN 制图文字的高度和地方名称设置，独立于测深数字的单位。
#pragma once
namespace enc {
struct ChartTextSettings {
    bool heightInFeet = false;
    bool nationalNames = false;
    bool operator==(const ChartTextSettings& other) const {
        return heightInFeet==other.heightInFeet && nationalNames==other.nationalNames;
    }
    bool operator!=(const ChartTextSettings& other) const { return !(*this==other); }
};
} // namespace enc
