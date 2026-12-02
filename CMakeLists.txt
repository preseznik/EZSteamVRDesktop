cmake_minimum_required(VERSION 3.20)
project(EZSteamVRDesktopView LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "EZSteamVRDesktopView is x64 only")
endif()

set(OPENVR_DIR ${CMAKE_SOURCE_DIR}/.deps/openvr)
if(NOT EXISTS ${OPENVR_DIR}/headers/openvr.h)
  message(FATAL_ERROR "OpenVR SDK missing: run tools/build.ps1, which fetches it into .deps/openvr")
endif()

add_executable(EZSteamVRDesktopView WIN32 src/main.cpp src/settings_window.cpp src/app.rc
  src/EZSteamVRDesktopView.manifest)
target_include_directories(EZSteamVRDesktopView PRIVATE ${OPENVR_DIR}/headers)
target_compile_definitions(EZSteamVRDesktopView PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(EZSteamVRDesktopView PRIVATE /W4 /permissive- /utf-8)
target_link_libraries(EZSteamVRDesktopView PRIVATE ${OPENVR_DIR}/lib/win64/openvr_api.lib d3d11 dxgi d3dcompiler comctl32)
set_target_properties(EZSteamVRDesktopView PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin$<$<CONFIG:Debug>:/debug>")

# Test helper: a minimal VR game, to check the panel hides while one runs.
add_executable(scene_probe tests/scene_probe.cpp)
target_include_directories(scene_probe PRIVATE ${OPENVR_DIR}/headers)
target_compile_definitions(scene_probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(scene_probe PRIVATE ${OPENVR_DIR}/lib/win64/openvr_api.lib d3d11)
set_target_properties(scene_probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
add_custom_command(TARGET scene_probe POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OPENVR_DIR}/bin/win64/openvr_api.dll $<TARGET_FILE_DIR:scene_probe>)

add_custom_command(TARGET EZSteamVRDesktopView POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OPENVR_DIR}/bin/win64/openvr_api.dll $<TARGET_FILE_DIR:EZSteamVRDesktopView>
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/EZSteamVRDesktopView.vrmanifest $<TARGET_FILE_DIR:EZSteamVRDesktopView>
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OPENVR_DIR}/LICENSE $<TARGET_FILE_DIR:EZSteamVRDesktopView>/openvr_LICENSE.txt)
