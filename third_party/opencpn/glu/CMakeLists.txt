# OpenCPN 建 SENC 使用的 CPU 细分器，仅编译原程序调用的 libtess 部分。
add_library(enc_senc_glu STATIC
    libtess/dict.c libtess/geom.c libtess/memalloc.c libtess/mesh.c libtess/normal.c
    libtess/priorityq.c libtess/render.c libtess/sweep.c libtess/tess.c libtess/tessmono.c
    ../geoprim/poly_math.cpp ../gdal/ograssemblepolygon.cpp)
target_include_directories(enc_senc_glu PRIVATE include)
target_link_libraries(enc_senc_glu PRIVATE GDAL::GDAL)
set_target_properties(enc_senc_glu PROPERTIES POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
