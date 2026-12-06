// 供各绘图后端使用的 S-52 色名和简单线型。
#pragma once

namespace enc {

// 名称沿用显示库。即使日间 RGB 相同，各条绘制指令仍保留自己的色名。
enum class ChartColor {
    NODTA, CHBLK, CHGRD, CHRED, CHGRN, CHYLW, CHMGD, CHMGF, CHBRN, CHWHT, OUTLW,
    LITRD, LITGN, LITYW, LANDA, LANDF, CSTLN, SNDG1, SNDG2, DEPSC, DEPCN,
    DEPDW, DEPMD, DEPMS, DEPVS, DEPIT, UIBCK, UIBDR, UINFD, UINFO, UINFB, ISDNG, Count
};

// 虚线和点线的节距由具体对象的绘制规则指定。
enum class StrokePattern { Solid, Dashes, Dots };

} // namespace enc
