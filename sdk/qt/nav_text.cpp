// 按 S-57 枚举值解析灯质，缩写用于日间图标注及宿主的对象详情。
#include <enc/qt/nav_text.h>
#include "nav_parts.h"

#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace enc::qt {
namespace {
// 仅在源记录含有有效非负数时附加单位。
QString number(const FeatureInfo& f, const char* key, const QString& unit)
{
    bool ok = false;
    const double value = nav::attribute(f, key).toDouble(&ok);
    if (!ok || !std::isfinite(value) || value < 0) return {};
    const auto rounded = QString::number(value, 'f', 1);
    return (rounded.endsWith(".0") ? rounded.chopped(2) : rounded) + unit;
}

// 为组合灯质把各组号放到对应特征之后；普通单闪、空括号省略。
QString characteristic(const FeatureInfo& f, bool chartStyle)
{
    static const char* const abbreviations[] = {
        "",         "F",     "Fl",     "LFl",    "Q",      "VQ",       "UQ",       "Iso",
        "Oc",       "IQ",    "IVQ",    "IUQ",    "Mo",     "F+Fl",     "Fl+LFl",   "Oc+Fl",
        "F+LFl",    "Al Oc", "Al LFl", "Al Fl",  "Al Grp", "2F(vert)", "2F(horz)", "3F(vert)",
        "3F(horz)", "Q+LFl", "VQ+LFl", "UQ+LFl", "Al",     "F+Al Fl"};
    const int code = nav::attribute(f, "LITCHR").toInt();
    if (code <= 0 || code >= int(sizeof(abbreviations) / sizeof(abbreviations[0])))
        return {};
    QString abbreviation = QString::fromLatin1(abbreviations[code]);
    QString join = QStringLiteral("+");
    if (chartStyle) {
        if (code == 13 || code == 15 || code == 16) join.clear();
        if (code >= 17 && code <= 19) abbreviation.remove(' ');
        if (code == 20) abbreviation = QStringLiteral("Al");
        if (code == 29) { abbreviation = QStringLiteral("AlF+Fl"); join = QStringLiteral(" "); }
    }
    auto terms = abbreviation.split('+');
    const auto groups = nav::attribute(f, "SIGGRP");
    static const QRegularExpression grouped(QStringLiteral("\\(([^()]*)\\)"));
    auto matches = grouped.globalMatch(groups);
    int term = 0;
    while (matches.hasNext()) {
        const auto group = matches.next().captured(1);
        if (group != "1" && !group.isEmpty())
            terms[std::min(term, terms.size() - 1)] += '(' + group + ')';
        ++term;
    }
    if (!term && !groups.isEmpty() && groups != "1")
        terms.last() += '(' + groups + ')';
    return terms.join(join);
}
}

// 编排 §10.6.3 灯质，并按使用位置决定是否追加从海上观测的扇区范围。
static QString composeLightText(const FeatureInfo& f, bool details)
{
    if (f.objectClass != "LIGHTS")
        return {};
    static const char* const colourNames[] = {"",   "W",  "Bk", "R",  "G",  "Bu", "Y",
                                              "Gy", "Br", "Am", "Vi", "Or", "Mg", "Pk"};
    QString colours;
    for (const auto& str : nav::attribute(f, "COLOUR").split(',', Qt::SkipEmptyParts)) {
        const int c = str.toInt();
        if (c > 0 && c < int(sizeof(colourNames) / sizeof(colourNames[0])))
            colours += QString::fromLatin1(colourNames[c]);
    }
    QStringList parts;
    const auto categories = nav::attribute(f,"CATLIT").split(',');
    if (categories.contains("1")) parts << "Dir";
    if (categories.contains("5")) parts << "Aero";
    if (categories.contains("7")) parts << "Fog Det Lt";
    parts << characteristic(f,!details) << colours;
    const auto period = number(f,"SIGPER","s"), height = number(f,"HEIGHT","m"), range = number(f,"VALNMR","M");
    if (details) parts << period << height << range;
    else parts << period + height + range;
    const auto statuses = nav::attribute(f,"STATUS").split(',');
    static constexpr std::pair<const char*,const char*> labels[] = {
        {"2","occas"},{"7","temp"},{"8","priv"},{"11","exting"},{"17","U"}};
    for (const auto& entry : labels)
        if (statuses.contains(entry.first)) parts << entry.second;
    const auto from = number(f, "SECTR1", QStringLiteral("°"));
    const auto to = number(f, "SECTR2", QStringLiteral("°"));
    if (details && !from.isEmpty() && !to.isEmpty())
        parts << from + QStringLiteral("–") + to;
    if (!details && (categories.contains("1") || categories.contains("16")) && from.isEmpty() && to.isEmpty()) {
        bool ok = false;
        const double orientation = nav::attribute(f,"ORIENT").toDouble(&ok);
        if (ok && std::isfinite(orientation) && orientation >= 0 && orientation <= 360)
            parts << QStringLiteral("%1 deg").arg(qRound(orientation),3,10,QLatin1Char('0'));
    }
    parts.removeAll(QString());
    return parts.join(' ');
}

QString lightDescription(const FeatureInfo& object)
{
    return composeLightText(object,true);
}

QString nav::lightChartText(const FeatureInfo& object)
{
    return composeLightText(object,false);
}
}
