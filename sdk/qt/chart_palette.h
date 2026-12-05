// Qt 绘图时依照当前显示模式查找显示库颜色。
#pragma once

#include <enc/color_scheme.h>
#include <QColor>
#include <iterator>

namespace enc::qt {

// 名称沿用显示库。即使日间 RGB 相同，各条绘制指令仍保留自己的色名。
enum class ChartColor {
    NODTA, CHBLK, CHGRD, CHRED, CHGRN, CHYLW, CHMGD, CHMGF, CHBRN, CHWHT, OUTLW,
    LITRD, LITGN, LITYW, LANDA, LANDF, CSTLN, SNDG1, SNDG2, DEPSC, DEPCN,
    DEPDW, DEPMD, DEPMS, DEPVS, DEPIT, UIBCK, UIBDR, UINFD, UINFO, UINFB, ISDNG, Count
};

// 每行是一个色名在 DAY_BRIGHT、DUSK、NIGHT 的 RGB，来自 OpenCPN 5.14.2 的 chartsymbols.xml。
inline QColor chartColor(ColorScheme scheme, ChartColor token)
{
    static constexpr QRgb colors[][3] = {
        {qRgb(163, 180, 183), qRgb( 41,  46,  46), qRgb(  7,   7,   7)}, // NODTA
        {qRgb(  7,   7,   7), qRgb( 54,  60,  61), qRgb( 31,  34,  35)}, // CHBLK
        {qRgb(125, 137, 140), qRgb( 54,  60,  61), qRgb( 31,  34,  35)}, // CHGRD
        {qRgb(241,  84, 105), qRgb( 80,  28,  35), qRgb( 59,  17,  10)}, // CHRED
        {qRgb(104, 228,  86), qRgb( 35,  76,  29), qRgb( 22,  34,   7)}, // CHGRN
        {qRgb(244, 218,  72), qRgb( 81,  73,  24), qRgb( 41,  33,  10)}, // CHYLW
        {qRgb(197,  69, 195), qRgb( 74,  58,  81), qRgb( 52,  18,  52)}, // CHMGD
        {qRgb(211, 166, 233), qRgb( 58,  20,  57), qRgb( 52,  18,  52)}, // CHMGF
        {qRgb(177, 145,  57), qRgb( 54,  44,  17), qRgb( 15,  13,   5)}, // CHBRN
        {qRgb(212, 234, 238), qRgb( 71,  78,  79), qRgb( 37,  41,  41)}, // CHWHT
        {qRgb(  7,   7,   7), qRgb(  7,   7,   7), qRgb(  7,   7,   7)}, // OUTLW
        {qRgb(241,  84, 105), qRgb( 80,  28,  35), qRgb( 59,  17,  10)}, // LITRD
        {qRgb(104, 228,  86), qRgb( 35,  76,  29), qRgb( 22,  34,   7)}, // LITGN
        {qRgb(244, 218,  72), qRgb( 81,  73,  24), qRgb( 41,  33,  10)}, // LITYW
        {qRgb(201, 185, 122), qRgb( 44,  41,  27), qRgb( 13,  10,   8)}, // LANDA
        {qRgb(139, 102,  31), qRgb( 76,  56,  17), qRgb( 23,  17,   5)}, // LANDF
        {qRgb( 82,  90,  92), qRgb( 54,  60,  61), qRgb( 37,  41,  41)}, // CSTLN
        {qRgb(125, 137, 140), qRgb( 41,  46,  46), qRgb( 31,  34,  35)}, // SNDG1
        {qRgb(  7,   7,   7), qRgb( 71,  78,  79), qRgb( 43,  48,  48)}, // SNDG2
        {qRgb( 82,  90,  92), qRgb( 54,  60,  61), qRgb( 37,  41,  41)}, // DEPSC
        {qRgb(125, 137, 140), qRgb( 41,  46,  46), qRgb( 31,  34,  35)}, // DEPCN
        {qRgb(212, 234, 238), qRgb(  7,   7,   7), qRgb(  7,   7,   7)}, // DEPDW
        {qRgb(186, 213, 225), qRgb( 12,  14,  15), qRgb(  7,   7,   7)}, // DEPMD
        {qRgb(152, 197, 242), qRgb( 21,  27,  33), qRgb(  3,   4,  19)}, // DEPMS
        {qRgb(115, 182, 239), qRgb( 22,  35,  47), qRgb(  3,   4,  19)}, // DEPVS
        {qRgb(131, 178, 149), qRgb( 21,  37,  31), qRgb(  8,  11,   9)}, // DEPIT
        {qRgb(212, 234, 238), qRgb(  7,   7,   7), qRgb(  7,   7,   7)}, // UIBCK
        {qRgb(125, 137, 140), qRgb( 54,  60,  61), qRgb( 31,  34,  35)}, // UIBDR
        {qRgb(  7,   7,   7), qRgb( 71,  78,  79), qRgb( 43,  48,  48)}, // UINFD
        {qRgb(235, 125,  54), qRgb( 75,  38,  19), qRgb( 52,  28,  12)}, // UINFO
        {qRgb( 58, 120, 240), qRgb( 19,  40,  80), qRgb( 21,  29,  69)}, // UINFB
        {qRgb(197,  69, 195), qRgb( 74,  58,  81), qRgb( 52,  18,  52)}, // ISDNG
    };
    static_assert(std::size(colors) == static_cast<unsigned>(ChartColor::Count));
    const auto column = static_cast<unsigned>(scheme);
    return QColor::fromRgb(colors[static_cast<unsigned>(token)][column < 3 ? column : 0]);
}

} // namespace enc::qt
