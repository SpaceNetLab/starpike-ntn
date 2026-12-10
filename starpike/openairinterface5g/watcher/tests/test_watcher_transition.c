/* Deterministic, OAI-independent tests for watcher_transition.c. */
#include "watcher_transition.h"

#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { \
  if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    return 1; \
  } \
} while (0)

static watcher_transition_config_t test_config(void)
{
  watcher_transition_config_t cfg = {
    .prepare_timeout_slots = 5,
    .activation_timeout_slots = 5,
    .commit_lead_slots = 3,
  };
  return cfg;
}

static int drive_epoch(watcher_transition_ctrl_t *ctrl,
                       watcher_transition_endpoint_t *gnb,
                       watcher_transition_endpoint_t *ue,
                       const watcher_transition_config_t *cfg,
                       uint64_t epoch,
                       uint64_t start,
                       int guard_ok,
                       int backend_ready)
{
  for (uint64_t now = start; now < start + 40; now++) {
    uint64_t e = 0;
    uint32_t mode = 0;
    watcher_transition_abort_reason_t reason = WATCHER_ABORT_NONE;
    (void)watcher_transition_endpoint_step(ctrl, gnb, now, guard_ok, backend_ready,
                                           &e, &mode, &reason);
    (void)watcher_transition_endpoint_step(ctrl, ue, now, guard_ok, backend_ready,
                                           &e, &mode, &reason);
    (void)watcher_transition_master_step(ctrl, gnb->session_id, now, cfg, &e, &reason);
    /* Allow the endpoints to observe an ARMED->ACTIVATING transition in the
     * same synthetic slot, which keeps this test independent of call order. */
    (void)watcher_transition_endpoint_step(ctrl, gnb, now, guard_ok, backend_ready,
                                           &e, &mode, &reason);
    (void)watcher_transition_endpoint_step(ctrl, ue, now, guard_ok, backend_ready,
                                           &e, &mode, &reason);
    (void)watcher_transition_master_step(ctrl, gnb->session_id, now, cfg, &e, &reason);
    if (ctrl->phase == WATCHER_PHASE_ACTIVE && ctrl->completed_epoch == epoch)
      return 0;
    if (ctrl->phase == WATCHER_PHASE_FAULT)
      return 1;
  }
  return 1;
}

static int test_header(void)
{
  watcher_shared_header_t header;
  memset(&header, 0, sizeof(header));
  header.magic = 0x57544348u;
  header.abi_version = WATCHER_SHARED_ABI_VERSION;
  header.header_size = sizeof(header);
  header.struct_size = 1234;
  header.session_id = 0x1122334455667788ULL;
  header.init_state = WATCHER_SHM_INITIALIZING;
  CHECK(watcher_shared_header_validate(&header, header.magic, header.struct_size, header.session_id)
        == WATCHER_HEADER_NOT_READY);
  header.init_state = WATCHER_SHM_READY;
  CHECK(watcher_shared_header_validate(&header, header.magic, header.struct_size, header.session_id)
        == WATCHER_HEADER_OK);
  CHECK(watcher_shared_header_validate(&header, header.magic, header.struct_size, 99)
        == WATCHER_HEADER_BAD_SESSION);
  header.magic++;
  CHECK(watcher_shared_header_validate(&header, 0x57544348u, 1234, 0)
        == WATCHER_HEADER_BAD_MAGIC);
  header.magic = 0x57544348u;
  header.struct_size++;
  CHECK(watcher_shared_header_validate(&header, header.magic, 1234, 0)
        == WATCHER_HEADER_BAD_SIZE);
  header.struct_size = 1234;
  header.session_id = 0;
  CHECK(watcher_shared_header_validate(&header, header.magic, header.struct_size, 0)
        == WATCHER_HEADER_BAD_SESSION);
  header.session_id = 0x1122334455667788ULL;
  header.abi_version++;
  CHECK(watcher_shared_header_validate(&header, 0x57544348u, 1234, 0)
        == WATCHER_HEADER_BAD_ABI);
  return 0;
}

