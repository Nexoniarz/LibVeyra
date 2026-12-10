cmake_minimum_required(VERSION 3.20)
# Versions are YY.MM.VV[.HH]: year, month, the release in that month, and an optional hotfix / patch, each two
# digits (26.12.01, 26.12.01.02). The shared library's ABI number is separate: bump VEYRA_ABI when the C API or
# the exported C++ classes change incompatibly, so hosts keep working across dated releases.
project(LibVeyra VERSION 26.12.02.01 LANGUAGES C CXX)
set(VEYRA_ABI 0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(GNUInstallDirs)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# warnings are errors only when asked (LibVeyra's own CI does): a newer compiler's new warning must not break
# someone else's build
option(VEYRA_WERROR "treat compiler warnings as errors" OFF)
if(MSVC)
  set(VEYRA_WARNINGS /W3 /permissive- /Zc:__cplusplus)
  if(VEYRA_WERROR)
    list(APPEND VEYRA_WARNINGS /WX)
  endif()
else()
  set(VEYRA_WARNINGS -Wall -Wextra)
  if(VEYRA_WERROR)
    list(APPEND VEYRA_WARNINGS -Werror)
  endif()
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # GCC 15 reports libstdc++'s own sized delete in inlined containers (a false positive)
    list(APPEND VEYRA_WARNINGS -Wno-free-nonheap-object)
  endif()
endif()
option(VEYRA_SANITIZE "build everything with ASan and UBSan" OFF)
# a static library by default; -DBUILD_SHARED_LIBS=ON builds libveyra_css.so (versioned, so hosts pick up updates)
option(BUILD_SHARED_LIBS "build LibVeyra as a shared library" OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(VEYRA_TOP_LEVEL ON)
else()
  set(VEYRA_TOP_LEVEL OFF)
endif()
option(VEYRA_BUILD_TESTS "build the tests, benchmarks and the WPT runner" ${VEYRA_TOP_LEVEL})
option(VEYRA_INSTALL "generate the install rules" ${VEYRA_TOP_LEVEL})
if(VEYRA_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -g)
  add_link_options(-fsanitize=address,undefined)
endif()

# The engine library: every source under engine/css/src.
# (see docs/architecture.md).
add_library(veyra_css
  engine/css/src/values/keywords.gen.cc
  engine/css/src/properties/properties.gen.cc
  engine/css/src/parser/tokenizer.cc
  engine/css/src/parser/token.cc
  engine/css/src/parser/parser.cc
  engine/css/src/values/value.cc
  engine/css/src/values/consume.cc
  engine/css/src/values/more.cc
  engine/css/src/values/gradient.cc
  engine/css/src/values/shapes.cc
  engine/css/src/values/math.cc
  engine/css/src/values/color.cc
  engine/css/src/values/longhands.cc
  engine/css/src/selectors/selector.cc
  engine/css/src/selectors/parse.cc
  engine/css/src/selectors/match.cc
  engine/css/src/selectors/pseudo.gen.cc
  engine/css/src/cascade/rule_set.cc
  engine/css/src/cascade/cascade.cc
  engine/css/src/cascade/logical.cc
  engine/css/src/cascade/substitute.cc
  engine/css/src/cascade/registered.cc
  engine/css/src/compute/computed.cc
  engine/css/src/media/media_query.cc
  engine/css/src/media/container.cc
  engine/css/src/style/animation.cc
  engine/css/src/style/timeline.cc
  engine/css/src/layout/scroll_source.cc
  engine/css/src/style/resources.cc
  engine/css/src/style/style_engine.cc
  engine/css/src/style/ua_sheet.cc
  engine/css/src/layout/layout.cc
  engine/css/src/layout/pages.cc
  engine/css/src/layout/linebreak.cc
  engine/css/src/layout/dictionary.cc
  engine/css/src/layout/bidi.cc
  engine/css/src/paint/color.cc
  engine/css/src/paint/display_list.cc
  engine/css/src/paint/gradient.cc
  engine/css/src/paint/transform.cc
  engine/css/src/veyra.cc
  engine/css/src/veyra_c.cc
  engine/css/src/values/shorthands.cc
  engine/css/src/values/spec_only.cc
  engine/css/src/compute/colors.cc)
add_library(veyra::css ALIAS veyra_css)
target_include_directories(veyra_css PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/engine/css/src>
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/engine/css/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/veyra/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/veyra/src>)
target_compile_options(veyra_css PRIVATE ${VEYRA_WARNINGS})
if(MSVC)
  target_compile_definitions(veyra_css PRIVATE _USE_MATH_DEFINES)   # M_PI
endif()
target_compile_features(veyra_css PUBLIC cxx_std_20)
find_package(Threads REQUIRED)
target_link_libraries(veyra_css PUBLIC Threads::Threads)
set_target_properties(veyra_css PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${VEYRA_ABI}
  POSITION_INDEPENDENT_CODE ON
  EXPORT_NAME css)

if(VEYRA_INSTALL)
  # headers: veyra/veyra_c.h (C) and veyra/veyra.h (C++, with the engine headers it includes), under
  # <prefix>/include/veyra/include; libveyra.pc for pkg-config; find_package(LibVeyra) -> veyra::css
  include(CMakePackageConfigHelpers)
  install(TARGETS veyra_css EXPORT LibVeyraTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(DIRECTORY engine/css/include/veyra DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/veyra/include)
  install(DIRECTORY engine/css/src/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/veyra/src FILES_MATCHING PATTERN "*.h")
  install(FILES engine/css/LICENSE.chromium engine/css/LICENSE.w3c engine/css/LICENSE.unicode
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/libveyra)
  install(EXPORT LibVeyraTargets NAMESPACE veyra:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LibVeyra)
  configure_package_config_file(cmake/LibVeyraConfig.cmake.in ${PROJECT_BINARY_DIR}/LibVeyraConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LibVeyra)
  write_basic_package_version_file(${PROJECT_BINARY_DIR}/LibVeyraConfigVersion.cmake COMPATIBILITY AnyNewerVersion)
  install(FILES ${PROJECT_BINARY_DIR}/LibVeyraConfig.cmake ${PROJECT_BINARY_DIR}/LibVeyraConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LibVeyra)
  if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(VEYRA_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
  else()
    set(VEYRA_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
  endif()
  if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(VEYRA_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
  else()
    set(VEYRA_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
  endif()
  configure_file(cmake/libveyra.pc.in ${PROJECT_BINARY_DIR}/libveyra.pc @ONLY)
  install(FILES ${PROJECT_BINARY_DIR}/libveyra.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

if(NOT VEYRA_BUILD_TESTS)
  return()
endif()

enable_testing()
foreach(t keywords_gen_test properties_gen_test tokenizer_test parser_test values_test colors_test declarations_test selectors_test cascade_test compute_test media_test style_engine_test facade_test layout_test paint_test animation_test pages_test)
  add_executable(${t} engine/css/tests/${t}.cc)
  target_link_libraries(${t} veyra_css)
  target_compile_options(${t} PRIVATE ${VEYRA_WARNINGS})
  add_test(NAME ${t} COMMAND ${t})
endforeach()

foreach(b keywords_bench tokenizer_bench engine_bench)
  add_executable(${b} engine/css/bench/${b}.cc)
  target_link_libraries(${b} veyra_css)
endforeach()

add_executable(wpt_parsing engine/css/tests/wpt/wpt_parsing.cc)
target_link_libraries(wpt_parsing veyra_css)

add_executable(c_api_test engine/css/tests/c_api_test.c)
target_link_libraries(c_api_test veyra_css)
set_target_properties(c_api_test PROPERTIES LINKER_LANGUAGE CXX C_STANDARD 99)
if(NOT MSVC)
  target_compile_options(c_api_test PRIVATE -Wall -Wextra -pedantic $<$<BOOL:${VEYRA_WERROR}>:-Werror>)
endif()
add_test(NAME c_api_test COMMAND c_api_test)
