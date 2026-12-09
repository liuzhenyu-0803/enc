// OpenCPN 固定版 s57attributes.csv 中的 SENC 数值字段，文本值按 S57Obj::GetAttrValueAsString 格式化。
constexpr std::string_view textIntegerKeys[] = {
    "$JUSTH", "$JUSTV", "$SPACE", "$TINTS", "BCNSHP", "BOYSHP", "BUISHP", "CATBUA", "CATCAM",
    "CATCAN", "CATCBL", "CATCHP", "CATCOA", "CATCON", "CATCOV", "CATCRN", "CATCTR", "CATDAM",
    "CATDIS", "CATDOC", "CATFIF", "CATFNC", "CATFOG", "CATFOR", "CATFRY", "CATGAT", "CATICE",
    "CATINB", "CATLAM", "CATMFA", "CATMOR", "CATNAV", "CATOBS", "CATOLB", "CATPIL", "CATPLE",
    "CATPRA", "CATPYL", "CATQUA", "CATRAS", "CATROD", "CATRTB", "CATRUN", "CATSEA", "CATSIL",
    "CATSLC", "CATSLO", "CATTRK", "CATTSS", "CATWAT", "CATWED", "CATWRK", "CATZOC", "CAT_TS",
    "CONDTN", "CONRAD", "CONVIS", "CSCALE", "DUNITS", "EXCLIT", "EXPSOU", "HORDAT", "HUNITS",
    "JRSDTN", "LITCHR", "MARSYS", "MLTYLT", "PUNITS", "QUAPOS", "SCAMAX", "SCAMIN", "SCVAL1",
    "SCVAL2", "SDISMN", "SDISMX", "SIGFRQ", "SIGGEN", "TOPSHP", "TRAFIC", "T_ACWL", "T_MTOD",
    "T_TINT", "VERDAT", "WATLEV", "bunves", "catbnk", "catcbl", "catdis", "catexs", "catfry",
    "catgeo", "catlam", "catnmk", "catslc", "cattab", "catwwm", "clsdng", "fnctnm", "hunits",
    "lg_wdu", "marsys", "reflev", "shptyp", "useshp", "verdat", "watlev",
};
constexpr std::string_view textRealKeys[] = {
    "$CSIZE", "$SCALE", "BURDEP", "CURVEL", "DRVAL1", "DRVAL2", "ELEVAT", "ESTRNG", "HEIGHT",
    "HORACC", "HORCLR", "HORLEN", "HORWID", "ICEFAC", "LIFCAP", "ORIENT", "POSACC", "RADIUS",
    "SECTR1", "SECTR2", "SIGPER", "SOUACC", "VALACM", "VALDCO", "VALLMA", "VALMAG", "VALMXR",
    "VALNMR", "VALSOU", "VERACC", "VERCCL", "VERCLR", "VERCOP", "VERCSA", "VERLEN", "curvhw",
    "curvlw", "curvmw", "curvow", "disbk1", "disbk2", "disipd", "disipu", "eleva1", "eleva2",
    "higwat", "horcll", "horclw", "lc_bm1", "lc_bm2", "lc_dr1", "lc_dr2", "lc_lg1", "lc_lg2",
    "lc_sp1", "lc_sp2", "lc_wd1", "lc_wd2", "lg_bme", "lg_drt", "lg_lgs", "lg_spd", "lg_wdp",
    "lowwat", "meawat", "othwat", "wtwdis",
};
