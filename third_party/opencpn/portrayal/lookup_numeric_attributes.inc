// 来自固定版 chartsymbols.xml 谓词与 s57attributes.csv 的交集；E、I 解码成整数，F 解码成实数。
constexpr std::string_view integerAttributes[]{
    "BCNSHP", "BOYSHP", "CATCAM", "CATCBL", "CATCOA", "CATCON",
    "CATDAM", "CATDIS", "CATFIF", "CATFRY", "CATGAT", "CATLAM",
    "CATMOR", "CATNAV", "CATOBS", "CATPRA", "CATRAS", "CATSIL",
    "CATSLC", "CATSLO", "CATTRK", "CATWRK", "CATZOC", "CAT_TS",
    "CONDTN", "CONRAD", "CONVIS", "MARSYS", "TOPSHP", "TRAFIC",
    "WATLEV", "catbnk", "catdis", "catlam", "catnmk", "catwwm",
    "fnctnm", "hunits",
};
constexpr std::string_view realAttributes[]{
    "BURDEP", "CURVEL", "DRVAL1", "DRVAL2", "ORIENT", "VALSOU",
    "VERCLR", "VERCSA", "wtwdis",
};
