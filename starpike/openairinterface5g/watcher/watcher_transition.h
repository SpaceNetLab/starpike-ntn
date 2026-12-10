/*
 * watcher_transition.h -- deterministic two-party Watcher transition core.
 *
 * This module deliberately has no OAI, POSIX-SHM, environment, file, clock, or
 * logging dependency.  watcher_mode.c adapts it to the shared-memory wire and
 * OAI slot callbacks; the standalone focused test drives it entirely in memory.
 */
#ifndef WATCHER_TRANSITION_H
#define WATCHER_TRANSITION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WATCHER_SHARED_ABI_VERSION 4u
#define WATCHER_MAX_NUMEROLOGY     4u

enum {
  WATCHER_TRANSITION_REAL = 0,
  WATCHER_TRANSITION_LITE = 1,
};

typedef enum {
  WATCHER_ROLE_GNB = 1,
  WATCHER_ROLE_UE = 2,
} watcher_transition_role_t;

typedef enum {
  WATCHER_SHM_INITIALIZING = 1,
  WATCHER_SHM_READY = 2,
} watcher_shared_init_state_t;

/* Fixed prefix of the Watcher shared-memory ABI.  The creator publishes
 * init_state=READY last with release ordering. */
typedef struct {
  uint32_t magic;
  uint16_t abi_version;
  uint16_t header_size;
  uint32_t struct_size;
  uint32_t init_state;
  uint64_t session_id;
  uint32_t creator_pid;
  uint32_t reserved;
} watcher_shared_header_t;

typedef enum {
  WATCHER_HEADER_OK = 0,
  WATCHER_HEADER_NOT_READY,
  WATCHER_HEADER_BAD_MAGIC,
  WATCHER_HEADER_BAD_ABI,
  WATCHER_HEADER_BAD_SIZE,
  WATCHER_HEADER_BAD_SESSION,
} watcher_header_status_t;

watcher_header_status_t watcher_shared_header_validate(const volatile watcher_shared_header_t *header,
                                                       uint32_t expected_magic,
                                                       uint32_t expected_struct_size,
                                                       uint64_t expected_session);
const char *watcher_header_status_name(watcher_header_status_t status);

/* Monotonic slot clock derived from modulo-1024 SFN observations. */
typedef struct {
  uint32_t slots_per_frame;
  uint64_t last_abs_slot;
  uint8_t initialized;
} watcher_slot_clock_t;

typedef enum {
  WATCHER_CLOCK_OK = 0,
  WATCHER_CLOCK_DUPLICATE = 1,
  WATCHER_CLOCK_INVALID = -1,
  WATCHER_CLOCK_STALE = -2,
} watcher_clock_result_t;

int watcher_slots_per_frame(unsigned numerology, uint32_t *slots_per_frame);
int watcher_slot_clock_init(watcher_slot_clock_t *clock, uint32_t slots_per_frame);
watcher_clock_result_t watcher_slot_clock_observe(watcher_slot_clock_t *clock,
                                                  uint16_t frame,
                                                  uint16_t slot,
                                                  uint64_t *abs_slot);
int watcher_abs_slot_near(uint16_t frame,
                          uint16_t slot,
                          uint32_t slots_per_frame,
                          uint64_t reference_abs_slot,
                          uint64_t *abs_slot);
int watcher_abs_slot_to_sfn(uint64_t abs_slot,
                            uint32_t slots_per_frame,
                            uint16_t *frame,
                            uint16_t *slot);

typedef enum {
  WATCHER_PHASE_ACTIVE = 0,
  WATCHER_PHASE_PREPARING,
  WATCHER_PHASE_ARMED,
  WATCHER_PHASE_ACTIVATING,
  WATCHER_PHASE_FAULT,
} watcher_transition_phase_t;

typedef enum {
  WATCHER_ABORT_NONE = 0,
  WATCHER_ABORT_PREPARE_TIMEOUT,
  WATCHER_ABORT_COMMIT_TIMEOUT,
  WATCHER_ABORT_ACTIVATION_TIMEOUT,
  WATCHER_ABORT_PROTOCOL_MISMATCH,
  WATCHER_ABORT_SESSION_MISMATCH,
  WATCHER_ABORT_SLOT_CLOCK,
} watcher_transition_abort_reason_t;

typedef enum {
  WATCHER_REQUEST_MANUAL = 1,
  WATCHER_REQUEST_SCHEDULE = 2,
} watcher_transition_request_source_t;

