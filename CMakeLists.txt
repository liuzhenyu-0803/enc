# 配置可复用的海图 SDK、Qt 桌面程序和视口验收用例。
cmake_minimum_required(VERSION 3.22)
project(EncDemo LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8 /W4)
endif()

# OSGeo4W 导出的目标以环境变量拼接导入库和 DLL 路径，让显式选择的安装目录优先。
if(WIN32 AND GDAL_DIR)
    get_filename_component(candidate_osgeo_root "${GDAL_DIR}/../../.." ABSOLUTE)
    if(EXISTS "${candidate_osgeo_root}/etc/ini/gdal.bat")
        set(ENV{OSGEO4W_ROOT} "${candidate_osgeo_root}")
    endif()
endif()
find_package(GDAL 3.10 CONFIG REQUIRED)
option(ENC_BUILD_PC "构建 Qt 桌面 Demo 与桌面验收程序" ON)
if(ENC_BUILD_PC)
    find_package(Qt5 5.15 REQUIRED COMPONENTS Widgets Concurrent)
endif()
add_library(enc_gl STATIC sdk/gl/overlay_renderer.cpp sdk/gl/chart_base.cpp sdk/gl/chart_base_layer.cpp)
set_target_properties(enc_gl PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(enc_gl PUBLIC sdk/include)
if(WIN32)
    # Windows SDK 只带旧版 GL 声明。使用独立的 Khronos 头，函数由宿主解析。
    target_include_directories(enc_gl PRIVATE third_party/khronos)
endif()

# 与参考 OpenCPN 使用同一个填充三角剖分核心，按环处理凹多边形与孔洞。
set(tess_source third_party/libtess2/Source)
add_library(enc_tess2 STATIC ${tess_source}/bucketalloc.c ${tess_source}/dict.c ${tess_source}/geom.c
    ${tess_source}/mesh.c ${tess_source}/priorityq.c ${tess_source}/sweep.c ${tess_source}/tess.c)
target_include_directories(enc_tess2 PUBLIC third_party/libtess2/Include)
add_library(enc_sdk STATIC sdk/src/catalog.cpp sdk/src/catalog_index.cpp sdk/src/day_chart.cpp sdk/src/feature_info.cpp
    sdk/src/update_chain.cpp sdk/src/update_records.cpp sdk/src/hazard_reader.cpp
    sdk/src/depth_portrayal.cpp sdk/src/hazard_portrayal.cpp sdk/src/obstruction_portrayal.cpp
    sdk/src/lookup_reader.cpp sdk/src/seabed_edges.cpp)
target_include_directories(enc_sdk PUBLIC sdk/include)
target_link_libraries(enc_sdk PRIVATE GDAL::GDAL)
target_link_libraries(enc_gl PRIVATE enc_sdk GDAL::GDAL enc_tess2)
if(NOT ENC_BUILD_PC)
    return()
endif()

find_path(ENC_S52_DATA_DIR chartsymbols.xml HINTS ENV ENC_S52_DATA_DIR
    PATHS "D:/OpenCPN/s57data" "/usr/share/opencpn/s57data"
    DOC "OpenCPN S-52 查找表与三套图集所在目录" REQUIRED)

# 可复用的 Qt 视口适配层与无 Qt 依赖的目录读取分别提供。
add_library(enc_qt STATIC sdk/qt/map_view.cpp sdk/qt/gpu_map_canvas.cpp sdk/qt/gpu_text.cpp sdk/qt/geo_path.cpp sdk/qt/chart_quilt.cpp
    sdk/qt/chart_cache.cpp sdk/qt/viewport_charts.cpp sdk/qt/chart_overlay.cpp sdk/qt/quilt_overlay.cpp sdk/qt/native_objects.cpp
    sdk/qt/day_portrayal.cpp sdk/qt/depth_symbols.cpp sdk/qt/nav_symbols.cpp sdk/qt/nav_lights.cpp sdk/qt/nav_flare.cpp sdk/qt/nav_text.cpp
    sdk/qt/feature_query.cpp sdk/qt/hazard_items.cpp sdk/qt/hazard_symbols.cpp sdk/qt/boundary_marks.cpp
    sdk/qt/wreck_portrayal.cpp sdk/qt/straight_image.cpp third_party/opencpn/geoprim/LOD_reduce.cpp third_party/opencpn/geoprim/vector_ops.cpp
    sdk/qt/chart_lookup_items.cpp sdk/qt/lookup_engine.cpp sdk/qt/lookup_graphics.cpp sdk/qt/lookup_paint.cpp sdk/qt/gl_area_pattern.cpp sdk/qt/gl_chart_primitives.cpp sdk/qt/senc_lines.cpp
    sdk/qt/seabed_rules.cpp sdk/qt/traffic_rules.cpp sdk/qt/lookup_conditions.cpp sdk/qt/coverage_portrayal.cpp
    sdk/include/enc/qt/map_view.h)
set_target_properties(enc_qt PROPERTIES AUTOMOC ON)
target_link_libraries(enc_qt PUBLIC enc_sdk enc_gl Qt5::Widgets PRIVATE GDAL::GDAL enc_tess2)
target_compile_definitions(enc_qt PRIVATE ENC_S52_DEFAULT_DATA_DIR="${ENC_S52_DATA_DIR}")

add_library(enc_ui STATIC demo/main_window.cpp demo/viewport_charts.cpp demo/depth_controls.cpp
    demo/feature_inspector.cpp demo/reference_scenes.cpp demo/display_controls.cpp demo/overlay_scene.cpp
    demo/overlay_basemap.cpp demo/overlay_canvas.cpp demo/quilt_scene_layer.cpp demo/native_gl_canvas.cpp)
target_include_directories(enc_ui PUBLIC demo)
target_link_libraries(enc_ui PUBLIC enc_qt PRIVATE Qt5::Concurrent)

add_executable(EncDemo WIN32 demo/main.cpp)
target_link_libraries(EncDemo PRIVATE enc_ui)

# Windows 启动器只调整当前进程的环境，避免旧 OSGeo4W 或 Qt 安装影响运行。
if(WIN32)
    get_filename_component(gdal_root "${GDAL_DIR}/../../.." ABSOLUTE)
    get_target_property(qmake Qt5::qmake IMPORTED_LOCATION)
    get_filename_component(qt_bin "${qmake}" DIRECTORY)
    find_path(enc_gdal_data s57objectclasses.csv
        PATHS "${gdal_root}/apps/gdal/share/gdal" "${gdal_root}/share/gdal" NO_DEFAULT_PATH REQUIRED)
    find_path(enc_proj_data proj.db PATHS "${gdal_root}/share/proj" NO_DEFAULT_PATH REQUIRED)
    file(TO_NATIVE_PATH "${qt_bin}" native_qt_bin)
    file(TO_NATIVE_PATH "${gdal_root}/bin" native_gdal_bin)
    file(TO_NATIVE_PATH "${enc_gdal_data}" native_gdal_data)
    file(TO_NATIVE_PATH "${enc_proj_data}" native_proj_data)
    file(TO_NATIVE_PATH "${gdal_root}" native_gdal_root)
    configure_file(demo/run-demo.cmd.in "${CMAKE_CURRENT_BINARY_DIR}/run-demo.configured" @ONLY)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/run-demo.cmd"
        INPUT "${CMAKE_CURRENT_BINARY_DIR}/run-demo.configured" NEWLINE_STYLE CRLF)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt5 5.15 REQUIRED COMPONENTS Test)
    # 实机对照同一条沉船浏览路线的栅格与硬件绘制；独立运行以免无显示器环境干扰测量。
    add_executable(wreck_scene_probe tools/wreck_scene_probe.cpp)
    target_link_libraries(wreck_scene_probe PRIVATE enc_qt)
    target_compile_definitions(wreck_scene_probe PRIVATE ENC_GPU_PROBE)
    # 在同一个 PC 栅格窗口交替测量等经纬度和 Web Mercator 叠加的完整绘制帧。
    add_executable(mercator_route_probe tools/mercator_route_probe.cpp)
    target_link_libraries(mercator_route_probe PRIVATE enc_qt)
    # 用实际参考帧的相机驱动完整 SDK 海图层，输出原尺寸桌面 OpenGL 图像。
    add_executable(render_chart_frame tools/render_chart_frame.cpp tools/portrayal_basemap.cpp)
    target_link_libraries(render_chart_frame PRIVATE enc_qt GDAL::GDAL)
    add_executable(mercator_quilt_probe tools/mercator_quilt_probe.cpp)
    target_link_libraries(mercator_quilt_probe PRIVATE enc_ui)
    # 通过 Demo 实窗重放跨图幅路线，工作集与帧计时需独占实机测量。
    add_executable(viewport_route_probe tools/viewport_route_probe.cpp)
    target_link_libraries(viewport_route_probe PRIVATE enc_ui)
    if(WIN32)
        target_link_libraries(viewport_route_probe PRIVATE psapi)
    endif()
    # 在相机停稳后比较同一后端的原始像素及固定地理位置的要素。
    add_executable(coast_frame_probe tools/coast_frame_probe.cpp)
    target_link_libraries(coast_frame_probe PRIVATE enc_ui)
    add_executable(lookup_probe tools/probe_lookups.cpp)
    target_link_libraries(lookup_probe PRIVATE enc_qt)
    # 保留原始交换集；两个更新测试只操作从这里复制的独立临时目录。
    set(update_archive "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/updates/US5BALBA.zip")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${update_archive}")
    file(ARCHIVE_EXTRACT INPUT "${update_archive}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
    # 三个原始交换集各保留各自的目录和随附说明，可一起打开复验接边。
    foreach(cell IN ITEMS US3MD1AA US5BALBB)
        set(quilt_archive "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/quilt/${cell}.zip")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${quilt_archive}")
        file(ARCHIVE_EXTRACT INPUT "${quilt_archive}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/fixtures/${cell}")
    endforeach()
    set(enc_test_suites coverage day_chart update_chain update_ui catalog_index chart_cache chart_quilt viewport_ui
        viewport_edge viewport_residency viewport_transition
        depth_reader depth_portrayal depth_ui nav_reader nav_portrayal nav_symbols nav_ui
        reference_scene chart_overlay overlay_scene mercator_overlay mercator_quilt native_overlay native_scene s52_reference wreck_reader wreck_reference wreck_portrayal
        obstruction_reader obstruction_portrayal obstruction_reference traffic_reference seabed_reference lookup_engine lookup_atlas display_reference)
    foreach(suite IN LISTS enc_test_suites)
        add_executable(${suite}_test tests/${suite}_test.cpp)
        set_target_properties(${suite}_test PROPERTIES AUTOMOC ON)
        target_link_libraries(${suite}_test PRIVATE enc_ui Qt5::Test)
        add_test(NAME ${suite} COMMAND ${suite}_test -o -,txt)
    endforeach()
    # 正式参考图由本地提供；直接通过 OGR 核对源记录与 SDK 实际可查询的画面。
    target_link_libraries(s52_reference_test PRIVATE GDAL::GDAL)
    target_link_libraries(mercator_overlay_test PRIVATE GDAL::GDAL)
    target_link_libraries(seabed_reference_test PRIVATE GDAL::GDAL)
    target_compile_definitions(lookup_engine_test PRIVATE ENC_S52_DEFAULT_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_compile_definitions(lookup_atlas_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_compile_definitions(wreck_reference_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_link_libraries(wreck_reader_test PRIVATE GDAL::GDAL)
    foreach(suite IN ITEMS s52_reference reference_scene wreck_reader wreck_reference obstruction_reader obstruction_reference traffic_reference seabed_reference display_reference nav_symbols)
        target_compile_definitions(${suite}_test PRIVATE ENC_S64_DEFAULT_DIR="${CMAKE_CURRENT_BINARY_DIR}/iho-s64")
    endforeach()
    foreach(suite IN ITEMS update_chain update_ui catalog_index chart_cache depth_reader depth_ui nav_reader nav_ui
            reference_scene chart_overlay overlay_scene mercator_overlay native_scene s52_reference wreck_reader wreck_reference obstruction_reader seabed_reference display_reference)
        target_compile_definitions(${suite}_test PRIVATE
            ENC_UPDATE_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA")
    endforeach()
    foreach(suite IN ITEMS viewport_ui viewport_residency depth_reader nav_reader chart_quilt mercator_quilt)
        target_compile_definitions(${suite}_test PRIVATE ENC_QUILT_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}/fixtures")
    endforeach()
    # 逐条用独立构造的属性输入核对 SDK 选中的 RCID。仅构建测试时查找 Python。
    find_package(Python3 QUIET COMPONENTS Interpreter)
    option(ENC_TEST_OPENCPN_PIXELS "在固定显卡和驱动上执行 OpenCPN 整幅零差异验收" OFF)
    if(ENC_TEST_OPENCPN_PIXELS)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        find_file(enc_reference_basemap basemap_low.shp PATHS "${ENC_S52_DATA_DIR}/../basemap_shp" REQUIRED)
        set(enc_frame_check "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reference_frame.py"
            $<TARGET_FILE:render_chart_frame> "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/us5balba-352-opencpn-gl.json"
            "${update_archive}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA" "${enc_reference_basemap}")
        # 原尺寸参考帧中的航道接缝列，以及其东侧全部航标字样和宿主底图。
        set(enc_east_seam --probe 1470 0 1471 1203 --probe 1471 0 2122 1203)
        add_test(NAME opencpn_frame COMMAND ${enc_frame_check} ${enc_east_seam})
        add_test(NAME opencpn_east_seam COMMAND ${enc_frame_check} ${enc_east_seam} --require-probes-only)
        list(APPEND enc_test_suites opencpn_frame opencpn_east_seam)
    endif()
    find_file(enc_object_dictionary s57objectclasses.csv HINTS "${enc_gdal_data}" ENV GDAL_DATA
        PATHS /usr/share/gdal)
    if(Python3_Interpreter_FOUND AND enc_object_dictionary)
        add_test(NAME lookup_audit COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/audit_lookups.py"
            "${ENC_S52_DATA_DIR}/chartsymbols.xml" "${enc_object_dictionary}" --check-runtime $<TARGET_FILE:lookup_probe>)
        list(APPEND enc_test_suites lookup_audit)
    endif()
    set_tests_properties(${enc_test_suites} PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1;ENC_CATALOG_CACHE_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/Testing/catalog-cache")
    if(WIN32)
        set_tests_properties(${enc_test_suites} PROPERTIES ENVIRONMENT_MODIFICATION
            "QT_QPA_FONTDIR=set:$ENV{SystemRoot}/Fonts;PATH=path_list_prepend:${gdal_root}/bin;PATH=path_list_prepend:${qt_bin};OSGEO4W_ROOT=set:${gdal_root};GDAL_DATA=set:${enc_gdal_data};S57_CSV=set:${enc_gdal_data};PROJ_DATA=set:${enc_proj_data};PROJ_LIB=set:${enc_proj_data}")
        # 字形度量和真实 GL 帧缓冲都需要 Windows 窗口系统。
        set_property(TEST native_overlay native_scene depth_portrayal lookup_engine APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_QPA_PLATFORM=set:windows")
        if(ENC_TEST_OPENCPN_PIXELS)
            set_property(TEST opencpn_frame opencpn_east_seam APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_QPA_PLATFORM=set:windows" "QT_OPENGL=set:desktop")
        endif()
    elseif(APPLE OR DEFINED ENV{DISPLAY} OR DEFINED ENV{WAYLAND_DISPLAY})
        # 桌面会话或 Xvfb 下，使用宿主选择的 Qt 平台以便创建真实 GL 上下文。
        set_tests_properties(native_overlay native_scene depth_portrayal lookup_engine PROPERTIES ENVIRONMENT
            "QT_FORCE_STDERR_LOGGING=1;ENC_CATALOG_CACHE_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/Testing/catalog-cache")
    endif()
endif()
