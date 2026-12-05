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
    return ok && std::isfinite(value) && value >= 0 ? QString::number(value, 'g', 10) + unit : QString();
}

// 为组合灯质把各组号放到对应特征之后；普通单闪、空括号省略。
QString characteristic(const FeatureInfo& f)
{
    static const char* const abbreviations[] = {
        "",         "F",     "Fl",     "LFl",    "Q",      "VQ",       "UQ",       "Iso",
        "Oc",       "IQ",    "IVQ",    "IUQ",    "Mo",     "F+Fl",     "Fl+LFl",   "Oc+Fl",
        "F+LFl",    "Al Oc", "Al LFl", "Al Fl",  "Al Grp", "2F(vert)", "2F(horz)", "3F(vert)",
        "3F(horz)", "Q+LFl", "VQ+LFl", "UQ+LFl", "Al",     "F+Al Fl"};
    const int code = nav::attribute(f, "LITCHR").toInt();
    if (code <= 0 || code >= int(sizeof(abbreviations) / sizeof(abbreviations[0])))
        return {};
    auto terms = QString::fromLatin1(abbreviations[code]).split('+');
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
    return terms.join('+');
}
}

QString lightDescription(const FeatureInfo& f)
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
    QStringList parts{characteristic(f), colours, number(f, "SIGPER", "s"), number(f, "HEIGHT", "m"),
                      number(f, "VALNMR", "M")};
    const auto from = number(f, "SECTR1", QStringLiteral("°"));
    const auto to = number(f, "SECTR2", QStringLiteral("°"));
    if (!from.isEmpty() && !to.isEmpty())
        parts << from + QStringLiteral("–") + to;
    parts.removeAll(QString());
    return parts.join(' ');
}
}
