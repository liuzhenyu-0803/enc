// 从未加密 S-57 基础文件提取目录元数据和覆盖边界。每次仅打开一个单元。
#include "s57_reader.h"
#include "catalog_index.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace enc {
namespace fs = std::filesystem;
using CancelCheck = std::function<bool()>;

namespace {
std::atomic<std::size_t> openDatasets{0};
}

namespace s57 {

// 在 GDAL 释放完整数据集后更新驻留计数。
void DatasetCloser::operator()(GDALDataset* dataset) const noexcept
{
    GDALClose(dataset);
    openDatasets.fetch_sub(1, std::memory_order_relaxed);
}

// 应用更新时保存打开期间的首个 GDAL 诊断，避免后续更新清空前面的错误。
static void CPL_STDCALL collectDiagnostic(CPLErr severity, CPLErrorNum, const char* message)
{
    auto& diagnostic = *static_cast<std::string*>(CPLGetErrorHandlerUserData());
    if (severity >= CE_Warning && diagnostic.empty())
        diagnostic = message;
}

// 目录和详细读取使用相同的更新应用规则；文件头可独立按原始版次读取。
Dataset openDataset(const std::string& path, bool topology, bool applyUpdates)
{
    static std::once_flag driversRegistered;
    std::call_once(driversRegistered, GDALAllRegister);
    const char* drivers[] = {"S57", nullptr};
    // 以原始点组及属性列表解码，防止宿主的 GDAL 选项拆分测深组或拼接枚举字段。
    const char* options[] = {applyUpdates ? "UPDATES=APPLY" : "UPDATES=IGNORE",
                             "PRESERVE_EMPTY_NUMBERS=OFF", "SPLIT_MULTIPOINT=OFF",
                             "ADD_SOUNDG_DEPTH=OFF", "LIST_AS_STRING=OFF", "RECODE_BY_DSSI=ON",
                             topology ? "RETURN_PRIMITIVES=ON" : "RETURN_PRIMITIVES=OFF",
                             topology ? "RETURN_LINKAGES=ON" : "RETURN_LINKAGES=OFF", nullptr};
    CPLErrorReset();
    std::string diagnostic;
    CPLErrorHandlerPusher capture(collectDiagnostic, &diagnostic);
    Dataset dataset(static_cast<GDALDataset*>(
        GDALOpenEx(path.c_str(), GDAL_OF_VECTOR | GDAL_OF_VERBOSE_ERROR,
                   drivers, options, nullptr)));
    if (dataset)
        openDatasets.fetch_add(1, std::memory_order_relaxed);
    if (!diagnostic.empty())
        throw std::runtime_error("读取 S-57 数据失败：" + diagnostic);
    if (!dataset || CPLGetLastErrorType() >= CE_Failure)
        throw readError("无法打开 S-57 单元");
    return dataset;
}

// 将 GDAL 的线程局部错误附在本次操作的说明之后。
std::runtime_error readError(const std::string& operation)
{
    const char* detail = CPLGetLastErrorMsg();
    if (detail && *detail) {
        return std::runtime_error(operation + "：" + detail);
    }
    return std::runtime_error(operation);
}

// 经纬度异常应让当前单元报错，避免非有限值进入投影和裁剪。
GeoPoint checkedPoint(double lon, double lat)
{
    if (!std::isfinite(lon) || !std::isfinite(lat) || std::abs(lat) > 90.0)
        throw std::runtime_error("海图边界包含无效坐标");
    return {lon, lat};
}

// 按读取顺序保留顶点；不改变跨越日期变更线的经度。
static Ring readRing(const OGRLinearRing* source)
{
    if (!source || source->getNumPoints() < 4 || !source->get_IsClosed()) {
        throw std::runtime_error("面边界环缺失或未闭合");
    }
    Ring ring;
    ring.reserve(source->getNumPoints());
    for (int vertex = 0; vertex < source->getNumPoints(); ++vertex) {
        ring.push_back(checkedPoint(source->getX(vertex), source->getY(vertex)));
    }
    return ring;
}

// 读取单面或多面，并将各内环保留在所属面中。
void appendPolygons(const OGRGeometry* geometry, std::vector<Polygon>& polygons)
{
    if (!geometry || geometry->IsEmpty()) {
        throw std::runtime_error("面要素缺少有效几何");
    }
    const auto type = wkbFlatten(geometry->getGeometryType());
    if (type == wkbMultiPolygon) {
        const auto* multi = geometry->toMultiPolygon();
        for (int index = 0; index < multi->getNumGeometries(); ++index) {
            appendPolygons(multi->getGeometryRef(index), polygons);
        }
        return;
    }
    if (type != wkbPolygon) {
        throw std::runtime_error("要素几何不是面");
    }
    const auto* source = geometry->toPolygon();
    Polygon polygon;
    polygon.outer = readRing(source->getExteriorRing());
    for (int index = 0; index < source->getNumInteriorRings(); ++index) {
        polygon.holes.push_back(readRing(source->getInteriorRing(index)));
    }
    polygons.push_back(std::move(polygon));
}

// 字段必须有明确值，避免把缺失的更新号解释为零。
static std::string_view requiredField(const OGRFeature& feature, const char* name)
{
    const int field = feature.GetFieldIndex(name);
    if (field < 0 || !feature.IsFieldSetAndNotNull(field)) {
        throw std::runtime_error(std::string("缺少字段 ") + name);
    }
    const std::string_view value(feature.GetFieldAsString(field));
    if (value.empty()) {
        throw std::runtime_error(std::string("字段为空 ") + name);
    }
    return value;
}

// S-57 的更新号在 DSID 中以字符串编码，严格解析以免错误显示版本。
int numericField(const OGRFeature& feature, const char* name)
{
    const auto value = requiredField(feature, name);
    int number = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, number);
    if (result.ec != std::errc{} || result.ptr != end || number < 0) {
        throw std::runtime_error(std::string("无效数值 ") + name);
    }
    return number;
}

} // namespace s57