static int test_ack_gates_and_commit_timeout(void)
{
  const uint64_t session = 0xabc127;
  watcher_transition_config_t cfg = test_config();
  watcher_transition_ctrl_t ctrl;
  watcher_transition_endpoint_t gnb, ue;
  uint64_t epoch = 0;
  uint32_t mode = 0;
  watcher_transition_abort_reason_t reason = WATCHER_ABORT_NONE;
  CHECK(watcher_transition_ctrl_init(&ctrl, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&gnb, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&ue, WATCHER_ROLE_UE, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 0, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(watcher_transition_endpoint_step(&ctrl, &gnb, 0, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_READY);
  CHECK(watcher_transition_master_step(&ctrl, session, 0, &cfg, &epoch, &reason)
        == WATCHER_MASTER_NONE);
  CHECK(ctrl.phase == WATCHER_PHASE_PREPARING);
  CHECK(watcher_transition_endpoint_step(&ctrl, &ue, 1, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_READY);
  CHECK(watcher_transition_master_step(&ctrl, session, 1, &cfg, &epoch, &reason)
        == WATCHER_MASTER_ARMED);
  const uint64_t commit = ctrl.commit_abs_slot;
  CHECK(watcher_transition_endpoint_step(&ctrl, &gnb, commit - 1, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_NONE);
  CHECK(watcher_transition_endpoint_step(&ctrl, &gnb, commit, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_APPLY_MODE);
  CHECK(watcher_transition_master_step(&ctrl, session, commit, &cfg, &epoch, &reason)
        == WATCHER_MASTER_NONE);
  CHECK(ctrl.phase == WATCHER_PHASE_ARMED);
  CHECK(watcher_transition_endpoint_step(&ctrl, &ue, commit, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_APPLY_MODE);
  CHECK(watcher_transition_master_step(&ctrl, session, commit, &cfg, &epoch, &reason)
        == WATCHER_MASTER_ACTIVATING);
  CHECK(watcher_transition_endpoint_step(&ctrl, &gnb, commit + 1, 1, 1, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_ACTIVE);
  CHECK(watcher_transition_master_step(&ctrl, session, commit + 1, &cfg, &epoch, &reason)
        == WATCHER_MASTER_NONE);
  CHECK(watcher_transition_endpoint_step(&ctrl, &ue, commit + 1, 1, 1, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_ACTIVE);
  CHECK(watcher_transition_master_step(&ctrl, session, commit + 1, &cfg, &epoch, &reason)
        == WATCHER_MASTER_COMPLETED);

  CHECK(watcher_transition_ctrl_init(&ctrl, session + 1, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&gnb, WATCHER_ROLE_GNB, session + 1, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&ue, WATCHER_ROLE_UE, session + 1, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session + 1, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 20, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(watcher_transition_endpoint_step(&ctrl, &gnb, 20, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_READY);
  CHECK(watcher_transition_endpoint_step(&ctrl, &ue, 20, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_READY);
  CHECK(watcher_transition_master_step(&ctrl, session + 1, 20, &cfg, &epoch, &reason)
        == WATCHER_MASTER_ARMED);
  CHECK(watcher_transition_endpoint_step(&ctrl, &gnb, ctrl.commit_abs_slot, 1, 0, &epoch, &mode, &reason)
        == WATCHER_ENDPOINT_APPLY_MODE);
  CHECK(watcher_transition_master_step(&ctrl,
                                       session + 1,
                                       ctrl.deadline_abs_slot,
                                       &cfg,
                                       &epoch,
                                       &reason)
        == WATCHER_MASTER_FAULTED);
  CHECK(reason == WATCHER_ABORT_COMMIT_TIMEOUT);
  return 0;
}

static int test_roundtrip(void)
{
  const uint64_t session = 0xabc123;
  const watcher_transition_config_t cfg = test_config();
  watcher_transition_ctrl_t ctrl;
  watcher_transition_endpoint_t gnb, ue;
  CHECK(watcher_transition_ctrl_init(&ctrl, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&gnb, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&ue, WATCHER_ROLE_UE, session, WATCHER_TRANSITION_REAL) == 0);

  uint64_t epoch = 0;
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 0, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(epoch == 1);
  CHECK(drive_epoch(&ctrl, &gnb, &ue, &cfg, 1, 0, 1, 1) == 0);
  CHECK(ctrl.stable_mode == WATCHER_TRANSITION_LITE);
  CHECK(gnb.live_mode == WATCHER_TRANSITION_LITE && ue.live_mode == WATCHER_TRANSITION_LITE);

  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL,
                                   WATCHER_REQUEST_MANUAL, 20, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(epoch == 2);
  CHECK(drive_epoch(&ctrl, &gnb, &ue, &cfg, 2, 20, 1, 1) == 0);
  CHECK(ctrl.stable_mode == WATCHER_TRANSITION_REAL);
  CHECK(gnb.live_mode == WATCHER_TRANSITION_REAL && ue.live_mode == WATCHER_TRANSITION_REAL);
  CHECK(ctrl.completed_epoch == 2);
  return 0;
}

static int test_initial_lite_return(void)
{
  const uint64_t session = 0xabc124;
  const watcher_transition_config_t cfg = test_config();
  watcher_transition_ctrl_t ctrl;
  watcher_transition_endpoint_t gnb, ue;
  CHECK(watcher_transition_ctrl_init(&ctrl, session, WATCHER_TRANSITION_LITE) == 0);
  CHECK(watcher_transition_endpoint_init(&gnb, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE) == 0);
  CHECK(watcher_transition_endpoint_init(&ue, WATCHER_ROLE_UE, session, WATCHER_TRANSITION_LITE) == 0);
  uint64_t epoch = 0;
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL,
                                   WATCHER_REQUEST_MANUAL, 50, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(drive_epoch(&ctrl, &gnb, &ue, &cfg, 1, 50, 1, 1) == 0);
  CHECK(ctrl.stable_mode == WATCHER_TRANSITION_REAL);
  return 0;
}

static int test_admission_and_timeout(void)
{
  const uint64_t session = 0xabc125;
  watcher_transition_config_t cfg = test_config();
  watcher_transition_ctrl_t ctrl;
  watcher_transition_endpoint_t gnb, ue;
  uint64_t epoch = 0;
  CHECK(watcher_transition_ctrl_init(&ctrl, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&gnb, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&ue, WATCHER_ROLE_UE, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_UE, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 0, &cfg, &epoch)
        == WATCHER_REQUEST_UNAUTHORIZED);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 0, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL,
                                   WATCHER_REQUEST_MANUAL, 1, &cfg, &epoch)
        == WATCHER_REQUEST_BUSY);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 1, &cfg, &epoch)
        == WATCHER_REQUEST_DUPLICATE);
  (void)watcher_transition_endpoint_step(&ctrl, &gnb, 0, 0, 1, NULL, NULL, NULL);
  watcher_transition_abort_reason_t reason = WATCHER_ABORT_NONE;
  CHECK(watcher_transition_master_step(&ctrl, session, 5, &cfg, &epoch, &reason)
        == WATCHER_MASTER_ABORTED);
  CHECK(reason == WATCHER_ABORT_PREPARE_TIMEOUT);
  CHECK(ctrl.phase == WATCHER_PHASE_ACTIVE && ctrl.stable_mode == WATCHER_TRANSITION_REAL);

  cfg.activation_timeout_slots = 2;
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 10, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  for (uint64_t now = 10; now < 30 && ctrl.phase != WATCHER_PHASE_FAULT; now++) {
    uint64_t e = 0;
    uint32_t mode = 0;
    (void)watcher_transition_endpoint_step(&ctrl, &gnb, now, 1, 0, &e, &mode, &reason);
    (void)watcher_transition_endpoint_step(&ctrl, &ue, now, 1, 0, &e, &mode, &reason);
    (void)watcher_transition_master_step(&ctrl, session, now, &cfg, &e, &reason);
  }
  CHECK(ctrl.phase == WATCHER_PHASE_FAULT);
  CHECK(reason == WATCHER_ABORT_ACTIVATION_TIMEOUT || ctrl.abort_reason == WATCHER_ABORT_ACTIVATION_TIMEOUT);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_REAL,
                                   WATCHER_REQUEST_MANUAL, 30, &cfg, &epoch)
        == WATCHER_REQUEST_FAULTED);
  return 0;
}

static int test_stale_and_clock(void)
{
  const uint64_t session = 0xabc126;
  const watcher_transition_config_t cfg = test_config();
  watcher_transition_ctrl_t ctrl;
  watcher_transition_endpoint_t ue;
  uint64_t epoch = 0;
  CHECK(watcher_transition_ctrl_init(&ctrl, session, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_endpoint_init(&ue, WATCHER_ROLE_UE, session + 1, WATCHER_TRANSITION_REAL) == 0);
  CHECK(watcher_transition_request(&ctrl, WATCHER_ROLE_GNB, session, WATCHER_TRANSITION_LITE,
                                   WATCHER_REQUEST_MANUAL, 0, &cfg, &epoch)
        == WATCHER_REQUEST_ACCEPTED);
  CHECK(watcher_transition_endpoint_step(&ctrl, &ue, 0, 1, 1, NULL, NULL, NULL)
        == WATCHER_ENDPOINT_FAULTED);

  uint32_t spf = 0;
  CHECK(watcher_slots_per_frame(0, &spf) == 0 && spf == 10);
  CHECK(watcher_slots_per_frame(4, &spf) == 0 && spf == 160);
  CHECK(watcher_slots_per_frame(5, &spf) < 0);
  watcher_slot_clock_t clock;
  CHECK(watcher_slot_clock_init(&clock, 10) == 0);
  uint64_t abs = 0;
  CHECK(watcher_slot_clock_observe(&clock, 1023, 9, &abs) == WATCHER_CLOCK_OK);
  CHECK(abs == 10239);
  CHECK(watcher_slot_clock_observe(&clock, 0, 0, &abs) == WATCHER_CLOCK_OK);
  CHECK(abs == 10240);
  CHECK(watcher_slot_clock_observe(&clock, 1023, 9, &abs) == WATCHER_CLOCK_STALE);
  CHECK(watcher_abs_slot_near(0, 7, 10, 10239, &abs) == 0 && abs == 10247);
  uint16_t frame = 0, slot = 0;
  CHECK(watcher_abs_slot_to_sfn(10247, 10, &frame, &slot) == 0);
  CHECK(frame == 0 && slot == 7);
  for (unsigned mu = 1; mu <= 2; mu++) {
    CHECK(watcher_slots_per_frame(mu, &spf) == 0);
    CHECK(watcher_slot_clock_init(&clock, spf) == 0);
    CHECK(watcher_slot_clock_observe(&clock, 1023, (uint16_t)(spf - 1), &abs) == WATCHER_CLOCK_OK);
    CHECK(watcher_slot_clock_observe(&clock, 0, 0, &abs) == WATCHER_CLOCK_OK);
    CHECK(abs == 1024ULL * spf);
  }

  watcher_transition_ctrl_t gap;
  CHECK(watcher_transition_ctrl_init(&gap, session + 10, WATCHER_TRANSITION_REAL) == 0);
  gap.request_epoch = 2;
  gap.phase = WATCHER_PHASE_PREPARING;
  watcher_transition_abort_reason_t reason = WATCHER_ABORT_NONE;
  CHECK(watcher_transition_master_step(&gap, session + 10, 0, &cfg, &epoch, &reason)
        == WATCHER_MASTER_FAULTED);
  CHECK(reason == WATCHER_ABORT_PROTOCOL_MISMATCH);
  return 0;
}

int main(void)
{
  CHECK(test_header() == 0);
  CHECK(test_roundtrip() == 0);
  CHECK(test_initial_lite_return() == 0);
  CHECK(test_admission_and_timeout() == 0);
  CHECK(test_ack_gates_and_commit_timeout() == 0);
  CHECK(test_stale_and_clock() == 0);
  puts("watcher_transition: PASS");
  return 0;
}
