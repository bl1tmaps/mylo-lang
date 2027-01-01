# Mylo's plotting library. The core needs nothing but the C library.
set(MYLO_PLOT_SOURCES mplot.c plot_3d.c plot_axis.c plot_color.c plot_data.c plot_draw.c plot_raster.c plot_view.c)
if(NOT MSVC)
    set(MYLO_PLOT_LIBS m)
endif()

# Linked into mylo, so scripts in this build run without a shared library.
add_library(mylo_plot OBJECT ${MYLO_PLOT_SOURCES})
target_include_directories(mylo_plot PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mylo_plot PUBLIC ${MYLO_PLOT_LIBS})

# For `import native` from a mylo built without it: plot.so, or plot.dll on Windows.
add_library(mylo_plot_shared SHARED ${MYLO_PLOT_SOURCES})
set_target_properties(mylo_plot_shared PROPERTIES OUTPUT_NAME plot PREFIX "")
if(NOT WIN32)
    set_target_properties(mylo_plot_shared PROPERTIES SUFFIX ".so")
endif()
target_link_libraries(mylo_plot_shared PRIVATE ${MYLO_PLOT_LIBS})

foreach(target mylo_plot mylo_plot_shared)
    set_target_properties(${target} PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
    # Drawing is slow without optimisation, so it's on even in builds that don't ask for it.
    if(NOT MSVC AND NOT CMAKE_BUILD_TYPE)
        target_compile_options(${target} PRIVATE -O2)
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endforeach()

# The Dear ImGui viewer, which shares the IDE's backend and the raylib module's raylib. Like
# PixelWindow's library, it goes beside its .mylo file, where `import native` looks.
if(TARGET raylib)
    enable_language(CXX)
    set(MYLO_IDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../ide)
    add_library(mylo_plot_imgui SHARED plot_imgui.cpp
        ${MYLO_IDE_DIR}/src/imgui_impl_raylib.cpp
        ${MYLO_IDE_DIR}/third_party/imgui/imgui.cpp
        ${MYLO_IDE_DIR}/third_party/imgui/imgui_draw.cpp
        ${MYLO_IDE_DIR}/third_party/imgui/imgui_tables.cpp
        ${MYLO_IDE_DIR}/third_party/imgui/imgui_widgets.cpp
    )
    set_target_properties(mylo_plot_imgui PROPERTIES OUTPUT_NAME plot_imgui PREFIX ""
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_VISIBILITY_PRESET hidden
        LIBRARY_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_SOURCE_DIR}>
        RUNTIME_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_SOURCE_DIR}>
    )
    if(NOT WIN32)
        set_target_properties(mylo_plot_imgui PROPERTIES SUFFIX ".so")
    endif()
    target_include_directories(mylo_plot_imgui PRIVATE ${MYLO_IDE_DIR}/src ${MYLO_IDE_DIR}/third_party/imgui)
    target_link_libraries(mylo_plot_imgui PRIVATE raylib)
    if(APPLE)
        target_link_libraries(mylo_plot_imgui PRIVATE "-framework Cocoa" "-framework IOKit" "-framework CoreVideo")
    endif()
endif()

# Tests: the core by itself, the Figure type from Mylo, and every demo with its window left closed.
add_executable(plot_tests tests/test_plot.c)
set_target_properties(plot_tests PROPERTIES C_STANDARD 11)
target_link_libraries(plot_tests PRIVATE mylo_plot)
if(MSVC)
    target_compile_options(plot_tests PRIVATE /utf-8)
    target_compile_definitions(plot_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
add_test(NAME plot_core COMMAND plot_tests WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

add_test(NAME plot_mylo COMMAND mylo ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_plot.mylo WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(plot_mylo PROPERTIES ENVIRONMENT MYLO_PLOT_HEADLESS=1 PASS_REGULAR_EXPRESSION "All [0-9]+ plot checks passed")

file(GLOB MYLO_PLOT_DEMOS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/demos CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/demos/*.mylo)
foreach(demo ${MYLO_PLOT_DEMOS})
    get_filename_component(name ${demo} NAME_WE)
    if(name STREQUAL "imgui" AND NOT TARGET mylo_plot_imgui)
        continue()
    endif()
    add_test(NAME plot_demo_${name} COMMAND mylo ${CMAKE_CURRENT_SOURCE_DIR}/demos/${demo} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(plot_demo_${name} PROPERTIES ENVIRONMENT MYLO_PLOT_HEADLESS=1 FAIL_REGULAR_EXPRESSION "\\[Plot\\];Error")
endforeach()
