# Standalone NTN unit tests. Each target has its own main().
# Built only when NTN_TESTS=ON is passed to cmake.
#
# We avoid linking against common-lib because it transitively includes
# sctp/internal.cpp which requires libsctp-dev. Instead we pull in only
# the ntn sources each test needs plus utils (for OctetString / InetAddress).

set(NTN_SRC_DIR ${CMAKE_SOURCE_DIR}/src/lib/ntn)
set(SIG_DIR ${NTN_SRC_DIR}/signaling)
set(_sig_core
    ${SIG_DIR}/event_bus.cpp
    ${SIG_DIR}/oai_log_format.cpp
    ${SIG_DIR}/phy_link_budget.cpp
    ${SIG_DIR}/phy_lite.cpp
    ${SIG_DIR}/mac_prach_fsm.cpp
    ${SIG_DIR}/mac_harq_fsm.cpp
    ${SIG_DIR}/mac_ta_loop.cpp
    ${SIG_DIR}/mac_cho.cpp
    ${SIG_DIR}/rach_fsm.cpp
    ${SIG_DIR}/rrc_fsm.cpp
    ${SIG_DIR}/nas_fsm.cpp
    ${SIG_DIR}/signaling_stack.cpp)

set(_geo_srcs ${NTN_SRC_DIR}/ntn_geometry.cpp test_geometry.cpp)
set(_interp_srcs ${NTN_SRC_DIR}/ntn_interp.cpp ${NTN_SRC_DIR}/ntn_trace.cpp test_interp.cpp)
set(_trace_srcs ${NTN_SRC_DIR}/ntn_trace.cpp test_trace.cpp)
set(_queue_srcs test_delay_queue.cpp)
set(_rach_fsm_srcs ${_sig_core} test_rach_fsm.cpp)
set(_rrc_fsm_srcs ${_sig_core} test_rrc_fsm.cpp)
set(_nas_fsm_srcs ${_sig_core} test_nas_fsm.cpp)
set(_sig_e2e_srcs ${_sig_core} test_signaling_e2e.cpp)
set(_phy_lite_srcs ${_sig_core} test_phy_lite.cpp)
set(_cell_access_srcs
    ${NTN_SRC_DIR}/access/cell_access_coordinator.cpp
    test_cell_access_coordinator.cpp)
set(_serving_cell_policy_srcs
    ${NTN_SRC_DIR}/mobility/serving_cell_policy.cpp
    test_serving_cell_policy.cpp)

foreach(_case geo interp trace queue rach_fsm rrc_fsm nas_fsm sig_e2e phy_lite cell_access serving_cell_policy)
    set(_name test_${_case})
    if(_case STREQUAL "geo")
        set(_name test_geometry)
    elseif(_case STREQUAL "queue")
        set(_name test_delay_queue)
    elseif(_case STREQUAL "sig_e2e")
        set(_name test_signaling_e2e)
    elseif(_case STREQUAL "cell_access")
        set(_name test_cell_access_coordinator)
    elseif(_case STREQUAL "serving_cell_policy")
        set(_name test_serving_cell_policy)
    endif()
    add_executable(${_name} ${_${_case}_srcs})
    target_link_libraries(${_name} utils pthread)
    target_include_directories(${_name} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_compile_options(${_name} PRIVATE -Wall -Wextra -pedantic)
endforeach()

add_custom_target(ntn_tests DEPENDS
    test_geometry test_interp test_trace test_delay_queue
    test_rach_fsm test_rrc_fsm test_nas_fsm test_signaling_e2e
    test_phy_lite test_cell_access_coordinator test_serving_cell_policy)
