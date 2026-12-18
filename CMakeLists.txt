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

# 模拟航行只复用经纬度结构，允许 Android 宿主单独链接。
add_library(enc_nav STATIC sdk/src/navigation.cpp)
set_target_properties(enc_nav PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(enc_nav PUBLIC sdk/include)

add_library(enc_gl STATIC sdk/gl/overlay_renderer.cpp sdk/gl/map_camera.cpp sdk/gl/chart_base.cpp sdk/gl/chart_base_layer.cpp sdk/gl/chart_layer.cpp sdk/gl/chart_quilt_layer.cpp
    sdk/gl/hazard_marks.cpp sdk/gl/hazard_symbols.cpp sdk/gl/point_symbol_geometry.cpp sdk/gl/point_marks.cpp sdk/gl/point_instructions.cpp sdk/gl/hazard_edges.cpp sdk/gl/geometry_marks.cpp sdk/gl/stroke_coverage.cpp sdk/gl/chart_strokes.cpp sdk/gl/senc_stroke_path.cpp sdk/gl/base_strokes.cpp sdk/gl/area_fill.cpp)
set_target_properties(enc_gl PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(enc_gl PRIVATE sdk/gl/chart_memory.cpp sdk/gl/area_graphics.cpp sdk/gl/area_graphics_hpgl.cpp sdk/gl/area_graphics_raster.cpp
    sdk/gl/light_marks.cpp sdk/gl/light_flare.cpp sdk/gl/light_arcs.cpp)
target_include_directories(enc_gl PUBLIC sdk/include)
if(WIN32)
    # Windows SDK 只带旧版 GL 声明。使用独立的 Khronos 头，函数由宿主解析。
    target_include_directories(enc_gl PRIVATE third_party/khronos)
endif()

# 视口面填充使用 libtess2，危险物水域判定另编入 OpenCPN 建 SENC 的 SGI GLU。
set(tess_source third_party/libtess2/Source)
add_library(enc_tess2 STATIC ${tess_source}/bucketalloc.c ${tess_source}/dict.c ${tess_source}/geom.c
    ${tess_source}/mesh.c ${tess_source}/priorityq.c ${tess_source}/sweep.c ${tess_source}/tess.c)
target_include_directories(enc_tess2 PUBLIC third_party/libtess2/Include)
add_subdirectory(third_party/opencpn/glu)
add_library(enc_sdk STATIC sdk/src/senc_edge_priorities.cpp sdk/src/feature_visibility.cpp sdk/src/catalog.cpp sdk/src/catalog_index.cpp sdk/src/quilt_selection.cpp sdk/src/day_chart.cpp sdk/src/feature_info.cpp
    sdk/src/update_chain.cpp sdk/src/update_records.cpp sdk/src/hazard_reader.cpp sdk/src/senc_area_mesh.cpp
    sdk/src/s52_source.cpp sdk/src/light_procedure.cpp sdk/src/depth_portrayal.cpp sdk/src/hazard_portrayal.cpp sdk/src/obstruction_portrayal.cpp
    sdk/src/lookup_reader.cpp sdk/src/lookup_rules.cpp sdk/src/area_procedure.cpp sdk/src/seabed_edges.cpp
    third_party/opencpn/geoprim/LOD_reduce.cpp third_party/opencpn/geoprim/vector_ops.cpp)
set_target_properties(enc_sdk enc_tess2 PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(enc_sdk PUBLIC sdk/include)
target_link_libraries(enc_sdk PRIVATE GDAL::GDAL enc_senc_glu)
add_library(enc_route_check STATIC sdk/src/route_check.cpp sdk/src/depth_rules.cpp sdk/src/passage_rules.cpp sdk/src/bridge_opening.cpp)
set_target_properties(enc_route_check PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(enc_route_check PUBLIC enc_nav enc_sdk PRIVATE GDAL::GDAL)
# 搜索层只依赖海图与检查核心，桌面负责参数、预览、采用及撤销。
add_library(enc_auto_route STATIC sdk/src/auto_route.cpp sdk/src/water_grid.cpp sdk/src/route_search.cpp)
set_target_properties(enc_auto_route PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(enc_auto_route PUBLIC enc_route_check PRIVATE GDAL::GDAL)
target_link_libraries(enc_gl PRIVATE enc_sdk GDAL::GDAL enc_tess2)
if(NOT ENC_BUILD_PC)
    return()
endif()

find_path(ENC_S52_DATA_DIR chartsymbols.xml HINTS ENV ENC_S52_DATA_DIR
    PATHS "D:/OpenCPN/s57data" "/usr/share/opencpn/s57data"
    DOC "OpenCPN S-52 查找表与三套图集所在目录" REQUIRED)

# 可复用的 Qt 视口适配层与无 Qt 依赖的目录读取分别提供。
add_library(enc_qt STATIC sdk/qt/map_view.cpp sdk/qt/native_map_canvas.cpp sdk/qt/gpu_map_canvas.cpp sdk/qt/gpu_text.cpp sdk/qt/native_sounding_font.cpp sdk/qt/geo_path.cpp sdk/qt/chart_quilt.cpp
    sdk/qt/chart_cache.cpp sdk/qt/viewport_charts.cpp sdk/qt/chart_overlay.cpp sdk/qt/quilt_overlay.cpp sdk/qt/native_objects.cpp sdk/qt/native_resources.cpp
    sdk/qt/day_portrayal.cpp sdk/qt/depth_symbols.cpp sdk/qt/nav_symbols.cpp sdk/qt/nav_lights.cpp sdk/qt/nav_flare.cpp sdk/qt/nav_text.cpp
    sdk/qt/feature_query.cpp sdk/qt/hazard_items.cpp sdk/qt/hazard_symbols.cpp sdk/qt/boundary_marks.cpp
    sdk/qt/wreck_portrayal.cpp sdk/qt/straight_image.cpp
    sdk/qt/chart_lookup_items.cpp sdk/qt/lookup_engine.cpp sdk/qt/lookup_graphics.cpp sdk/qt/lookup_paint.cpp sdk/qt/gl_area_pattern.cpp sdk/qt/gl_chart_primitives.cpp sdk/qt/senc_lines.cpp
    sdk/qt/seabed_rules.cpp sdk/qt/traffic_rules.cpp sdk/qt/lookup_conditions.cpp sdk/qt/coverage_portrayal.cpp
    sdk/include/enc/qt/map_view.h)
set_target_properties(enc_qt PROPERTIES AUTOMOC ON)
target_link_libraries(enc_qt PUBLIC enc_sdk enc_gl Qt5::Widgets PRIVATE GDAL::GDAL enc_tess2)
target_compile_definitions(enc_qt PRIVATE ENC_S52_DEFAULT_DATA_DIR="${ENC_S52_DATA_DIR}")

add_library(enc_ui STATIC demo/main_window.cpp demo/catalog_monitor.cpp demo/tablet_interface.cpp demo/viewport_charts.cpp demo/depth_controls.cpp
    demo/feature_inspector.cpp demo/reference_scenes.cpp demo/display_controls.cpp demo/overlay_scene.cpp
    demo/overlay_basemap.cpp demo/overlay_canvas.cpp demo/quilt_scene_layer.cpp demo/native_gl_canvas.cpp
    demo/simulation_panel.cpp demo/simulation_overlay.cpp demo/simulation_risks.cpp
    demo/route_drag.cpp demo/route_hit.cpp demo/route_point_menu.cpp
    demo/route_controls.cpp demo/route_workspace.cpp demo/route_points.cpp demo/route_store.cpp demo/route_library_panel.cpp
    demo/route_check_panel.cpp demo/route_check_results.cpp demo/route_plan_controls.cpp demo/resources/feature_categories.qrc)
set_target_properties(enc_ui PROPERTIES AUTORCC ON)
target_include_directories(enc_ui PUBLIC demo)
target_link_libraries(enc_ui PUBLIC enc_qt PRIVATE enc_auto_route Qt5::Concurrent GDAL::GDAL)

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
    # 直接调用核心函数验证模拟航程，无需运行地图或 Qt 窗口。
    add_executable(navigation_test tests/navigation_test.cpp)
    target_link_libraries(navigation_test PRIVATE enc_nav)
    add_test(NAME navigation COMMAND navigation_test)

    find_package(Qt5 5.15 REQUIRED COMPONENTS Test)
    # 实机对照同一条沉船浏览路线的栅格与硬件绘制；独立运行以免无显示器环境干扰测量。
    add_executable(wreck_scene_probe tools/wreck_scene_probe.cpp)
    target_link_libraries(wreck_scene_probe PRIVATE enc_qt)
    target_compile_definitions(wreck_scene_probe PRIVATE ENC_GPU_PROBE)
    # 在同一个 PC 栅格窗口交替测量等经纬度和 Web Mercator 叠加的完整绘制帧。
    add_executable(mercator_route_probe tools/mercator_route_probe.cpp)
    target_link_libraries(mercator_route_probe PRIVATE enc_qt)
    # 仅用宿主提供的 GL 环境和原生 SDK 测量相机连续移动的实际帧时间。
    add_executable(native_route_probe tools/native_route_probe.cpp)
    add_executable(native_quilt_probe tools/native_quilt_probe.cpp)
    target_link_libraries(native_quilt_probe PRIVATE enc_qt)
    target_compile_definitions(native_quilt_probe PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_link_libraries(native_route_probe PRIVATE enc_qt)
    if(WIN32)
        target_link_libraries(native_route_probe PRIVATE psapi)
        target_link_libraries(native_quilt_probe PRIVATE psapi)
    endif()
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
    set(enc_test_suites coverage day_chart update_chain update_ui catalog_index chart_cache chart_quilt viewport_ui simulation_ui route_check_ui auto_route_ui route_library_ui route_drag_ui route_point_menu_ui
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
    add_executable(route_store_test tests/route_store_test.cpp demo/route_store.cpp)
    target_include_directories(route_store_test PRIVATE demo)
    target_link_libraries(route_store_test PRIVATE enc_nav Qt5::Core)
    add_test(NAME route_store COMMAND route_store_test)
    list(APPEND enc_test_suites route_store)
    add_executable(route_check_test tests/route_check_test.cpp)
    target_link_libraries(route_check_test PRIVATE enc_route_check GDAL::GDAL)
    add_test(NAME route_check COMMAND route_check_test)
    list(APPEND enc_test_suites route_check)
    foreach(suite IN ITEMS route_search water_grid auto_route passage route_depth)
        add_executable(${suite}_test tests/${suite}_test.cpp)
        target_link_libraries(${suite}_test PRIVATE enc_auto_route GDAL::GDAL)
        add_test(NAME ${suite} COMMAND ${suite}_test)
        list(APPEND enc_test_suites ${suite})
    endforeach()
    # 正式参考图由本地提供；直接通过 OGR 核对源记录与 SDK 实际可查询的画面。
    # 此用例的 SDK 入口只链接原生库；Qt 仅在测试宿主提供真实上下文和独立 PNG 解码。
    add_executable(native_marks_test tests/native_marks_test.cpp)
    set_target_properties(native_marks_test PROPERTIES AUTOMOC ON)
    target_link_libraries(native_marks_test PRIVATE enc_gl enc_sdk Qt5::Gui Qt5::Test)
    target_compile_definitions(native_marks_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}"
        ENC_S64_DEFAULT_DIR="${CMAKE_CURRENT_BINARY_DIR}/iho-s64"
        ENC_UPDATE_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA")
    add_test(NAME native_marks COMMAND native_marks_test -o -,txt)
    list(APPEND enc_test_suites native_marks)
    add_executable(compare_quilt_route tools/compare_quilt_route.cpp)
    target_link_libraries(compare_quilt_route PRIVATE enc_qt enc_gl)
    add_test(NAME quilt_route_reference COMMAND compare_quilt_route --catalog "${CMAKE_CURRENT_BINARY_DIR}/fixtures"
        --expected "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/quilt/opencpn-quilt-reference.json")
    list(APPEND enc_test_suites quilt_route_reference)

    add_executable(native_main_window_test tests/native_main_window_test.cpp)
    set_target_properties(native_main_window_test PROPERTIES AUTOMOC ON)
    target_link_libraries(native_main_window_test PRIVATE enc_ui Qt5::Test)
    target_compile_definitions(native_main_window_test PRIVATE ENC_QUILT_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}/fixtures")
    add_test(NAME native_main_window COMMAND native_main_window_test featureCategoryNames tabletProductShell catalogSelectionAndLocate coastalOverviewDefaults normalNavigation navigationPreview missingSymbols unavailableOpenGl -o -,txt)
    list(APPEND enc_test_suites native_main_window)

    add_executable(native_quilt_test tests/native_quilt_test.cpp)
    set_target_properties(native_quilt_test PROPERTIES AUTOMOC ON)
    target_link_libraries(native_quilt_test PRIVATE enc_qt Qt5::Test)
    target_compile_definitions(native_quilt_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}"
        ENC_QUILT_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}/fixtures")
    add_test(NAME native_quilt COMMAND native_quilt_test -o -,txt)
    list(APPEND enc_test_suites native_quilt)
    add_executable(native_lights_test tests/native_lights_test.cpp)
    set_target_properties(native_lights_test PROPERTIES AUTOMOC ON)
    target_link_libraries(native_lights_test PRIVATE enc_qt enc_gl Qt5::Test)
    target_compile_definitions(native_lights_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    add_test(NAME native_lights COMMAND native_lights_test -o -,txt)
    list(APPEND enc_test_suites native_lights)
    add_executable(native_area_graphics_test tests/native_area_graphics_test.cpp)
    set_target_properties(native_area_graphics_test PROPERTIES AUTOMOC ON)
    target_link_libraries(native_area_graphics_test PRIVATE enc_qt Qt5::Test)
    target_compile_definitions(native_area_graphics_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    add_test(NAME native_area_graphics COMMAND native_area_graphics_test -o -,txt)
    list(APPEND enc_test_suites native_area_graphics)
    target_link_libraries(s52_reference_test PRIVATE GDAL::GDAL)
    target_link_libraries(mercator_overlay_test PRIVATE GDAL::GDAL)
    target_link_libraries(seabed_reference_test PRIVATE GDAL::GDAL)
    target_compile_definitions(lookup_engine_test PRIVATE ENC_S52_DEFAULT_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_compile_definitions(lookup_atlas_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_compile_definitions(wreck_reference_test PRIVATE ENC_S52_TEST_DATA_DIR="${ENC_S52_DATA_DIR}")
    target_link_libraries(wreck_reader_test PRIVATE GDAL::GDAL)
    add_executable(area_condition_reference_test tests/area_condition_reference_test.cpp)
    target_link_libraries(area_condition_reference_test PRIVATE enc_sdk)
    add_test(NAME area_condition_reference COMMAND area_condition_reference_test)
    list(APPEND enc_test_suites area_condition_reference)
    add_executable(senc_edge_priority_test tests/senc_edge_priority_test.cpp)
    target_link_libraries(senc_edge_priority_test PRIVATE enc_sdk)
    add_test(NAME senc_edge_priority COMMAND senc_edge_priority_test "${ENC_S52_DATA_DIR}/chartsymbols.xml")
    list(APPEND enc_test_suites senc_edge_priority)

    add_executable(feature_visibility_test tests/feature_visibility_test.cpp)
    target_link_libraries(feature_visibility_test PRIVATE enc_sdk)
    add_test(NAME feature_visibility COMMAND feature_visibility_test)
    list(APPEND enc_test_suites feature_visibility)

    add_executable(senc_area_mesh_test tests/senc_area_mesh_test.cpp)
    target_link_libraries(senc_area_mesh_test PRIVATE enc_sdk GDAL::GDAL)
    add_test(NAME senc_area_mesh COMMAND senc_area_mesh_test "${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA/US5BALBA.000")
    list(APPEND enc_test_suites senc_area_mesh)
    foreach(suite IN ITEMS s52_reference reference_scene wreck_reader wreck_reference obstruction_reader obstruction_reference traffic_reference seabed_reference display_reference nav_symbols)
        target_compile_definitions(${suite}_test PRIVATE ENC_S64_DEFAULT_DIR="${CMAKE_CURRENT_BINARY_DIR}/iho-s64")
    endforeach()
    foreach(suite IN ITEMS update_chain update_ui catalog_index chart_cache depth_reader depth_ui nav_reader nav_ui
            reference_scene chart_overlay overlay_scene mercator_overlay native_scene s52_reference wreck_reader wreck_reference obstruction_reader seabed_reference display_reference)
        target_compile_definitions(${suite}_test PRIVATE
            ENC_UPDATE_FIXTURE_DIR="${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA")
    endforeach()
    foreach(suite IN ITEMS viewport_ui viewport_residency depth_reader nav_reader chart_quilt mercator_quilt passage route_depth)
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
        add_test(NAME opencpn_harbor_native COMMAND ${enc_frame_check} --native ${enc_east_seam})
        add_test(NAME opencpn_main_window_native COMMAND native_main_window_test ordinaryFramebuffer -o -,txt)
        set(enc_pixel_tests opencpn_frame opencpn_east_seam opencpn_harbor_native opencpn_main_window_native)
        add_executable(check_overzoom tools/check_overzoom.cpp)
        target_link_libraries(check_overzoom PRIVATE enc_qt)
        set(scale_reference "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/scale")
        add_test(NAME opencpn_overzoom_hud COMMAND check_overzoom "${scale_reference}")
        list(APPEND enc_pixel_tests opencpn_overzoom_hud)
        foreach(mode IN ITEMS qt native)
            set(scale_args)
            if(mode STREQUAL "native")
                set(scale_args --native)
            endif()
            add_test(NAME opencpn_scale_${mode} COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_scale_reference.py"
                $<TARGET_FILE:render_chart_frame> "${scale_reference}" "${update_archive}" "${enc_reference_basemap}" ${scale_args}
                --failure-output "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/scale-${mode}")
            list(APPEND enc_pixel_tests opencpn_scale_${mode})
        endforeach()
        set(ENC_S64_DISPLAY_DIR "$ENV{ENC_S64_DISPLAY_DIR}" CACHE PATH "S-64 交换集的根目录，包含 Base/ENC_ROOT")
        if(NOT ENC_S64_DISPLAY_DIR)
            set(ENC_S64_DISPLAY_DIR "${CMAKE_CURRENT_BINARY_DIR}/iho-s64")
        endif()
        set(enc_s64_cells "${ENC_S64_DISPLAY_DIR}/Base/ENC_ROOT")
        foreach(depth IN ITEMS 5 10 11 5_10 5_11)
            set(scene aa5dbase-safety-${depth}-opencpn-gl)
            if(depth MATCHES "^5_(10|11)$")
                set(scene aa5dbase-contour-5-depth-${CMAKE_MATCH_1}-opencpn-source-gl)
            endif()
            foreach(mode IN ITEMS qt native)
                set(case_name opencpn_aa5dbase_${depth}_${mode})
                set(args_native)
                if(mode STREQUAL "native")
                    set(args_native --native)
                endif()
                add_test(NAME ${case_name} COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reference_frame.py"
                    $<TARGET_FILE:render_chart_frame> "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/${scene}.json"
                    "${enc_s64_cells}/AA5DBASE.000" "${enc_s64_cells}" "${enc_reference_basemap}" ${args_native})
                list(APPEND enc_pixel_tests ${case_name})
            endforeach()
        endforeach()
        foreach(variant IN ITEMS soundings dusk night)
            set(case_name opencpn_harbor_${variant}_native)
            add_test(NAME ${case_name} COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reference_frame.py"
                $<TARGET_FILE:render_chart_frame> "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/us5balba-352-${variant}-opencpn-gl.json"
                "${update_archive}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA" "${enc_reference_basemap}" --native)
            list(APPEND enc_pixel_tests ${case_name})
            add_test(NAME opencpn_harbor_${variant}_qt COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reference_frame.py"
                $<TARGET_FILE:render_chart_frame> "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/us5balba-352-${variant}-opencpn-gl.json"
                "${update_archive}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures/ENC_ROOT/US5BALBA" "${enc_reference_basemap}")
            list(APPEND enc_pixel_tests opencpn_harbor_${variant}_qt)
        endforeach()
        add_test(NAME opencpn_s64_lights_native COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reference_frame.py"
            $<TARGET_FILE:render_chart_frame> "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.json"
            "${ENC_S64_DISPLAY_DIR}/Standard/ENC_ROOT/AA5STNDR.000" "${ENC_S64_DISPLAY_DIR}/Standard/ENC_ROOT" "${enc_reference_basemap}" --native)
        foreach(scene IN ITEMS landmarks wrecks obstructions topmark-simple topmark-paper)
            if(scene MATCHES "^topmark-")
                set(s64_cell "AA5STNDR")
                set(s64_dir "${ENC_S64_DISPLAY_DIR}/Standard/ENC_ROOT")
                string(REPLACE "-" "_" suite "${scene}")
            else()
                set(s64_cell "AA5OTHER")
                set(s64_dir "${ENC_S64_DISPLAY_DIR}/Other/ENC_ROOT")
                set(suite "${scene}")
            endif()
            string(TOLOWER "${s64_cell}" stem)
            foreach(mode IN ITEMS qt native)
                set(case_name opencpn_s64_${suite}_${mode})
                set(args_native)
                if(mode STREQUAL "native")
                    set(args_native --native)
                endif()
                add_test(NAME ${case_name} COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reference_frame.py"
                    $<TARGET_FILE:render_chart_frame> "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/portrayal-reference/${stem}-${scene}-opencpn-gl.json"
                    "${s64_dir}/${s64_cell}.000" "${s64_dir}" "${enc_reference_basemap}" ${args_native})
                list(APPEND enc_pixel_tests ${case_name})
            endforeach()
        endforeach()
        list(APPEND enc_pixel_tests opencpn_s64_lights_native)
        list(APPEND enc_test_suites ${enc_pixel_tests})
    endif()
    find_file(enc_object_dictionary s57objectclasses.csv HINTS "${enc_gdal_data}" ENV GDAL_DATA
        PATHS /usr/share/gdal)
    if(Python3_Interpreter_FOUND AND enc_object_dictionary)
        add_test(NAME lookup_audit COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/audit_lookups.py"
            "${ENC_S52_DATA_DIR}/chartsymbols.xml" "${enc_object_dictionary}" --check-runtime $<TARGET_FILE:lookup_probe>)
        add_executable(native_rule_probe tools/audit_native_rules.cpp)
        target_link_libraries(native_rule_probe PRIVATE enc_gl enc_sdk Qt5::Core)
        add_test(NAME native_rule_execution COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/audit_native_rules.py"
            --symbols "${ENC_S52_DATA_DIR}" --dictionary "${enc_object_dictionary}" --probe $<TARGET_FILE:native_rule_probe>)
        list(APPEND enc_test_suites lookup_audit native_rule_execution)
    endif()
    set_tests_properties(${enc_test_suites} PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1;ENC_CATALOG_CACHE_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/Testing/catalog-cache")
    if(WIN32)
        set_tests_properties(${enc_test_suites} PROPERTIES ENVIRONMENT_MODIFICATION
            "QT_QPA_FONTDIR=set:$ENV{SystemRoot}/Fonts;PATH=path_list_prepend:${gdal_root}/bin;PATH=path_list_prepend:${qt_bin};OSGEO4W_ROOT=set:${gdal_root};GDAL_DATA=set:${enc_gdal_data};S57_CSV=set:${enc_gdal_data};PROJ_DATA=set:${enc_proj_data};PROJ_LIB=set:${enc_proj_data}")
        # 字形度量和真实 GL 帧缓冲都需要 Windows 窗口系统。
        set_property(TEST native_main_window simulation_ui route_check_ui auto_route_ui route_library_ui route_drag_ui route_point_menu_ui native_overlay native_scene native_marks native_quilt overlay_scene mercator_overlay mercator_quilt viewport_ui depth_ui nav_ui update_ui viewport_residency coverage reference_scene display_reference obstruction_reference nav_portrayal depth_portrayal lookup_engine APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_QPA_PLATFORM=set:windows")
        if(ENC_TEST_OPENCPN_PIXELS)
            set_property(TEST ${enc_pixel_tests} APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_QPA_PLATFORM=set:windows" "QT_OPENGL=set:desktop")
        endif()
    elseif(APPLE OR DEFINED ENV{DISPLAY} OR DEFINED ENV{WAYLAND_DISPLAY})
        # 桌面会话或 Xvfb 下，使用宿主选择的 Qt 平台以便创建真实 GL 上下文。
        set_tests_properties(native_main_window simulation_ui route_check_ui auto_route_ui route_library_ui route_drag_ui route_point_menu_ui native_overlay native_scene native_marks native_quilt overlay_scene mercator_overlay mercator_quilt viewport_ui depth_ui nav_ui update_ui viewport_residency coverage reference_scene display_reference obstruction_reference nav_portrayal depth_portrayal lookup_engine PROPERTIES ENVIRONMENT
            "QT_FORCE_STDERR_LOGGING=1;ENC_CATALOG_CACHE_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/Testing/catalog-cache")
    endif()
    # 进入规划就会读取航线库，所有窗口测试均与实际用户数据隔离。
    set_property(TEST ${enc_test_suites} APPEND PROPERTY ENVIRONMENT
        "ENC_ROUTE_STORE_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/Testing/routes")
endif()
