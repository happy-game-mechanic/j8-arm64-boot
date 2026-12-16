cmake_minimum_required(VERSION 3.22.1)
project(droiddiag_native LANGUAGES C CXX)

set(DDVM_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../../../ddvm)
add_library(droiddiag_native SHARED
    native-lib.cpp
    ${DDVM_ROOT}/arm32.c
    ${DDVM_ROOT}/mmu.c
    ${DDVM_ROOT}/devices.c
    ${DDVM_ROOT}/display.c
    ${DDVM_ROOT}/display_render.c
    ${DDVM_ROOT}/blockdev.c
    ${DDVM_ROOT}/partition.c
    ${DDVM_ROOT}/ext2.c
    ${DDVM_ROOT}/ramfs.c
    ${DDVM_ROOT}/machine.c
    ${DDVM_ROOT}/fs_policy.c
)
target_include_directories(droiddiag_native PRIVATE ${DDVM_ROOT})
set_target_properties(droiddiag_native PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED YES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
)
target_compile_options(droiddiag_native PRIVATE -Wall -Wextra -Werror)
target_link_libraries(droiddiag_native log)
