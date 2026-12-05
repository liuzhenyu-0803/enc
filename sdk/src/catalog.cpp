// 从未加密 S-57 基础文件提取目录元数据和覆盖边界。每次仅打开一个单元。
#include "enc/catalog.h"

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

#include <gdal_priv.h>
#include <ogrsf_frmts.h>

namespace enc {
namespace {

namespace fs = std::filesystem;
using CancelCheck = std::function<bool()>;
std::atomic<std::size_t> openDatasets{0};

// 在 GDAL 释放完整数据集后更新供 UI 和验收读取的驻留计数。
struct DatasetCloser {
    // unique_ptr 同时负责正常返回、异常和取消时的资源回收。
    void operator()(GDALDataset* dataset) const noexcept
    {
        GDALClose(dataset);
        openDatasets.fetch_sub(1, std::memory_order_relaxed);
    }
};

// 将 GDAL 的线程局部错误附在本次操作的说明之后。
std::runtime_error readError(const std::string& operation)
{
    const char* detail = CPLGetLastErrorMsg();
    if (detail && *detail) {
        return std::runtime_error(operation + "：" + detail);
    }
    return std::runtime_error(operation);
}

// 字段必须有明确值，避免把缺失的更新号解释为零。
std::string_view requiredField(const OGRFeature& feature, const char* name)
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

// 按读取顺序保留顶点；不改变跨越日期变更线的经度。
Ring readRing(const OGRLinearRing* source)
{
    if (!source || source->getNumPoints() < 4 || !source->get_IsClosed()) {
        throw std::runtime_error("M_COVR 边界环缺失或未闭合");
    }
    Ring ring;
    ring.reserve(source->getNumPoints());
    for (int vertex = 0; vertex < source->getNumPoints(); ++vertex) {
        const GeoPoint point{source->getX(vertex), source->getY(vertex)};
        if (!std::isfinite(point.lon) || !std::isfinite(point.lat) ||
            std::abs(point.lat) > 90.0) {
            throw std::runtime_error("M_COVR 边界包含无效坐标");
        }
        ring.push_back(point);
    }
    return ring;
}

// 读取单面或多面，并将各内环保留在所属面中。
void appendPolygons(const OGRGeometry* geometry, std::vector<Polygon>& polygons)
{
    if (!geometry || geometry->IsEmpty()) {
        throw std::runtime_error("M_COVR 缺少有效几何");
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
        throw std::runtime_error("M_COVR 几何不是面");
    }
    const auto* source = geometry->toPolygon();
    Polygon polygon;
    polygon.outer = readRing(source->getExteriorRing());
    for (int index = 0; index < source->getNumInteriorRings(); ++index) {
        polygon.holes.push_back(readRing(source->getInteriorRing(index)));
    }
    polygons.push_back(std::move(polygon));
}

// 完整读取一个基础单元的摘要后才发布。离开函数时即释放整个 GDAL 数据集。
std::optional<Cell> readCell(const fs::path& file, const CancelCheck& cancelled)
{
    const char* drivers[] = {"S57", nullptr};
    const char* options[] = {"UPDATES=APPLY", nullptr};
    CPLErrorReset();
    std::unique_ptr<GDALDataset, DatasetCloser> dataset(static_cast<GDALDataset*>(
        GDALOpenEx(file.u8string().c_str(), GDAL_OF_VECTOR | GDAL_OF_VERBOSE_ERROR,
                   drivers, options, nullptr)));
    if (dataset) {
        openDatasets.fetch_add(1, std::memory_order_relaxed);
    }
    if (!dataset || CPLGetLastErrorType() >= CE_Failure) {
        throw readError("无法打开 S-57 单元");
    }
    OGRLayer* metadata = dataset->GetLayerByName("DSID");
    OGRLayer* coverageLayer = dataset->GetLayerByName("M_COVR");
    if (!metadata || !coverageLayer) {
        throw std::runtime_error("缺少 DSID 或 M_COVR 图层，请检查海图和 GDAL 的 S-57 对象字典");
    }
    OGRFeatureUniquePtr header(metadata->GetNextFeature());
    if (!header) {
        throw readError("无法读取 DSID 元数据");
    }

    Cell cell;
    const std::string datasetName(requiredField(*header, "DSID_DSNM"));
    cell.id = fs::u8path(datasetName).stem().u8string();
    cell.scale = numericField(*header, "DSPM_CSCL");
    // GDAL 在内存中应用更新后，将实际更新号写入 DSID_UPDN。
    cell.update = numericField(*header, "DSID_UPDN");
    if (cell.id.empty() || cell.scale == 0) {
        throw std::runtime_error("单元标识或编图比例尺无效");
    }

    while (true) {
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        CPLErrorReset();
        OGRFeatureUniquePtr feature(coverageLayer->GetNextFeature());
        if (CPLGetLastErrorType() >= CE_Failure) {
            throw readError("无法读取 M_COVR 要素");
        }
        if (!feature) {
            break;
        }
        const int category = numericField(*feature, "CATCOV");
        if (category != 1 && category != 2) {
            throw std::runtime_error("M_COVR 包含无法识别的 CATCOV");
        }
        auto& polygons = category == 1 ? cell.coverage : cell.exclusions;
        appendPolygons(feature->GetGeometryRef(), polygons);
    }
    if (cell.coverage.empty()) {
        throw std::runtime_error("海图没有 CATCOV=1 的有效覆盖区域");
    }
    return cell;
}

} // namespace

// 只统计 SDK 自己成功打开且仍在内存中的数据集。
std::size_t residentDatasetCount() noexcept
{
    return openDatasets.load(std::memory_order_relaxed);
}

// 按文件路径稳定扫描目录，局部读取错误不影响其他单元。
Catalog readCatalog(const fs::path& directory, const CancelCheck& cancelled)
{
    static std::once_flag driversRegistered;
    std::call_once(driversRegistered, GDALAllRegister);

    Catalog catalog;
    std::vector<fs::path> files;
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
            } else if (fs::is_regular_file(status) && path.extension() == ".000") {
                files.push_back(path);
            }
        }
        if (error) {
            catalog.errors.push_back(current.u8string() + "：无法继续枚举目录");
        }
    }
    std::sort(files.begin(), files.end());
    std::set<std::string> identifiers;
    for (const auto& path : files) {
        if (cancelled && cancelled()) {
            return {};
        }
        try {
            auto cell = readCell(path, cancelled);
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
    return catalog;
}

} // namespace enc
