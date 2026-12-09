// 对照独立 Windows OpenCPN 生成的 US5BALBA 两档 SENC，包括全部水域的图元和顶点次序。
#include "../sdk/src/senc_area_mesh.h"
#include "../sdk/src/s57_reader.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <unordered_map>

namespace {
using enc::senc::AreaMesh;

// 从交换集自己的空间记录读取边和连接节点；测试输入保留 FSPT 指定的原始起点。
std::unordered_map<int, enc::Ring> readEdges(GDALDataset& dataset)
{
    std::unordered_map<int, enc::GeoPoint> nodes;
    auto* layer = dataset.GetLayerByName("ConnectedNode");
    if (!layer) throw std::runtime_error("测试图缺少连接节点");
    layer->ResetReading();
    while (OGRFeatureUniquePtr f{layer->GetNextFeature()}) {
        auto* p = f->GetGeometryRef()->toPoint();
        nodes.emplace(f->GetFieldAsInteger("RCID"), enc::GeoPoint{p->getX(), p->getY()});
    }
    std::unordered_map<int, enc::Ring> edges;
    layer = dataset.GetLayerByName("Edge");
    if (!layer) throw std::runtime_error("测试图缺少空间边");
    layer->ResetReading();
    while (OGRFeatureUniquePtr f{layer->GetNextFeature()}) {
        auto& points = edges[f->GetFieldAsInteger("RCID")];
        points.push_back(nodes.at(f->GetFieldAsInteger("NAME_RCID_0")));
        if (const auto* g = f->GetGeometryRef()) {
            auto* line = g->toLineString();
            for (int i=0; i<line->getNumPoints(); ++i)
                points.push_back({line->getX(i),line->getY(i)});
        }
        points.push_back(nodes.at(f->GetFieldAsInteger("NAME_RCID_1")));
    }
    return edges;
}

// 以明确的小端格式计算 FNV-1a，便于从独立 SENC 记录直接复算基准。
void append(std::uint64_t& hash, std::uint64_t value, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; ++i) {
        hash = (hash ^ (value & 255)) * UINT64_C(1099511628211);
        value >>= 8;
    }
}

// 图元地理范围量化到 10^-9 度，避免跨平台 exp/atan 的末位差；所有存储顶点逐 bit 验证。
void appendMesh(std::uint64_t& hash, const AreaMesh& mesh)
{
    for (const auto& group : mesh.primitives) {
        append(hash, static_cast<unsigned>(group.type), 1);
        append(hash, group.vertices.size(), 4);
        const auto& b = group.bounds;
        for (double coordinate : {b.west, b.east, b.south, b.north})
            append(hash, static_cast<std::uint64_t>(std::llround(coordinate * 1.e9)), 8);
        for (const auto& vertex : group.vertices) {
            for (const float coordinate : vertex) {
                std::uint32_t bits;
                std::memcpy(&bits, &coordinate, sizeof(bits));
                append(hash, bits, 4);
            }
        }
    }
}

// 原版 SENC 选定的内部共边、外边界及含共线退化三角形的真实图元。
bool checkBoundaryProbes(const std::map<GIntBig, AreaMesh>& records, bool reduced)
{
    struct Probe { int fid; enc::GeoPoint point; int fullGroup, reducedGroup; };
    constexpr Probe probes[]{
        {364, {-76.58135986328125, 39.215370178222656}, 1, 8},
        {364, {-76.58135986328125, 39.21537399291992}, 0, 0},
        {364, {-76.58116912841797, 39.215362548828125}, -1, -1},
        {364, {-76.5811767578125, 39.215362548828125}, 0, 0},
        {379, {-76.57762145996094, 39.21717071533203}, 25, 19},
        {379, {-76.57762145996094, 39.2171745300293}, 25, 19},
        {379, {-76.57762145996094, 39.21717834472656}, 25, 19}
    };
    for (const auto& probe : probes) {
        const auto& mesh = records.at(probe.fid);
        const int expected = reduced ? probe.reducedGroup : probe.fullGroup;
        if (mesh.contains(probe.point) != (expected >= 0)) return false;
        for (size_t i=0; i<mesh.primitives.size(); ++i) {
            const AreaMesh single{mesh.origin, mesh.originNorth, {mesh.primitives[i]}};
            if (single.contains(probe.point) != (static_cast<int>(i) == expected)) {
                std::cerr << "FID " << probe.fid << ", group " << i << ", expected " << expected << '\n';
                return false;
            }
        }
    }
    return true;
}

// 相同的 GDAL 源要素、SENC 原点和建库容差应产生同一组三角扇、条带及独立三角形。
bool checkWaters(GDALDataset& dataset, double tolerance, std::uint64_t expected)
{
    constexpr enc::GeoPoint origin{-76.61250305175781, 39.1875};
    std::map<GIntBig, AreaMesh> records;
    const auto edges = readEdges(dataset);
    for (auto* name : {"DEPARE", "DRGARE"}) {
        auto* layer = dataset.GetLayerByName(name);
        if (!layer) throw std::runtime_error("测试图缺水域图层");
        layer->ResetReading();
        while (OGRFeatureUniquePtr feature{layer->GetNextFeature()}) {
            const auto* geometry = feature->GetGeometryRef();
            if (geometry && wkbFlatten(geometry->getGeometryType()) == wkbPolygon) {
                auto area = enc::senc::assembleArea(*feature, [&](int id) { return edges.at(id); });
                records.emplace(feature->GetFID(), enc::senc::buildAreaMesh(*area, origin, tolerance));
            }
        }
    }
    std::uint64_t hash = UINT64_C(14695981039346656037);
    std::array<unsigned, 3> groups{};
    size_t vertices = 0;
    for (const auto& record : records) {
        append(hash, record.first, 4);
        appendMesh(hash, record.second);
        for (const auto& group : record.second.primitives) {
            ++groups.at(static_cast<unsigned>(group.type) - 4);
            vertices += group.vertices.size();
        }
    }
    std::cout << "LOD meters " << tolerance << ", waters " << records.size() << ", triangles/strips/fans "
              << groups[0] << "/" << groups[1] << "/" << groups[2] << ", vertices " << vertices
              << ", mesh " << std::hex << hash << " (OpenCPN " << expected << ")\n" << std::dec;
    return records.size() == 115 && hash == expected && checkBoundaryProbes(records, tolerance > 0);
}
}

// 两份期望摘要从原版的面积记录头和 TriPrim 原始负载独立提取，不使用 SDK 导出。
int main(int argc, char** argv)
{
    try {
        if (argc != 2) throw std::runtime_error("请提供 US5BALBA.000 及其相邻更新");
        auto dataset = enc::s57::openDataset(argv[1], true, true);
        const bool full = checkWaters(*dataset, 0, UINT64_C(0xb08c48215efb74d5));
        const bool reduced = checkWaters(*dataset, .3046875, UINT64_C(0xfd8afe4c70049b35));
        return full && reduced ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
