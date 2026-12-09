// 共用同一份参考清单读取航海员设置、图幅身份和有限范围内的数值。
#pragma once
#include <enc/catalog.h>
#include <enc/depth_display.h>
#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace enc::reference {
// 参考清单有缺项时终止复放，避免 Qt 的 JSON 默认值产生另一套看似合理的画面。
inline double number(const QJsonObject& object, const char* key, double low, double high)
{
    const auto value = object.value(key);
    const double n = value.toDouble();
    if (!value.isDouble() || !std::isfinite(n) || n < low || n > high)
        throw std::runtime_error(std::string("Invalid numeric field: ") + key);
    return n;
}

// 尺寸、版次和显示类别只接受整数。
inline int integer(const QJsonObject& object, const char* key, int low, int high)
{
    const double n = number(object, key, low, high);
    if (n != std::floor(n)) throw std::runtime_error(std::string("Expected integer: ") + key);
    return static_cast<int>(n);
}

// 所有影响要素显隐的开关都必须从基准读取。
inline bool flag(const QJsonObject& object, const char* key)
{
    if (!object.value(key).isBool()) throw std::runtime_error(std::string("Expected boolean: ") + key);
    return object.value(key).toBool();
}

// 显式应用航海员设置与文字组。
inline enc::DepthDisplaySettings displaySettings(const QJsonObject& display)
{
    enc::DepthDisplaySettings s;
    s.safetyDepth = number(display, "safetyDepth", 0, 20000);
    s.safetyContour = number(display, "safetyContour", 0, 20000);
    s.displayCategory = integer(display, "displayCategory", 0, 2);
    s.showSoundings = flag(display, "showSoundings");
    s.symbolizedBoundaries = flag(display, "symbolizedBoundaries");
    s.simplifiedPoints = flag(display, "simplifiedPoints");
    s.showQuality = flag(display, "showQuality");
    // 早期清单在原版运行配置中已固定 bShowMeta=0。
    s.showMeta = display.contains("showMeta") && flag(display, "showMeta");
    s.showAtonText = flag(display, "showAtonText");
    s.showLightDescriptions = flag(display, "showLightDescriptions");
    s.showAnchorInfo = flag(display, "showAnchorInfo");
    if (!display.value("textGroups").isArray()) throw std::runtime_error("Expected textGroups array");
    s.textGroups.clear();
    for (const auto& value : display.value("textGroups").toArray()) {
        if (!value.isDouble() || value.toInt(-2) < -1) throw std::runtime_error("Invalid text group");
        s.textGroups.insert(value.toInt());
    }
    return s;
}

// 校验更新链与图幅身份，避免把另一版图幅的差异归入绘制误差。
inline enc::Cell referenceCell(const QJsonObject& cell, const QString& directory)
{
    const auto catalog = enc::readCatalog(std::filesystem::u8path(directory.toUtf8().constData()));
    const auto id = cell.value("id").toString().toStdString();
    const int edition = integer(cell, "edition", 1, 65535);
    const int update = integer(cell, "update", 0, 999);
    const auto match = std::find_if(catalog.cells.begin(), catalog.cells.end(), [&](const auto& c) {
        return c.id == id && c.edition == edition && c.update == update;
    });
    if (match == catalog.cells.end()) throw std::runtime_error("ENC identity, edition or update mismatch: " + id);
    return *match;
}

} // namespace enc::reference
