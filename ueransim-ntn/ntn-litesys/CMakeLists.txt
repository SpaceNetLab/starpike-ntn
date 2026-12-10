cmake_minimum_required(VERSION 3.17)
project(ueransim)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD 11)

# TODO(bxhu): ASan for memory debugging.
# Uncomment the block below + the matching pieces in makefile / docker/Dockerfile /
# docker/.env / ueran_cli/compose.py to chase heap corruption (see
# memory/project_ntn_litesys_delayqueue_race.md for the full workflow).
# Default OFF so day-to-day tests get a clean Release build with no ~2x
# CPU/RSS overhead.
#
# option(ENABLE_ASAN "Build with AddressSanitizer + frame pointers" OFF)
# if(NOT DEFINED CACHE{ENABLE_ASAN} AND DEFINED ENV{ENABLE_ASAN} AND NOT "$ENV{ENABLE_ASAN}" STREQUAL "" AND NOT "$ENV{ENABLE_ASAN}" STREQUAL "0")
#     set(ENABLE_ASAN ON CACHE BOOL "Build with AddressSanitizer + frame pointers" FORCE)
# endif()
# if(ENABLE_ASAN)
#     message(STATUS "AddressSanitizer ENABLED (-fsanitize=address -fno-omit-frame-pointer -g -O1)")
#     add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g -O1)
#     add_link_options(-fsanitize=address)
# endif()

include_directories(src)

#################### SUB DIRECTORIES ####################

add_subdirectory(src/ext)
add_subdirectory(src/utils)
add_subdirectory(src/asn/asn1c)
add_subdirectory(src/asn/rrc)
add_subdirectory(src/asn/ngap)
add_subdirectory(src/lib)
add_subdirectory(src/gnb)
add_subdirectory(src/ue)

#################### GNB EXECUTABLE ####################

add_executable(nr-gnb src/gnb.cpp)

target_link_libraries(nr-gnb pthread)

target_compile_options(nr-gnb PRIVATE -Wall -Wextra -pedantic)

target_link_libraries(nr-gnb asn-rrc)
target_link_libraries(nr-gnb asn-ngap)
target_link_libraries(nr-gnb common-lib)
target_link_libraries(nr-gnb gnb)

#################### UE EXECUTABLE ####################

add_executable(nr-ue src/ue.cpp)
target_link_libraries(nr-ue pthread)
target_compile_options(nr-ue PRIVATE -Wall -Wextra -pedantic)

target_link_libraries(nr-ue common-lib)
target_link_libraries(nr-ue ue)

###################### IF BINDER ######################
add_library(devbnd SHARED src/binder.cpp)
target_compile_options(devbnd PRIVATE -D_GNU_SOURCE -Wall -Wextra)
target_link_options(devbnd PRIVATE -nostartfiles)
target_link_libraries(devbnd dl)

#################### CLI EXECUTABLE ####################
add_executable(nr-cli src/cli.cpp)
target_link_libraries(nr-cli pthread)
target_compile_options(nr-cli PRIVATE -Wall -Wextra -pedantic)

target_link_libraries(nr-cli common-lib)

################ CEE-LITE DAEMON EXECUTABLE ################
add_executable(cee_lite_daemon src/lib/cee_lite/cee_lite_daemon.cpp)
target_compile_options(cee_lite_daemon PRIVATE -Wall -Wextra -pedantic)
target_link_libraries(cee_lite_daemon common-lib pthread rt)

##################### NTN UNIT TESTS ####################
option(NTN_TESTS "Build NTN unit tests under tests/ntn/" OFF)
if(NTN_TESTS)
    add_subdirectory(tests/ntn)
endif()
