cmake_minimum_required(VERSION 3.13..3.24)
project(mangetsu LANGUAGES C CXX VERSION 1.0.0)

set(CMAKE_DISABLE_IN_SOURCE_BUILD ON)
set(CMAKE_DISABLE_SOURCE_CHANGES ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_VERBOSE_MAKEFILE ON)
set(CMAKE_COLOR_MAKEFILE ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME "core")

if ("${CMAKE_SOURCE_DIR}" STREQUAL "${CMAKE_BINARY_DIR}")
  message(SEND_ERROR "In-source builds are not allowed.")
endif ()
#
# Specify whether to build the GUI or not
#
option(BUILD_GUI "Build GUI programs [default: OFF]" OFF)
#
# Windows builds are statically linked to external libraries by default.
#
if(WIN32)
    option(LINK_STATIC_EXES "Link executables statically [default: ON]" ON)
else()
    option(LINK_STATIC_EXES "Link executables statically [default: OFF]" OFF)
endif()
#
# Internal libraries for CLI programs are built statically by default;
# this is overridable by supplying this option, but needs further testing.
# Note, libraries used by GUI programs are *always* built statically.
#
option(BUILD_SHARED_LIBS "Build shared libraries [default: OFF]" OFF)
#
# Set default target to "Release".
# src: https://www.kitware.com/cmake-and-the-default-build-type/
#
set(default_build_type "Release")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  message(STATUS
    "Setting build type to '${default_build_type}' as none was specified.")
  set(CMAKE_BUILD_TYPE "${default_build_type}" CACHE
      STRING "Choose the type of build." FORCE)
  # Set the possible values of build type for cmake-gui
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
    "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()
#
# GCC Compiler options for...
#
# ...all targets
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas
    -Werror -Wno-error=unused-variable -Wno-error=unused-but-set-variable
    -Wno-error=pragmas -Wno-error=unused-local-typedefs)
# ...debug only
if(CMAKE_BUILD_TYPE MATCHES "^([D|d][E|e][B|b][U|u][G|g])$")
  add_compile_options(-gdwarf-4 -g3 -g -O0 -no-pie -fno-omit-frame-pointer)
  if(NOT WIN32) # possibly too coarse a guard
     add_link_options("-Wl,--export-dynamic")     # ELF executables
  else()
     add_link_options("-Wl,--export-all-symbols") # PE executables
  endif()
endif()
# ...release only (probably doesn't hurt for MinSizeRel and RelWithDebInfo too)
if(CMAKE_BUILD_TYPE MATCHES "([R|r][E|e][L|l]|[E|e][A|a][S|s][E|e])")
  add_compile_options(-fpie)
endif()
#
# Set large file support options for both platforms
#
if(WIN32)
    add_compile_definitions(_FILE_OFFSET_BITS=64)
else()
    add_compile_definitions(_LARGEFILE_SOURCE _LARGEFILE64_SOURCE
                            _FILE_OFFSET_BITS=64)
endif()
#
# Linker options for static and shared builds.
#
if(LINK_STATIC_EXES)
  if(MINGW)
    add_link_options(-static)
  else()
    add_link_options(-static-pie)
  endif()
else()
  add_link_options(-pie)
endif()
#
# External dependencies
#
find_path(IMAGEQUANT_INCLUDE_DIRS libimagequant.h)
find_library(IMAGEQUANT_LIBRARIES NAMES imagequant)
if(IMAGEQUANT_INCLUDE_DIRS AND IMAGEQUANT_LIBRARIES)
  add_library(quant INTERFACE)
  target_include_directories(quant INTERFACE ${IMAGEQUANT_INCLUDE_DIRS})
  target_link_libraries(quant INTERFACE ${IMAGEQUANT_LIBRARIES})
else()
  message(FATAL_ERROR "libimagequant not found.")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(PNG REQUIRED libpng)
#
# Add libraries
#
find_library(STDCXXFS_LIB NAMES stdc++fs)
add_library(mg_filesystem INTERFACE)
if(STDCXXFS_LIB)
  target_link_libraries(mg_filesystem INTERFACE ${STDCXXFS_LIB})
endif()

