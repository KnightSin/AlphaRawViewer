# Match the source archives and SHA-256 digests in tools/build.ps1.
include(FetchContent)
include(ExternalProject)
FetchContent_Declare(libraw
  DOWNLOAD_DIR "${CMAKE_CURRENT_BINARY_DIR}/archives"
  DOWNLOAD_NAME LibRaw-202611-source.zip
  URL https://codeload.github.com/LibRaw/LibRaw/zip/4d9bd21acdf328c23479d71417e74c61def00040
  URL_HASH SHA256=180c1985c359293c0fc552c45e9bd15dc549d945a5a6be15304a92cb9894d966
  SOURCE_SUBDIR src)
FetchContent_Declare(lcms
  URL https://codeload.github.com/mm2/Little-CMS/zip/refs/tags/lcms2.17
  URL_HASH SHA256=59db0fccb2006e4fd3e19b7f4c30086ac8d8a1ef201f3605b90d772a1c2b40b8
  SOURCE_SUBDIR src)
FetchContent_MakeAvailable(libraw lcms)
file(GLOB_RECURSE raw_sources "${libraw_SOURCE_DIR}/src/*.cpp")
list(FILTER raw_sources EXCLUDE REGEX "_ph[.]cpp$")
add_library(raw SHARED ${raw_sources})
# Keep multiply/add rounding consistent with the Windows pixel references.
target_compile_options(raw PRIVATE -ffp-contract=off)
target_include_directories(raw SYSTEM PUBLIC "${libraw_SOURCE_DIR}")
file(GLOB cms_sources "${lcms_SOURCE_DIR}/src/*.c")
add_library(cms STATIC ${cms_sources})
target_include_directories(cms SYSTEM PUBLIC "${lcms_SOURCE_DIR}/include")

# libjpeg-turbo requires a standalone CMake build.
set(jpeg_binary "${CMAKE_CURRENT_BINARY_DIR}/jpeg")
ExternalProject_Add(jpeg_project
  URL https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/zip/refs/tags/3.2.2
  URL_HASH SHA256=fc8a5f329110052a1661528541e96dc4d77fcd9b0d02df32d679433b7a077ffa
  BINARY_DIR "${jpeg_binary}"
  CMAKE_ARGS "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
    -DCMAKE_BUILD_TYPE=Release -DENABLE_SHARED=OFF -DENABLE_STATIC=ON
    -DWITH_TOOLS=OFF -DWITH_SIMD=ON -DREQUIRE_SIMD=ON
  BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target turbojpeg-static --parallel 2
  BUILD_BYPRODUCTS "${jpeg_binary}/libturbojpeg.a"
  INSTALL_COMMAND "")
ExternalProject_Get_Property(jpeg_project SOURCE_DIR)
add_library(turbo INTERFACE)
add_dependencies(turbo jpeg_project)
target_include_directories(turbo SYSTEM INTERFACE "${SOURCE_DIR}/src")
target_link_libraries(turbo INTERFACE "${jpeg_binary}/libturbojpeg.a")

add_library(alpha_decode STATIC ../src/cameras.cpp ../src/metadata.cpp ../src/decode.cpp)
target_link_libraries(alpha_decode PUBLIC alpha_core PRIVATE raw cms turbo)