/* Only the gNB/master writes phase and the request tuple.  Each endpoint writes
 * only its own ready/commit/active acknowledgement. */
typedef struct {
  uint64_t session_id;
  uint64_t request_epoch;
  uint64_t completed_epoch;
  uint64_t commit_abs_slot;
  uint64_t deadline_abs_slot;
  uint64_t abort_epoch;
  uint64_t gnb_ready_epoch;
  uint64_t ue_ready_epoch;
  uint64_t gnb_commit_epoch;
  uint64_t ue_commit_epoch;
  uint64_t gnb_active_epoch;
  uint64_t ue_active_epoch;
  uint32_t phase;
  uint32_t stable_mode;
  uint32_t target_mode;
  uint32_t request_source;
  uint32_t abort_reason;
  uint32_t slots_per_frame;
} watcher_transition_ctrl_t;

typedef struct {
  uint64_t prepare_timeout_slots;
  uint64_t activation_timeout_slots;
  uint64_t commit_lead_slots;
} watcher_transition_config_t;

typedef struct {
  uint64_t session_id;
  uint64_t last_ready_epoch;
  uint64_t last_commit_epoch;
  uint64_t last_active_epoch;
  uint32_t role;
  uint32_t live_mode;
  uint8_t faulted;
} watcher_transition_endpoint_t;

typedef enum {
  WATCHER_REQUEST_ACCEPTED = 0,
  WATCHER_REQUEST_NOOP,
  WATCHER_REQUEST_DUPLICATE,
  WATCHER_REQUEST_BUSY,
  WATCHER_REQUEST_UNAUTHORIZED,
  WATCHER_REQUEST_INVALID,
  WATCHER_REQUEST_STALE_SESSION,
  WATCHER_REQUEST_FAULTED,
} watcher_transition_request_result_t;

typedef enum {
  WATCHER_MASTER_NONE = 0,
  WATCHER_MASTER_ARMED,
  WATCHER_MASTER_ACTIVATING,
  WATCHER_MASTER_COMPLETED,
  WATCHER_MASTER_ABORTED,
  WATCHER_MASTER_FAULTED,
} watcher_transition_master_event_t;

typedef enum {
  WATCHER_ENDPOINT_NONE = 0,
  WATCHER_ENDPOINT_READY,
  WATCHER_ENDPOINT_APPLY_MODE,
  WATCHER_ENDPOINT_ACTIVE,
  WATCHER_ENDPOINT_FAULTED,
} watcher_transition_endpoint_event_t;

int watcher_transition_config_validate(const watcher_transition_config_t *config);
int watcher_transition_ctrl_init(watcher_transition_ctrl_t *ctrl,
                                 uint64_t session_id,
                                 uint32_t initial_mode);
int watcher_transition_endpoint_init(watcher_transition_endpoint_t *endpoint,
                                     watcher_transition_role_t role,
                                     uint64_t session_id,
                                     uint32_t initial_mode);

watcher_transition_request_result_t watcher_transition_request(watcher_transition_ctrl_t *ctrl,
                                                               watcher_transition_role_t role,
                                                               uint64_t session_id,
                                                               uint32_t target_mode,
                                                               watcher_transition_request_source_t source,
                                                               uint64_t now_abs_slot,
                                                               const watcher_transition_config_t *config,
                                                               uint64_t *epoch);

watcher_transition_master_event_t watcher_transition_master_step(watcher_transition_ctrl_t *ctrl,
                                                                 uint64_t session_id,
                                                                 uint64_t now_abs_slot,
                                                                 const watcher_transition_config_t *config,
                                                                 uint64_t *epoch,
                                                                 watcher_transition_abort_reason_t *reason);

watcher_transition_endpoint_event_t watcher_transition_endpoint_step(watcher_transition_ctrl_t *ctrl,
                                                                     watcher_transition_endpoint_t *endpoint,
                                                                     uint64_t now_abs_slot,
                                                                     int guard_ok,
                                                                     int backend_ready,
                                                                     uint64_t *epoch,
                                                                     uint32_t *mode,
                                                                     watcher_transition_abort_reason_t *reason);

const char *watcher_transition_phase_name(watcher_transition_phase_t phase);
const char *watcher_transition_abort_reason_name(watcher_transition_abort_reason_t reason);
const char *watcher_transition_request_result_name(watcher_transition_request_result_t result);

#ifdef __cplusplus
}
#endif

#endif /* WATCHER_TRANSITION_H */
