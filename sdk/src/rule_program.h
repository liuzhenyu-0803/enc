// OpenCPN 5.14.2 StringToRules 与 DoRenderObject 的流式适配，独立于 wxWidgets 和绘制宿主。
#pragma once
#include <string>
#include <string_view>
#include <utility>

namespace enc::s52 {
// 字节名来自原指令流；固定表的少数历史行在分号前缺少闭括号。
struct RuleSlice {
    std::string_view text;
    std::string_view key;
    std::string_view opcode() const { return text.substr(0,2); }
};

// StringToRules 从未识别字节继续寻找操作码，SCANFWRD 以分号或 ASCII US 为界。
template<class Visitor>
bool visitRuleSource(std::string_view source, Visitor visit)
{
    source=source.substr(0,source.find(char(0)));
    bool found=false;
    while (source.size()>=3) {
        const auto op=source.substr(0,2);
        if (op!="AC" && op!="AP" && op!="SY" && op!="LS" && op!="LC" && op!="TX" &&
            op!="TE" && op!="CS" && op!="CA" && op!="MP") {
            source.remove_prefix(1);
            continue;
        }
        const auto params=source.substr(3);
        const auto end=params.find_first_of(";\x1f");
        visit(RuleSlice{source.substr(0,end==source.npos ? source.size() : 3+end),params.substr(0,8)});
        found=true;
        if (end==source.npos) break;
        source.remove_prefix(4+end);
    }
    return found;
}

// 原版在 CS 返回非空规则链后遍历该链至尾；仅在没有规则节点时回到外层下一项。
template<class Resolver>
std::string expandRuleSource(std::string_view source, Resolver resolve)
{
    std::string output;
    bool replaced=false;
    const auto append=[&](RuleSlice instruction) {
        if (!output.empty()) output+=';';
        output+=instruction.text;
    };
    visitRuleSource(source,[&](RuleSlice rule) {
        if (replaced) return;
        if (rule.opcode()!="CS") {
            append(rule);
            return;
        }
        const auto commands=resolve(rule.key);
        replaced=visitRuleSource(commands,append);
    });
    return output;
}
} // namespace enc::s52