add_library(mg_util
  src/util/fs.cpp
  src/util/encoding.cpp
)
set_target_properties(mg_util
    PROPERTIES POSITION_INDEPENDENT_CODE ON
)
target_include_directories(mg_util PUBLIC
    ${CMAKE_SOURCE_DIR}/include
)

add_library(mg_data
  src/data/mzp.cpp
  src/data/mzx.cpp
  src/data/mrg.cpp
  src/data/nam.cpp
  src/data/nxx.cpp
  src/data/hfa.cpp
  src/data/offsets_table.cpp
  src/data/hep.cpp
  src/data/quantize.cpp
  src/data/mzpimage.cpp
  src/data/bitstream.cpp
  src/data/cbg.cpp
  src/data/lenzu.cpp
  src/data/ccit.cpp
  src/data/bntx.cpp
)
target_include_directories(mg_data PUBLIC
    ${CMAKE_SOURCE_DIR}/include
)
target_link_libraries(mg_data PUBLIC
    z
    mg_util
)
set_target_properties(mg_data
    PROPERTIES POSITION_INDEPENDENT_CODE ON
)

add_library(mg_sha256 STATIC
    vendor/tiny-sha256/sha256.c
)
target_include_directories(mg_sha256 PUBLIC
    ${CMAKE_SOURCE_DIR}/vendor/tiny-sha256
)

if(MINGW)
  if(LINK_STATIC_EXES)
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a" ".lib")
  endif()
  find_path(MMAN_INCLUDE_DIRS sys/mman.h)
  find_library(MMAN_LIBRARIES NAMES mman)

  if(NOT (MMAN_INCLUDE_DIRS AND MMAN_LIBRARIES))
    message(FATAL_ERROR
      "mman-win32 not found. Install with: "
      "pacman -S mingw-w64-ucrt-x86_64-mman-win32  "
      "# or mingw-w64-x86_64-mman-win32")
  endif()

  add_library(mman_win32 INTERFACE IMPORTED)
  set_target_properties(mman_win32 PROPERTIES
      INTERFACE_INCLUDE_DIRECTORIES "${MMAN_INCLUDE_DIRS}"
      INTERFACE_LINK_LIBRARIES "${MMAN_LIBRARIES}"
  )

  target_link_libraries(mg_util PRIVATE mman_win32)
endif()

#
# Add GUI libs and exe(s); put behind a build flag so that people
# don't need to mess with dependencies as much by default
#
if(BUILD_GUI)
  # OpenGL
  include(FindOpenGL)

  # Glfw for windowing
  find_package(PkgConfig)
  pkg_check_modules(PC_LIBGLFW REQUIRED glfw3)
  add_library(imgui
      STATIC
      vendor/imgui/imgui.cpp
      vendor/imgui/imgui_draw.cpp
      vendor/imgui/imgui_impl_glfw.cpp
      vendor/imgui/imgui_impl_opengl2.cpp
      vendor/imgui/imgui_tables.cpp
      vendor/imgui/imgui_widgets.cpp
  )
  set_target_properties(imgui
      PROPERTIES POSITION_INDEPENDENT_CODE ON
  )
  target_include_directories(imgui PUBLIC
      ${CMAKE_SOURCE_DIR}/vendor/gnu
      ${CMAKE_SOURCE_DIR}/vendor/imgui
      ${OPENGL_INCLUDE_DIRS}
      ${PC_LIBGLFW_INCLUDE_DIRS}
  )
  target_link_libraries(imgui PUBLIC
      ${OPENGL_LIBRARIES}
      ${PC_LIBGLFW_LIBRARIES}
  )
  #
  # Add GUI programs
  #
  add_executable(data_explorer
      src/tools/data_explorer.cpp
  )
  target_link_libraries(data_explorer PRIVATE
      mg_data
      imgui
      mg_filesystem
  )
