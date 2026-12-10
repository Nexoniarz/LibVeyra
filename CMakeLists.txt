cmake_minimum_required(VERSION 3.20)
project(LibVeyra C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(VEYRA_SANITIZE "build everything with ASan and UBSan" OFF)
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
target_include_directories(veyra_css PUBLIC engine/css/src)
target_compile_options(veyra_css PRIVATE -Wall -Wextra -Werror)

enable_testing()
foreach(t keywords_gen_test properties_gen_test tokenizer_test parser_test values_test colors_test declarations_test selectors_test cascade_test compute_test media_test style_engine_test facade_test layout_test paint_test animation_test pages_test)
  add_executable(${t} engine/css/tests/${t}.cc)
  target_link_libraries(${t} veyra_css)
  target_compile_options(${t} PRIVATE -Wall -Wextra -Werror)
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
target_compile_options(c_api_test PRIVATE -Wall -Wextra -Werror -pedantic)
add_test(NAME c_api_test COMMAND c_api_test)
