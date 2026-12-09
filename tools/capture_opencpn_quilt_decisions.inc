// SPDX-License-Identifier: GPL-2.0-or-later
// 临时编入原版 Quilt::Compose，在关键节点记录已有状态。不参与任何选图判断。
#include <filesystem>
#include <fstream>
#include <iomanip>

// 采用稳定的单元名代替随临时图表目录变化的数据库索引。
static void TraceEncDecision(const char* stage, const ViewPort& vp, int reference, int scale, int lost,
                             const ArrayOfSortedQuiltCandidates* candidates, const std::vector<int>& extended,
                             int remaining_empty, int tested) {
    const auto* folder = _wgetenv(L"ENC_QUILT_OBSERVER");
    if (!folder) return;
    const auto name = [](int index) {
        if (index < 0 || index >= ChartData->GetChartTableEntries()) return std::string("none");
        return std::string(wxFileName(ChartData->GetChartTableEntry(index).GetFullPath()).GetName().utf8_str());
    };
    std::ofstream out(std::filesystem::path(folder)/"decisions", std::ios::app);
    out << std::setprecision(17) << stage << " " << vp.clat << " " << vp.clon << " " << vp.view_scale_ppm
        << " " << name(reference) << " " << scale << " " << name(lost) << " " << remaining_empty
        << " " << name(tested) << " ";
    if (extended.empty()) out << "-";
    for (size_t i=0; i<extended.size(); ++i) {
        if (i) out << ",";
        out << name(extended[i]);
    }
    for (size_t i=0; i<candidates->GetCount(); ++i) {
        const auto* chart = candidates->Item(i);
        out << " " << name(chart->dbIndex) << "," << chart->ChartScale << ","
            << chart->b_include << "," << chart->b_eclipsed;
    }
    out << "\n";
}
