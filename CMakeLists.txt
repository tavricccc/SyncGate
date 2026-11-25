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
