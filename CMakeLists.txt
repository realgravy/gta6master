cmake_minimum_required(VERSION 3.24)
project(gta6master LANGUAGES C CXX)

include(CTest)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use a Windows x64 toolchain.")
endif()

include(FetchContent)
set(imgui_archive "https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.6")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/imgui-v1.92.6.tar.gz")
    set(imgui_archive "${CMAKE_CURRENT_SOURCE_DIR}/imgui-v1.92.6.tar.gz")
endif()
FetchContent_Declare(imgui
    URL "${imgui_archive}"
    URL_HASH SHA256=5B17C01F69545BDE732B14936D89CE0F508ADB83E8B56FA82448371845172BC3
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
set(minhook_archive "https://codeload.github.com/TsudaKageyu/minhook/tar.gz/refs/tags/v1.3.4")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/minhook-v1.3.4.tar.gz")
    set(minhook_archive "${CMAKE_CURRENT_SOURCE_DIR}/minhook-v1.3.4.tar.gz")
endif()
FetchContent_Declare(minhook
    URL "${minhook_archive}"
    URL_HASH SHA256=1AEBEAE4CA898330C507860ACC2FCA2EB335FE446A3A2B8444C3BF8B2660A14E
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
FetchContent_MakeAvailable(imgui minhook)

set(lua_archive "https://www.lua.org/ftp/lua-5.4.8.tar.gz")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.8.tar.gz")
    set(lua_archive "${CMAKE_CURRENT_SOURCE_DIR}/lua-5.4.8.tar.gz")
endif()
FetchContent_Declare(lua54
    URL "${lua_archive}"
    URL_HASH SHA256=4F18DDAE154E793E46EEAB727C59EF1C0C0C2B744E7B94219710D76F530629AE
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
)
FetchContent_GetProperties(lua54)
if(NOT lua54_POPULATED)
    if(POLICY CMP0169)
        cmake_policy(PUSH)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_Populate(lua54)
    if(POLICY CMP0169)
        cmake_policy(POP)
    endif()
endif()
set(lua54_source_dir "${lua54_SOURCE_DIR}/src")
set(lua54_sources
    lapi.c lcode.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c lmem.c
    lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c ltm.c lundump.c
    lvm.c lzio.c lauxlib.c lbaselib.c lmathlib.c lstrlib.c ltablib.c lutf8lib.c
)
list(TRANSFORM lua54_sources PREPEND "${lua54_source_dir}/")
add_library(lua54 STATIC ${lua54_sources})
target_include_directories(lua54 PUBLIC "${lua54_source_dir}")
set_target_properties(lua54 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
set_property(TARGET lua54 PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(TARGET minhook PROPERTY MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

add_library(gta6master_i18n STATIC src/i18n.cpp)
target_link_libraries(gta6master_i18n PRIVATE advapi32)

execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE gta6master_git_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
string(TIMESTAMP gta6master_build_date "%Y-%m-%d")
if(NOT gta6master_git_version)
    set(gta6master_git_version "unknown")
endif()
add_executable(gta6master_app WIN32 src/loader_gui.cpp)
target_compile_definitions(gta6master_app PRIVATE GTA6MASTER_VERSION="${gta6master_build_date} ${gta6master_git_version}")
set_target_properties(gta6master_app PROPERTIES OUTPUT_NAME gta6master)
target_link_libraries(gta6master_app PRIVATE comctl32 gta6master_i18n)
add_executable(gta6master_cli src/loader.cpp)
set_target_properties(gta6master_cli PROPERTIES OUTPUT_NAME gta6master-cli)
add_library(gta6master_module SHARED src/app.cpp src/native_invoker.cpp src/game_features.cpp src/logger.cpp src/lua_scripts.cpp
    src/process_memory.cpp src/saved_locations.cpp src/world_features.cpp src/trainer_features.cpp src/player_progress.cpp
    src/vehicle_spawn.cpp src/vehicle_pictures.cpp src/focus_lock.cpp src/fault_guard.cpp
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)
set_target_properties(gta6master_module PROPERTIES OUTPUT_NAME gta6master)
target_include_directories(gta6master_module PRIVATE "${imgui_SOURCE_DIR}")
target_link_libraries(gta6master_module PRIVATE d3d11 dxgi dwmapi windowscodecs ole32 shell32 minhook lua54 gta6master_i18n)
if(MINGW)
    set_target_properties(gta6master_module PROPERTIES PREFIX "")
    foreach(target gta6master_module gta6master_app gta6master_cli)
        target_compile_definitions(${target} PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000007)
    endforeach()
    target_link_libraries(gta6master_module PRIVATE uuid d3dcompiler)
    target_link_options(gta6master_app PRIVATE -municode)
    target_link_options(gta6master_cli PRIVATE -municode)
endif()
add_dependencies(gta6master_app gta6master_module)
add_dependencies(gta6master_cli gta6master_module)

if(BUILD_TESTING)
    target_compile_definitions(gta6master_module PRIVATE GTA6MASTER_TESTING=1)
endif()

install(TARGETS gta6master_app gta6master_cli gta6master_module RUNTIME DESTINATION .)
install(FILES README.md README.zh-CN.md 使用说明.txt LICENSE DESTINATION .)
install(FILES analysis/pc-modifier-review.md analysis/pc-config-xrefs.tsv
    analysis/native-analysis-scarlett-1.0.2.1.md
    analysis/menu-feature-comparison.md
    analysis/ps5-feature-port.md analysis/native-handlers-scarlett-1.0.2.1.tsv
    analysis/vehicle-spawn-scarlett.md analysis/weapon-acquisition-scarlett.md
    analysis/ps5-weapon-catalog.csv
    DESTINATION analysis)
install(FILES examples/quick_actions.lua DESTINATION examples)
install(FILES examples/native_invoke.lua DESTINATION examples)
install(FILES examples/position_probe.lua DESTINATION examples)
install(FILES examples/trainer_options.lua DESTINATION examples)
install(FILES "${imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION . RENAME LICENSE-Dear-ImGui.txt)
install(FILES "${minhook_SOURCE_DIR}/LICENSE.txt" DESTINATION . RENAME LICENSE-MinHook.txt)
install(FILES LICENSE-Lua-5.4.txt DESTINATION .)
install(FILES LICENSE-Kerosene.txt DESTINATION .)

if(BUILD_TESTING)
    add_executable(victory-gta6master-test-host WIN32 tests/host.cpp)
    if(MINGW)
        target_link_options(victory-gta6master-test-host PRIVATE -municode)
    endif()
    add_executable(gta6master_native_context_test tests/native_context.cpp)
    target_include_directories(gta6master_native_context_test PRIVATE src)
    add_test(NAME native_call_context_limits COMMAND gta6master_native_context_test)
    add_executable(gta6master_focus_lock_test tests/focus_lock.cpp src/focus_lock.cpp)
    target_include_directories(gta6master_focus_lock_test PRIVATE src)
    target_link_libraries(gta6master_focus_lock_test PRIVATE minhook)
    add_test(NAME focus_lock_filters_only_focus_drain COMMAND gta6master_focus_lock_test)
    add_executable(gta6master_fault_guard_test tests/fault_guard.cpp src/fault_guard.cpp)
    target_include_directories(gta6master_fault_guard_test PRIVATE src)
    add_test(NAME fault_guard_unwinds_before_returning_fault COMMAND gta6master_fault_guard_test)
    add_test(NAME load_menu_and_unload
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.ps1"
            "$<TARGET_FILE:gta6master_cli>" "$<TARGET_FILE:victory-gta6master-test-host>")
    set_tests_properties(load_menu_and_unload PROPERTIES TIMEOUT 80)
    add_test(NAME gui_loader_attach_and_detach
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/gui_smoke.ps1"
            "$<TARGET_FILE:gta6master_app>" "$<TARGET_FILE:gta6master_cli>"
            "$<TARGET_FILE:victory-gta6master-test-host>")
    set_tests_properties(gui_loader_attach_and_detach PROPERTIES TIMEOUT 100)
endif()
