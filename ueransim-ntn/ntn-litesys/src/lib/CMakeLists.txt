file(GLOB_RECURSE HDR_FILES *.hpp)
file(GLOB_RECURSE SRC_FILES *.cpp)

# cee_lite_daemon has its own main(); compiled into the cee_lite_daemon
# executable, not the shared library.
list(REMOVE_ITEM SRC_FILES ${CMAKE_CURRENT_SOURCE_DIR}/cee_lite/cee_lite_daemon.cpp)

add_library(common-lib ${HDR_FILES} ${SRC_FILES})

target_compile_options(common-lib PRIVATE -Wall -Wextra -pedantic -Wno-unused-parameter)

target_include_directories(common-lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(common-lib utils)
target_link_libraries(common-lib asn-ngap)
target_link_libraries(common-lib asn-rrc)

target_link_libraries(common-lib sctp) # Linux SCTP
target_link_libraries(common-lib rt)   # POSIX shm_open (cee_lite client)