endif(BUILD_GUI)
#
# Add CLI programs
#
add_executable(nxx_decompress
    src/tools/nxx_decompress.cpp
)
target_link_libraries(nxx_decompress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(nxgx_compress
    src/tools/nxgx_compress.cpp
)
target_link_libraries(nxgx_compress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(nxcx_compress
    src/tools/nxcx_compress.cpp
)
target_link_libraries(nxcx_compress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzx_decompress
    src/tools/mzx_decompress.cpp
)
target_link_libraries(mzx_decompress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzx_compress
    src/tools/mzx_compress.cpp
)
target_link_libraries(mzx_compress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzp_info
    src/tools/mzp_info.cpp
)
target_link_libraries(mzp_info PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzp_extract
    src/tools/mzp_extract.cpp
)
target_link_libraries(mzp_extract PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzp_compress
    src/tools/mzp_compress.cpp
)
target_link_libraries(mzp_compress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzp_localize
    src/tools/mzp_localize.cpp
)
target_link_libraries(mzp_localize PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mzpimg_extract
    src/tools/mzpimg_extract.cpp
)
target_include_directories(mzpimg_extract PRIVATE
    ${PNG_INCLUDE_DIRS}
)
target_link_libraries(mzpimg_extract PRIVATE
    mg_data
    mg_filesystem
    ${PNG_LIBRARIES}
    quant
)

add_executable(mzpimg_compress
    src/tools/mzpimg_compress.cpp
)
target_include_directories(mzpimg_compress PRIVATE
    ${PNG_INCLUDE_DIRS}
)
target_link_libraries(mzpimg_compress PRIVATE
    mg_data
    mg_filesystem
    ${PNG_LIBRARIES}
    quant
)

add_executable(nam_read
    src/tools/nam_read.cpp
)
target_link_libraries(nam_read PRIVATE
    mg_data
    mg_filesystem
)

add_executable(script_text_to_content_json
    src/tools/script_text_to_content_json.cpp
)
target_include_directories(script_text_to_content_json PRIVATE
    ${CMAKE_SOURCE_DIR}/vendor/json
)
target_link_libraries(script_text_to_content_json PRIVATE
    mg_data
    mg_filesystem
    mg_sha256
)

add_executable(repack_script_text_translation
    src/tools/repack_script_text_translation.cpp
)
target_include_directories(repack_script_text_translation PRIVATE
    ${CMAKE_SOURCE_DIR}/vendor/json
)
target_link_libraries(repack_script_text_translation PRIVATE
    mg_data
    mg_filesystem
    mg_sha256
)

add_executable(mrg_extract
    src/tools/mrg_extract.cpp
)
target_link_libraries(mrg_extract PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mrg_pack
    src/tools/mrg_pack.cpp
)
target_link_libraries(mrg_pack PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mrg_info
    src/tools/mrg_info.cpp
)
target_link_libraries(mrg_info PRIVATE
    mg_data
    mg_filesystem
)

add_executable(mrg_replace
    src/tools/mrg_replace.cpp
)
target_link_libraries(mrg_replace PRIVATE
    mg_data
    mg_filesystem
)

add_executable(hfa_extract
    src/tools/hfa_extract.cpp
)
target_link_libraries(hfa_extract PRIVATE
    mg_data
    mg_filesystem
)

add_executable(cbg_convert
    src/tools/cbg_convert.cpp
)
target_include_directories(cbg_convert PRIVATE
    ${PNG_INCLUDE_DIRS}
)
target_link_libraries(cbg_convert PRIVATE
    mg_data
    mg_filesystem
    ${PNG_LIBRARIES}
)

add_executable(lenzu_decompress
    src/tools/lenzu_decompress.cpp
)
target_link_libraries(lenzu_decompress PRIVATE
    mg_data
    mg_filesystem
)

add_executable(ccit_convert
    src/tools/ccit_convert.cpp
)
target_link_libraries(ccit_convert PRIVATE
    mg_data
    mg_filesystem
)

add_executable(bntx_extract
    src/tools/bntx_extract.cpp
)
target_link_libraries(bntx_extract
    mg_data
    mg_filesystem
)

add_executable(bntx_replace
    src/tools/bntx_replace.cpp
)
target_link_libraries(bntx_replace
    mg_data
    mg_filesystem
)

add_executable(mangetsu_tools
    src/tools/mangetsu_tools.cpp
)
target_include_directories(mangetsu_tools PRIVATE
    ${PNG_INCLUDE_DIRS}
)
target_link_libraries(mangetsu_tools PRIVATE
    mg_data
    mg_filesystem
    ${PNG_LIBRARIES}
    quant
)

include(cmake/Install.cmake) # installation configuration
