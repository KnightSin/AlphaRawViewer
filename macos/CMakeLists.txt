cmake_minimum_required(VERSION 3.24)
set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "Minimum macOS version")
project(AlphaRawViewerMac LANGUAGES C CXX OBJCXX)
if(NOT APPLE OR NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  message(FATAL_ERROR "Build this target on macOS. Use the repository root on Windows.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_EXTENSIONS OFF)
add_compile_options("$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")

add_library(alpha_core STATIC platform.mm ../src/core.cpp ../src/selection.cpp)
target_include_directories(alpha_core PUBLIC ../src)
target_link_libraries(alpha_core PUBLIC "-framework Foundation")

enable_testing()
add_executable(selection_tests ../tests/selection_tests.cpp)
target_link_libraries(selection_tests PRIVATE alpha_core)
add_test(NAME selection COMMAND selection_tests)
add_executable(platform_tests platform_tests.cpp)
target_link_libraries(platform_tests PRIVATE alpha_core)
add_test(NAME platform COMMAND platform_tests)

include(codecs.cmake)
# Always use the macOS SDK's libxml2, including arm64 builds on Intel.
execute_process(COMMAND xcrun --sdk macosx --show-sdk-path OUTPUT_VARIABLE sdk
                OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
add_library(alpha_marks STATIC ratings.cpp xmp_packet.cpp xmp_file.cpp)
target_include_directories(alpha_marks SYSTEM PRIVATE "${sdk}/usr/include/libxml2")
target_link_libraries(alpha_marks PUBLIC alpha_core PRIVATE xml2)
add_library(alpha_browser STATIC browser.cpp review.cpp ../src/loader.cpp)
target_link_libraries(alpha_browser PUBLIC alpha_decode alpha_marks)
add_executable(review_tests review_tests.cpp)
target_link_libraries(review_tests PRIVATE alpha_browser)
add_test(NAME marks_and_filters COMMAND review_tests)
add_executable(xmp_tests xmp_tests.cpp)
target_link_libraries(xmp_tests PRIVATE alpha_marks)
add_test(NAME xmp_roundtrip COMMAND xmp_tests)
add_executable(jpeg_tests jpeg_tests.cpp)
target_link_libraries(jpeg_tests PRIVATE alpha_browser turbo)
add_test(NAME jpeg COMMAND jpeg_tests)
add_test(NAME continuous COMMAND jpeg_tests --continuous)
set_tests_properties(continuous PROPERTIES TIMEOUT 60)

set(ALPHA_SAMPLES "" CACHE PATH "Directory of verified RAW samples from macos/samples.sh")
if(ALPHA_SAMPLES)
  add_executable(raw_tests raw_tests.cpp)
  target_link_libraries(raw_tests PRIVATE alpha_decode)
  add_test(NAME nikon_nef COMMAND raw_tests "${ALPHA_SAMPLES}/iss030e122639.NEF")
  add_test(NAME canon_cr3 COMMAND raw_tests "${ALPHA_SAMPLES}/IMG_0483_craw.CR3")
  set_tests_properties(nikon_nef canon_cr3 PROPERTIES LABELS capture)
endif()

add_library(alpha_metal STATIC renderer.mm)
target_link_libraries(alpha_metal PUBLIC alpha_core "-framework Metal" "-framework QuartzCore")

add_executable(browser_tests browser_tests.cpp)
target_link_libraries(browser_tests PRIVATE alpha_browser)
add_test(NAME viewport COMMAND browser_tests)
if(ALPHA_SAMPLES)
  add_test(NAME navigation COMMAND browser_tests "${ALPHA_SAMPLES}")
  add_test(NAME grid_and_pair COMMAND browser_tests "${ALPHA_SAMPLES}" --gallery)
  set_tests_properties(navigation grid_and_pair PROPERTIES LABELS capture TIMEOUT 90)
endif()
add_executable(metal_tests metal_tests.mm)
target_link_libraries(metal_tests PRIVATE alpha_metal)
add_test(NAME metal_pixels COMMAND metal_tests)
set_tests_properties(metal_pixels PROPERTIES SKIP_RETURN_CODE 77)

find_program(PYTHON3 python3 REQUIRED)
# Build v3.2.0's C++ controls against a platform adapter. All generated
# materials stay under the build root. No source checkout is ever rewritten.
set(shared_ui "${CMAKE_CURRENT_BINARY_DIR}/shared-ui")
set(stock_inputs version_badge.hpp ui.hpp view.cpp icons.cpp region_ui.cpp collection.cpp
    sidebar.cpp graphics.hpp workspace.hpp color.hpp color.cpp)
list(TRANSFORM stock_inputs PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/../src/")
set(import_ui "${CMAKE_CURRENT_SOURCE_DIR}/ui/share.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${stock_inputs} "${import_ui}")
execute_process(COMMAND "${PYTHON3}" -B "${import_ui}" --out "${shared_ui}"
                COMMAND_ERROR_IS_FATAL ANY)
add_library(alpha_color STATIC "${shared_ui}/release_color.cpp")
target_include_directories(alpha_color PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(alpha_color PUBLIC alpha_core PRIVATE cms)
target_link_libraries(metal_tests PRIVATE alpha_color)
target_include_directories(alpha_browser PRIVATE "${shared_ui}")
add_library(alpha_desktop STATIC ui/desktop.cpp)
target_include_directories(alpha_desktop PUBLIC "${shared_ui}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(alpha_desktop PUBLIC alpha_browser alpha_color)
add_executable(desktop_tests ui/tests.cpp)
target_link_libraries(desktop_tests PRIVATE alpha_desktop)
add_test(NAME desktop_ui COMMAND desktop_tests)

set(icon "${CMAKE_CURRENT_BINARY_DIR}/AppIcon.icns")
add_custom_command(OUTPUT "${icon}"
  COMMAND "${PYTHON3}" "${CMAKE_CURRENT_SOURCE_DIR}/icon.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/../src/app.ico" "${icon}"
  DEPENDS icon.py ../src/app.ico VERBATIM)
set_source_files_properties("${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_library(alpha_backing STATIC backing.mm)
target_link_libraries(alpha_backing PUBLIC "-framework AppKit" "-framework CoreGraphics"
  "-framework IOSurface" "-framework QuartzCore")
add_executable(backing_tests backing_tests.mm)
target_link_libraries(backing_tests PRIVATE alpha_backing)
add_test(NAME window_backing COMMAND backing_tests)
add_executable(opening_tests opening_tests.cpp)
add_test(NAME window_opening COMMAND opening_tests)

add_executable(AlphaRawViewer MACOSX_BUNDLE main.mm viewer.mm chrome.mm review_controls.mm "${icon}")
target_link_libraries(AlphaRawViewer PRIVATE alpha_desktop alpha_metal alpha_backing
  "-framework AppKit" "-framework MetalKit" "-framework UniformTypeIdentifiers" "-framework CoreGraphics")
set_target_properties(AlphaRawViewer PROPERTIES
  OUTPUT_NAME "Alpha RAW Viewer"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "@executable_path/../Frameworks")

set(bundle "$<TARGET_BUNDLE_DIR:AlphaRawViewer>")
add_custom_command(TARGET AlphaRawViewer POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${bundle}/Contents/Frameworks"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:raw>" "${bundle}/Contents/Frameworks/libraw.dylib"
  COMMAND /usr/bin/codesign --force --sign - --timestamp=none "${bundle}/Contents/Frameworks/libraw.dylib"
  COMMAND /usr/bin/codesign --force --sign - --timestamp=none "${bundle}"
  VERBATIM)

# Give the two benchmarks the same build graph, process name and driver.
# Only the viewer sources and the directory containing the executable differ.
function(add_viewer_benchmark target root)
  set(gui "${root}/macos")
  add_executable(${target} EXCLUDE_FROM_ALL perf/mac.mm "${gui}/chrome.mm"
    "${gui}/renderer.mm" "${gui}/browser.cpp" "${root}/src/loader.cpp")
  if(EXISTS "${gui}/backing.mm")
    target_sources(${target} PRIVATE "${gui}/backing.mm")
    target_link_libraries(${target} PRIVATE "-framework IOSurface")
  endif()
  if(EXISTS "${gui}/ui/desktop.cpp")
    target_link_libraries(${target} PRIVATE alpha_desktop)
  endif()
  if(EXISTS "${gui}/review.cpp")
    target_sources(${target} PRIVATE "${gui}/review.cpp" "${gui}/review_controls.mm")
    target_link_libraries(${target} PRIVATE alpha_marks)
  endif()
  target_include_directories(${target} PRIVATE "${gui}" "${root}/src")
  target_link_libraries(${target} PRIVATE alpha_decode "-framework Metal" "-framework QuartzCore"
    "-framework AppKit" "-framework MetalKit" "-framework UniformTypeIdentifiers" "-framework CoreGraphics")
  set_target_properties(${target} PROPERTIES OUTPUT_NAME "AlphaBench"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${target}")
endfunction()

add_viewer_benchmark(viewer_perf "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(ALPHA_REFERENCE "" CACHE PATH "Optional checkout for paired benchmarks")
if(ALPHA_REFERENCE AND EXISTS "${ALPHA_REFERENCE}/macos/viewer.mm")
  add_viewer_benchmark(viewer_ref "${ALPHA_REFERENCE}")
  if(EXISTS "${ALPHA_REFERENCE}/macos/perf/trace.hpp")
    add_viewer_benchmark(viewer_trace_ref "${ALPHA_REFERENCE}")
    target_compile_definitions(viewer_trace_ref PRIVATE ALPHA_TRACE=1 ALPHA_REF_TRACE=1)
  endif()
endif()

set(ALPHA_PRIOR "" CACHE PATH "Second reference for the first-preview regression check")
if(ALPHA_PRIOR AND EXISTS "${ALPHA_PRIOR}/macos/viewer.mm")
  add_viewer_benchmark(viewer_prior "${ALPHA_PRIOR}")
endif()

add_viewer_benchmark(viewer_trace "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_definitions(viewer_trace PRIVATE ALPHA_TRACE=1)
# Main-thread counts only. Reference builds have no such notification paths.
foreach(bench IN ITEMS viewer_perf viewer_trace)
  target_compile_definitions(${bench} PRIVATE ALPHA_METAL_COUNTS=1)
endforeach()
