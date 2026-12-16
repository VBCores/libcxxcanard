cmake_minimum_required(VERSION 3.15)
project(cyphal_examples LANGUAGES C CXX)

find_package(Threads REQUIRED)
get_filename_component(LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(DSDL_DIR "${LIB_DIR}/../cyphal_types" CACHE PATH "Parent of public_regulated_data_types and voltbro")

add_subdirectory("${LIB_DIR}" libcxxcanard)
include("${LIB_DIR}/examples/cyphal_types.cmake")
cyphal_add_dsdl_types(libcxxcanard
    TYPE_REPOS
        "${DSDL_DIR}/public_regulated_data_types"
        "${DSDL_DIR}/voltbro"
)
target_include_directories(libcxxcanard INTERFACE
    "${LIB_DIR}" "${LIB_DIR}/libs"
    "${CMAKE_CURRENT_BINARY_DIR}/cyphal_types/traits"
    "${CMAKE_CURRENT_BINARY_DIR}/cyphal_types/c"
)

foreach(example simple_echo service_echo full_example echo_server)
    add_executable(${example} ${example}.cpp)
    target_compile_features(${example} PRIVATE cxx_std_17)
    target_link_libraries(${example} PRIVATE libcxxcanard Threads::Threads)
endforeach()
