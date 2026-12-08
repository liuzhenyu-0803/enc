// 固定版 OpenCPN 的五张查找表。所有后端用同一组只读规则决定类别、优先级和指令。
#pragma once
#include <enc/feature_info.h>
#include <array>
#include <filesystem>
#include <map>

namespace enc {
enum class LookupTable { Simplified, Paper, Lines, Plain, Symbolized };
struct LookupRule {
    int rcid=0,priority=0,category=2;
    std::string instruction;
};

// 加载 chartsymbols.xml 后可以并发查询。返回的规则地址在本实例的生命期内稳定。
class LookupRules {
public:
    explicit LookupRules(const std::filesystem::path& xmlPath);
    const LookupRule* find(const FeatureInfo&,LookupTable,bool fallback=true) const;
    const std::vector<LookupRule>& records() const { return records_; }
private:
    struct Row {
        std::size_t index;
        int sequence;
        std::vector<std::pair<std::string,std::string>> predicates;
    };
    std::array<std::map<std::string,std::vector<Row>,std::less<>>,5> tables_;
    std::vector<LookupRule> records_;
};
}
