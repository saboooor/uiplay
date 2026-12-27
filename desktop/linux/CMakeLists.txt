find_package(Qt6 6.5 REQUIRED COMPONENTS Multimedia)
find_program(CARGO cargo REQUIRED)

get_filename_component(workspace "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(rust_target "${CMAKE_CURRENT_BINARY_DIR}/cargo")
if(IS_ABSOLUTE "$ENV{CARGO_TARGET_DIR}")
    set(rust_target "$ENV{CARGO_TARGET_DIR}")
endif()
set(core "${rust_target}/release/libuiplay_core.a")
add_custom_target(uiplay-core-build
    COMMAND "${CARGO}" build --locked --release -p uiplay-core --lib --target-dir "${rust_target}"
    WORKING_DIRECTORY "${workspace}"
    BYPRODUCTS "${core}"
    VERBATIM
)

add_library(uiplay-bridge STATIC sharedreceiver.cpp sharedreceiver.h)
target_include_directories(uiplay-bridge PUBLIC . "${workspace}/core/include")
target_link_libraries(uiplay-bridge PUBLIC Qt6::Multimedia PRIVATE Qt6::Concurrent)
add_dependencies(uiplay-qt uiplay-core-build)
target_compile_definitions(uiplay-qt PRIVATE UIPLAY_SHARED_RECEIVER)
target_link_libraries(uiplay-qt PRIVATE uiplay-bridge "${core}" ${CMAKE_DL_LIBS})

if(BUILD_TESTING)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
    qt_add_executable(tst_sharedreceiver tst_sharedreceiver.cpp)
    target_link_libraries(tst_sharedreceiver PRIVATE uiplay-bridge Qt6::Test)
    add_test(NAME sharedreceiver COMMAND tst_sharedreceiver)
    set_tests_properties(sharedreceiver PROPERTIES TIMEOUT 15)
endif()
