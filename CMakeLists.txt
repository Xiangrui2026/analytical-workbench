cmake_minimum_required(VERSION 3.21)
project(AnalyticalWorkbench VERSION 0.9.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
  add_compile_options(/utf-8)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Sql Network Svg)
find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
add_library(chem STATIC src/chem.cpp)
target_include_directories(chem PUBLIC src)
add_library(domain STATIC src/domain/project.cpp src/domain/routine.cpp src/domain/catalog.cpp src/domain/reconcile.cpp)
target_include_directories(domain PUBLIC src)
target_link_libraries(domain PUBLIC Qt6::Core)

add_library(workflow STATIC
    src/store.cpp
    src/storage/catalog.cpp
    src/storage/registry.cpp
    src/storage/inventory.cpp
)
target_include_directories(workflow PUBLIC src)
target_link_libraries(workflow PUBLIC domain Qt6::Sql)
qt_add_executable(chempilot WIN32 src/main.cpp src/window.cpp src/plots.cpp
    src/lab.cpp
    src/ui.cpp
    src/activity.cpp
    src/taskfeedback.cpp
    src/workspace.cpp
    src/designpages.cpp
    src/comparison.cpp
    src/pilotpages.cpp
    src/reviewsummary.cpp
    src/batchpages.cpp
    src/report.cpp
    src/reporting/bundle.cpp
    src/resources.cpp
    src/chatstream.h
    src/network.cpp
    src/scenarios.cpp
    src/autodesign.cpp
    src/evaluation.cpp
    src/study.cpp
    src/plans.cpp
)
target_link_libraries(chempilot PRIVATE chem workflow Qt6::Widgets Qt6::Network Qt6::Svg)
target_compile_definitions(chempilot PRIVATE CP_VERSION="${PROJECT_VERSION}")
set(PILOT_CATALOG lab/profile.json lab/catalog.json data/methods.tsv data/stock.json
                  data/papers.json data/technical.tsv)
qt_add_resources(chempilot "pilot_resources" PREFIX "/" FILES
  ${PILOT_CATALOG} data/theme.qss data/chevron.svg data/check.svg)
file(GLOB LAB_FILES CONFIGURE_DEPENDS lab/*.py lab/*.json)
foreach(file IN LISTS LAB_FILES)
  get_filename_component(leaf "${file}" NAME)
  configure_file("${file}" "${CMAKE_BINARY_DIR}/lab/${leaf}" COPYONLY)
endforeach()
option(CP_PDF_READER "Stage a locally installed pypdf for task import" ON)
if(CP_PDF_READER)
  execute_process(
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/prepare_pdf_reader.py"
            "${CMAKE_BINARY_DIR}/lab/vendor"
    COMMAND_ERROR_IS_FATAL ANY)
  install(DIRECTORY "${CMAKE_BINARY_DIR}/lab/vendor" DESTINATION lab OPTIONAL)
endif()
if(CMAKE_CONFIGURATION_TYPES)
  add_custom_command(TARGET chempilot POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_BINARY_DIR}/lab" "$<TARGET_FILE_DIR:chempilot>/lab")
endif()
install(TARGETS chempilot RUNTIME DESTINATION .)
install(FILES ${LAB_FILES} DESTINATION lab)
include(CTest)
if(BUILD_TESTING)
  add_executable(store_tests tests/storage.cpp)
  target_link_libraries(store_tests PRIVATE workflow)
  qt_add_resources(store_tests "test_data" PREFIX "/" FILES ${PILOT_CATALOG})
  add_test(NAME persistent_records COMMAND store_tests)
  add_executable(core_tests tests/core.cpp)
  target_link_libraries(core_tests PRIVATE chem)
  add_test(NAME chemistry COMMAND core_tests)
  add_test(NAME laboratory COMMAND ${Python3_EXECUTABLE} -X utf8 -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/tests -p "*_test.py")
  add_test(NAME desktop COMMAND chempilot --self-test)
  add_test(NAME workflow COMMAND chempilot --workflow-test)
  add_test(NAME automatic_design COMMAND ${Python3_EXECUTABLE} -X utf8 ${CMAKE_CURRENT_SOURCE_DIR}/tests/exports.py $<TARGET_FILE:chempilot> --design-test)
  set_tests_properties(automatic_design PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 130)
  add_test(NAME report_replay COMMAND ${Python3_EXECUTABLE} -X utf8 ${CMAKE_CURRENT_SOURCE_DIR}/tests/exports.py $<TARGET_FILE:chempilot>)
  set_tests_properties(report_replay PROPERTIES TIMEOUT 210)
  add_test(NAME review_replay COMMAND ${Python3_EXECUTABLE} -X utf8 ${CMAKE_CURRENT_SOURCE_DIR}/tests/review_replay.py $<TARGET_FILE:chempilot>)
  set_tests_properties(review_replay PROPERTIES TIMEOUT 120)
  add_test(NAME composed_assays COMMAND ${Python3_EXECUTABLE} -X utf8 ${CMAKE_CURRENT_SOURCE_DIR}/tests/exports.py $<TARGET_FILE:chempilot> --assay-test)
  set_tests_properties(composed_assays PROPERTIES TIMEOUT 150)
  add_test(NAME local_api COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/mock_api.py $<TARGET_FILE:chempilot>)
  add_test(NAME ux_guided COMMAND chempilot --ux-preview)
  set_tests_properties(ux_guided PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 60)
  set_tests_properties(workflow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 150)
  set_tests_properties(desktop PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 30)
endif()
