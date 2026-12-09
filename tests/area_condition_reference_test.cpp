// 用原版 wxString 和上游条件函数独立生成的指令逐行检验无界面 SDK。
#include <enc/area_procedure.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
// TSV 最后一列允许为空，表示上游静默忽略该 CS 或该属性组合无需额外绘制。
bool verify(std::string_view row)
{
    std::array<std::string_view,7> fields;
    for (auto& field:fields) {
        const auto end=row.find('\t');
        field=row.substr(0,end);
        if (&field==&fields.back()) {
            if (end!=row.npos) return false;
        } else {
            if (end==row.npos) return false;
            row.remove_prefix(end+1);
        }
    }
    enc::FeatureInfo feature;
    feature.objectClass=fields[1];
    std::istringstream attrs{std::string(fields[5])};
    for (std::string pair;attrs>>pair;) {
        const auto split=pair.find('=');
        if (split==pair.npos) return false;
        feature.attributes.emplace_back(pair.substr(0,split),pair.substr(split+1));
    }
    enc::DepthDisplaySettings settings;
    settings.symbolizedBoundaries=fields[3]=="1";
    int priority=3;
    const int primitive=std::stoi(std::string(fields[2]));
    const int quality=std::stoi(std::string(fields[4]));
    const auto result=enc::chartAreaProcedure(fields[0],feature,settings,priority,primitive,quality);
    if (!result || *result!=fields[6] || priority!=3) {
        std::cerr<<"returned "<<(result?*result:"<missing>")<<" at priority "<<priority<<'\n';
        return false;
    }
    return true;
}
}

// 证据使用固定源码生成，运行 CTest 时不依赖上游仓库、wxWidgets 或 OpenCPN 安装。
int main()
{
    std::ifstream input(std::filesystem::path(__FILE__).parent_path()/"data/portrayal-reference/area-conditions.tsv");
    std::string row;
    if (!std::getline(input,row) || row.rfind("procedure\tobject\t",0)!=0) return 1;
    unsigned count=0;
    while (std::getline(input,row)) {
        if (!row.empty() && row.back()=='\r') row.pop_back();
        if (!verify(row)) {
            std::cerr<<"reference line "<<count+2<<": "<<row<<'\n';
            return 1;
        }
        ++count;
    }
    std::cout<<"OpenCPN area conditions: "<<count<<" source cases\n";
    return count==936 && input.eof() ? 0 : 1;
}
