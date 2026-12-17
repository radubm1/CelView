cmake_minimum_required(VERSION 3.16)
project(CelView VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(IMGUI_DIR third_party/imgui)
set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_demo.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_impl_opengl2.cpp
    ${IMGUI_DIR}/imgui_impl_win32.cpp
)

if(NOT WIN32)
    message(FATAL_ERROR "CelView currently supports Windows only (Win32 + OpenGL2 backend).")
endif()

add_executable(celview WIN32
    main.cpp
    sheet.cpp
    macros.cpp
    regression.cpp
    win32_gl.cpp
    ${IMGUI_SOURCES}
)
target_include_directories(celview PRIVATE . ${IMGUI_DIR})
target_link_libraries(celview PRIVATE opengl32 gdi32 dwmapi)

# Headless tests for the formula parser, dependency graph and serialization.
# Links the platform-independent core of ImGui (needed by regression.cpp).
add_executable(celview_tests
    tests/test_sheet.cpp
    sheet.cpp
    bake.cpp
    macros.cpp
    regression.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
)
target_include_directories(celview_tests PRIVATE . ${IMGUI_DIR})
target_link_libraries(celview_tests PRIVATE opengl32 gdi32 dwmapi)

enable_testing()
add_test(NAME sheet_tests COMMAND celview_tests)