namespace {

// 完整读取一个基础单元的摘要后才发布。离开函数时即释放整个 GDAL 数据集。
std::optional<Cell> readCell(const s57::CellFiles& files, const CancelCheck& cancelled)
{
    auto opened = s57::openCell(files, false);
    auto& cell = opened.cell;
    OGRLayer* coverageLayer = opened.dataset->GetLayerByName("M_COVR");
    if (!coverageLayer)
        throw std::runtime_error("缺少 M_COVR 图层，请检查海图和 GDAL 的 S-57 对象字典");

    while (true) {
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        CPLErrorReset();
        OGRFeatureUniquePtr feature(coverageLayer->GetNextFeature());
        if (CPLGetLastErrorType() >= CE_Failure) {
            throw s57::readError("无法读取 M_COVR 要素");
        }
        if (!feature) {
            break;
        }
        const int category = s57::numericField(*feature, "CATCOV");
        if (category != 1 && category != 2) {
            throw std::runtime_error("M_COVR 包含无法识别的 CATCOV");
        }
        auto& polygons = category == 1 ? cell.coverage : cell.exclusions;
        s57::appendPolygons(feature->GetGeometryRef(), polygons);
    }
    if (cell.coverage.empty()) {
        throw std::runtime_error("海图没有 CATCOV=1 的有效覆盖区域");
    }
    return std::move(cell);
}

} // namespace

// 只统计 SDK 自己成功打开且仍在内存中的数据集。
std::size_t residentDatasetCount() noexcept
{
    return openDatasets.load(std::memory_order_relaxed);
}

// 按文件路径稳定扫描目录，局部读取错误不影响其他单元。
static Catalog scanCatalog(const fs::path& directory, const CancelCheck& cancelled,
                           s57::CatalogIndex* index)
{
    Catalog catalog;
    std::map<fs::path, s57::CellFiles> groups;
    std::vector<fs::path> directories{directory};
    // 独立枚举子目录。一个子目录无法打开时，仍可继续处理同级目录。
    while (!directories.empty()) {
        const auto current = std::move(directories.back());
        directories.pop_back();
        std::error_code error;
        fs::directory_iterator entry(current, error);
        if (error) {
            catalog.errors.push_back(current.u8string() + "：无法打开目录");
            continue;
        }
        for (const fs::directory_iterator end; entry != end; entry.increment(error)) {
            if (cancelled && cancelled()) {
                return {};
            }
            const auto path = entry->path();
            const auto status = entry->symlink_status(error);
            if (error) {
                catalog.errors.push_back(path.u8string() + "：无法读取文件状态");
            } else if (fs::is_directory(status)) {
                directories.push_back(path);
            } else if (fs::is_regular_file(status)) {
                const int number = s57::fileNumber(path);
                if (number >= 0)
                    groups[s57::cellFileKey(path)].emplace(number, path);
            }
        }
        if (error) {
            catalog.errors.push_back(current.u8string() + "：无法继续枚举目录");
        }
    }
    std::set<std::string> identifiers;
    for (const auto& group : groups) {
        const auto& files = group.second;
        const auto& path = files.begin()->second;
        if (cancelled && cancelled()) {
            return {};
        }
        try {
            auto cell = index ? index->take(files, cancelled) : std::nullopt;
            if (cell) {
                ++catalog.reusedCells;
            } else {
                if (cancelled && cancelled())
                    return {};
                ++catalog.rebuiltCells;
                cell = readCell(files, cancelled);
            }
            if (!cell) {
                return {};
            }
            if (!identifiers.insert(cell->id).second) {
                catalog.errors.push_back(path.u8string() + "：重复的单元标识 " + cell->id);
                continue;
            }
            catalog.cells.push_back(std::move(*cell));
        } catch (const std::runtime_error& failure) {
            catalog.errors.push_back(path.u8string() + "：" + failure.what());
        }
    }
    if (cancelled && cancelled())
        return {};
    if (index)
        index->save(catalog, cancelled);
    if (cancelled && cancelled())
        return {};
    return catalog;
}

// 从海图目录完整建立单元摘要，供无需持久化缓存的调用方使用。
Catalog readCatalog(const fs::path& directory, const CancelCheck& cancelled)
{
    return scanCatalog(directory, cancelled, nullptr);
}

// 缓存只用于复用已验证的目录摘要；源文件清单在每次打开时重新枚举。
Catalog readIndexedCatalog(const fs::path& directory, const fs::path& cacheDirectory,
                           const CancelCheck& cancelled)
{
    if (cacheDirectory.empty())
        return readCatalog(directory, cancelled);
    s57::CatalogIndex index(directory, cacheDirectory);
    return scanCatalog(directory, cancelled, &index);
}

} // namespace enc
