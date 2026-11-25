cmake_minimum_required(VERSION 3.20)
project(FreeSyncWhitelist CXX RC)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(ADLX_ROOT "R:/adlx/src" CACHE PATH "Checkout of the official ADLX SDK")
add_executable(fspoc poc/main.cpp
  ${ADLX_ROOT}/SDK/ADLXHelper/Windows/Cpp/ADLXHelper.cpp
  ${ADLX_ROOT}/SDK/Platform/Windows/WinAPIs.cpp)
target_include_directories(fspoc PRIVATE ${ADLX_ROOT})
target_compile_features(fspoc PRIVATE cxx_std_20)
target_compile_options(fspoc PRIVATE /W4 /utf-8)
target_compile_definitions(fspoc PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(fspoc PRIVATE dxgi user32)
set_property(TARGET fspoc PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")

add_executable(vrrgame poc/vrrgame.cpp)
target_compile_features(vrrgame PRIVATE cxx_std_20)
target_compile_options(vrrgame PRIVATE /W4 /utf-8)
target_compile_definitions(vrrgame PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(vrrgame PRIVATE d3d11 dxgi user32)
set_property(TARGET vrrgame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")

add_executable(FreeSyncWhitelist WIN32 src/main.cpp src/core.cpp src/freesync.cpp src/ui.cpp res/app.rc res/app.manifest
  ${ADLX_ROOT}/SDK/ADLXHelper/Windows/Cpp/ADLXHelper.cpp
  ${ADLX_ROOT}/SDK/Platform/Windows/WinAPIs.cpp)
target_include_directories(FreeSyncWhitelist PRIVATE ${ADLX_ROOT})
target_compile_features(FreeSyncWhitelist PRIVATE cxx_std_20)
target_compile_options(FreeSyncWhitelist PRIVATE /W4 /utf-8)
target_compile_definitions(FreeSyncWhitelist PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(FreeSyncWhitelist PRIVATE user32 shell32 ole32 d2d1 dwrite windowscodecs dwmapi version comdlg32 comctl32 advapi32)

enable_testing()
add_executable(core_test tests/core_test.cpp src/core.cpp)
target_compile_features(core_test PRIVATE cxx_std_20)
target_compile_options(core_test PRIVATE /W4 /utf-8)
target_compile_definitions(core_test PRIVATE UNICODE _UNICODE NOMINMAX)
add_test(NAME core COMMAND core_test)

configure_file(setup/setup.rc.in setup.rc.gen @ONLY)
file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/$<CONFIG>/setup.rc INPUT ${CMAKE_BINARY_DIR}/setup.rc.gen)
# Compiled explicitly so the embedded app is never stale.
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/setup.res
  COMMAND ${CMAKE_RC_COMPILER} /nologo /fo ${CMAKE_BINARY_DIR}/setup.res ${CMAKE_BINARY_DIR}/$<CONFIG>/setup.rc
  DEPENDS FreeSyncWhitelist $<TARGET_FILE:FreeSyncWhitelist> ${CMAKE_BINARY_DIR}/setup.rc.gen)
add_executable(FreeSyncWhitelistSetup WIN32 setup/setup.cpp res/app.manifest ${CMAKE_BINARY_DIR}/setup.res)
target_compile_features(FreeSyncWhitelistSetup PRIVATE cxx_std_20)
target_compile_options(FreeSyncWhitelistSetup PRIVATE /W4 /utf-8)
target_compile_definitions(FreeSyncWhitelistSetup PRIVATE UNICODE _UNICODE NOMINMAX APP_VERSION="1.0.0")
target_link_libraries(FreeSyncWhitelistSetup PRIVATE user32 shell32 ole32 advapi32 comctl32 ${CMAKE_BINARY_DIR}/setup.res)
set_property(TARGET FreeSyncWhitelistSetup APPEND PROPERTY LINK_DEPENDS ${CMAKE_BINARY_DIR}/setup.res)
