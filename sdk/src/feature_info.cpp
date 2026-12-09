// 将 GDAL 的 S-57 属性复制为独立于数据集句柄的要素记录。
#include "feature_reader.h"
#include "s57_reader.h"

#include <algorithm>

namespace enc {

// 海图对象通常只有少数已填写属性，直接遍历即可保留属性字典给定的次序。
std::string_view FeatureInfo::attribute(std::string_view key) const
{
    for (const auto& entry : attributes) {
        if (entry.first == key)
            return entry.second;
    }
    return {};
}

namespace s57 {
namespace {

// S-57 字典的六字符缩写包括 CAT_TS、T_TINT 等潮汐属性以及 $CHARS 等制图属性。
// 返回给用户的属性不包含 GDAL 暴露的拓扑数组、内部记录号等管理字段。
bool isChartAttribute(std::string_view key)
{
    if (key.size() != 6) return false;
    if (key.front() == '$') key.remove_prefix(1);
    return std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

// 枚举列表保留全部原值和次序；OGR 的括号及元素个数不属于海图属性。
std::string attributeText(const OGRFeature& feature, int index)
{
    if (feature.GetFieldDefnRef(index)->GetType() != OFTStringList)
        return feature.GetFieldAsString(index);
    std::string result;
    const auto values = feature.GetFieldAsStringList(index);
    for (int i = 0; values && values[i]; ++i) {
        if (!result.empty())
            result += ',';
        result += values[i];
    }
    return result;
}

} // namespace

// 每个已解码的源要素只登记一次。RCID 取自 S-57 记录，与 GDAL 层内 FID 无关。
int appendFeatureInfo(const OGRFeature& feature, DayChart& chart)
{
    auto& info = chart.objects.emplace_back();
    info.objectClass = feature.GetDefnRef()->GetName();
    info.recordId = feature.GetFieldAsInteger("RCID");
    info.sourceOrder = feature.GetFID();
    // 空间边遍历结束后，仅保留绘制连接段或覆盖边仲裁所需的引用。
    const int primitive = feature.GetFieldAsInteger("PRIM");
    if (primitive == 2 || primitive == 3) {
        int idsCount=0, kindsCount=0, directionsCount=0;
        const auto ids=feature.GetFieldAsIntegerList("NAME_RCID",&idsCount);
        const auto kinds=feature.GetFieldAsIntegerList("NAME_RCNM",&kindsCount);
        const auto directions=feature.GetFieldAsIntegerList("ORNT",&directionsCount);
        if (idsCount==kindsCount && idsCount==directionsCount)
            for (int i=0;i<idsCount;++i)
                if (kinds[i]==130) chart.sencEdgeUses.push_back({ids[i],int(chart.objects.size()-1),primitive,directions[i]==2});
    }
    for (int i = 0; i < feature.GetFieldCount(); ++i) {
        if (!feature.IsFieldSetAndNotNull(i))
            continue;
        const char* key = feature.GetFieldDefnRef(i)->GetNameRef();
        if (!isChartAttribute(key))
            continue;
        auto value = attributeText(feature, i);
        if (!value.empty())
            info.attributes.emplace_back(key, std::move(value));
    }
    info.name = info.attribute("OBJNAM");
    if (info.name.empty())
        info.name = info.attribute("NOBJNM");
    return static_cast<int>(chart.objects.size() - 1);
}

// GDAL 已根据 FSPT 解析单个点的坐标。掩蔽检查使用同一条空间引用。
void appendNavPoint(const OGRFeature& feature, DayChart& chart)
{
    int count = 0;
    const int* masks = feature.GetFieldAsIntegerList("MASK", &count);
    if (count != 1 || !masks)
        throw std::runtime_error("点状航标或灯光的空间引用无效");
    if (*masks == 1)
        return;
    const auto* geometry = feature.GetGeometryRef();
    if (!geometry || geometry->IsEmpty() || wkbFlatten(geometry->getGeometryType()) != wkbPoint)
        throw std::runtime_error("点状航标或灯光缺少点坐标");
    const auto* point = geometry->toPoint();
    chart.navPoints.push_back({checkedPoint(point->getX(), point->getY()),
                               appendFeatureInfo(feature, chart), feature.GetFieldAsInteger("SCAMIN")});
}

} // namespace s57
} // namespace enc
