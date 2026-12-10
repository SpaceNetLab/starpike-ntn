/* See watcher_transition.h. */
#include "watcher_transition.h"

#include <limits.h>
#include <string.h>

static int mode_valid(uint32_t mode)
{
  return mode == WATCHER_TRANSITION_REAL || mode == WATCHER_TRANSITION_LITE;
}

static uint64_t load_u64(const volatile uint64_t *value)
{
  return __atomic_load_n(value, __ATOMIC_ACQUIRE);
}

static uint32_t load_u32(const volatile uint32_t *value)
{
  return __atomic_load_n(value, __ATOMIC_ACQUIRE);
}

static void store_u64(volatile uint64_t *value, uint64_t next)
{
  __atomic_store_n(value, next, __ATOMIC_RELEASE);
}

static void store_u32(volatile uint32_t *value, uint32_t next)
{
  __atomic_store_n(value, next, __ATOMIC_RELEASE);
}

static uint64_t saturating_add(uint64_t lhs, uint64_t rhs)
{
  return UINT64_MAX - lhs < rhs ? UINT64_MAX : lhs + rhs;
}

watcher_header_status_t watcher_shared_header_validate(const volatile watcher_shared_header_t *header,
                                                       uint32_t expected_magic,
                                                       uint32_t expected_struct_size,
                                                       uint64_t expected_session)
{
  if (header == NULL)
    return WATCHER_HEADER_NOT_READY;
  if (load_u32(&header->init_state) != WATCHER_SHM_READY)
    return WATCHER_HEADER_NOT_READY;
  if (load_u32(&header->magic) != expected_magic)
    return WATCHER_HEADER_BAD_MAGIC;
  if (__atomic_load_n(&header->abi_version, __ATOMIC_ACQUIRE) != WATCHER_SHARED_ABI_VERSION
      || __atomic_load_n(&header->header_size, __ATOMIC_ACQUIRE) != sizeof(*header))
    return WATCHER_HEADER_BAD_ABI;
  if (load_u32(&header->struct_size) != expected_struct_size)
    return WATCHER_HEADER_BAD_SIZE;
  const uint64_t session = load_u64(&header->session_id);
  if (session == 0 || (expected_session != 0 && session != expected_session))
    return WATCHER_HEADER_BAD_SESSION;
  return WATCHER_HEADER_OK;
}

const char *watcher_header_status_name(watcher_header_status_t status)
{
  switch (status) {
    case WATCHER_HEADER_OK: return "ok";
    case WATCHER_HEADER_NOT_READY: return "not-ready";
    case WATCHER_HEADER_BAD_MAGIC: return "bad-magic";
    case WATCHER_HEADER_BAD_ABI: return "bad-abi";
    case WATCHER_HEADER_BAD_SIZE: return "bad-size";
    case WATCHER_HEADER_BAD_SESSION: return "bad-session";
  }
  return "unknown";
}

int watcher_slots_per_frame(unsigned numerology, uint32_t *slots_per_frame)
{
  if (slots_per_frame == NULL || numerology > WATCHER_MAX_NUMEROLOGY)
    return -1;
  *slots_per_frame = 10u << numerology;
  return 0;
}

int watcher_slot_clock_init(watcher_slot_clock_t *clock, uint32_t slots_per_frame)
{
  if (clock == NULL || slots_per_frame == 0 || slots_per_frame > (10u << WATCHER_MAX_NUMEROLOGY))
    return -1;
  memset(clock, 0, sizeof(*clock));
  clock->slots_per_frame = slots_per_frame;
  return 0;
}

watcher_clock_result_t watcher_slot_clock_observe(watcher_slot_clock_t *clock,
                                                  uint16_t frame,
                                                  uint16_t slot,
                                                  uint64_t *abs_slot)
{
  if (clock == NULL || abs_slot == NULL || clock->slots_per_frame == 0 || frame >= 1024
      || slot >= clock->slots_per_frame)
    return WATCHER_CLOCK_INVALID;

  const uint64_t period = 1024u * (uint64_t)clock->slots_per_frame;
  const uint64_t base = (uint64_t)frame * clock->slots_per_frame + slot;
  if (!clock->initialized) {
    clock->initialized = 1;
    clock->last_abs_slot = base;
    *abs_slot = base;
    return WATCHER_CLOCK_OK;
  }

  uint64_t candidate = (clock->last_abs_slot / period) * period + base;
  if (candidate + period / 2 < clock->last_abs_slot) {
    candidate += period;
  } else if (candidate > clock->last_abs_slot + period / 2) {
    if (candidate < period)
      return WATCHER_CLOCK_STALE;
    candidate -= period;
  }

  if (candidate < clock->last_abs_slot)
    return WATCHER_CLOCK_STALE;
  if (candidate == clock->last_abs_slot) {
    *abs_slot = candidate;
    return WATCHER_CLOCK_DUPLICATE;
  }
  clock->last_abs_slot = candidate;
  *abs_slot = candidate;
  return WATCHER_CLOCK_OK;
}

int watcher_abs_slot_near(uint16_t frame,
                          uint16_t slot,
                          uint32_t slots_per_frame,
                          uint64_t reference_abs_slot,
                          uint64_t *abs_slot)
{
  if (abs_slot == NULL || slots_per_frame == 0 || slots_per_frame > (10u << WATCHER_MAX_NUMEROLOGY)
      || frame >= 1024 || slot >= slots_per_frame)
    return -1;
  const uint64_t period = 1024u * (uint64_t)slots_per_frame;
  const uint64_t base = (uint64_t)frame * slots_per_frame + slot;
  uint64_t candidate = (reference_abs_slot / period) * period + base;
  if (candidate + period / 2 < reference_abs_slot) {
    candidate += period;
  } else if (candidate > reference_abs_slot + period / 2 && candidate >= period) {
    candidate -= period;
  }
  *abs_slot = candidate;
  return 0;
}

int watcher_abs_slot_to_sfn(uint64_t abs_slot,
                            uint32_t slots_per_frame,
                            uint16_t *frame,
                            uint16_t *slot)
{
  if (frame == NULL || slot == NULL || slots_per_frame == 0
      || slots_per_frame > (10u << WATCHER_MAX_NUMEROLOGY))
    return -1;
  const uint64_t in_cycle = abs_slot % (1024u * (uint64_t)slots_per_frame);
  *frame = (uint16_t)(in_cycle / slots_per_frame);
  *slot = (uint16_t)(in_cycle % slots_per_frame);
  return 0;
}

int watcher_transition_config_validate(const watcher_transition_config_t *config)
{
  return config != NULL && config->prepare_timeout_slots > 0 && config->activation_timeout_slots > 0
         && config->commit_lead_slots > 0;
}

int watcher_transition_ctrl_init(watcher_transition_ctrl_t *ctrl,
                                 uint64_t session_id,
                                 uint32_t initial_mode)
{
  if (ctrl == NULL || session_id == 0 || !mode_valid(initial_mode))
    return -1;
  memset(ctrl, 0, sizeof(*ctrl));
  ctrl->session_id = session_id;
  ctrl->stable_mode = initial_mode;
  ctrl->target_mode = initial_mode;
  ctrl->phase = WATCHER_PHASE_ACTIVE;
  return 0;
}

int watcher_transition_endpoint_init(watcher_transition_endpoint_t *endpoint,
                                     watcher_transition_role_t role,
                                     uint64_t session_id,
                                     uint32_t initial_mode)
{
  if (endpoint == NULL || (role != WATCHER_ROLE_GNB && role != WATCHER_ROLE_UE) || session_id == 0
      || !mode_valid(initial_mode))
    return -1;
  memset(endpoint, 0, sizeof(*endpoint));
  endpoint->role = role;
  endpoint->session_id = session_id;
  endpoint->live_mode = initial_mode;
  return 0;
}

static uint64_t role_ack_load(const watcher_transition_ctrl_t *ctrl,
                              watcher_transition_role_t role,
                              int kind)
{
  if (kind == 0)
    return load_u64(role == WATCHER_ROLE_GNB ? &ctrl->gnb_ready_epoch : &ctrl->ue_ready_epoch);
  if (kind == 1)
    return load_u64(role == WATCHER_ROLE_GNB ? &ctrl->gnb_commit_epoch : &ctrl->ue_commit_epoch);
  return load_u64(role == WATCHER_ROLE_GNB ? &ctrl->gnb_active_epoch : &ctrl->ue_active_epoch);
}

static void role_ack_store(watcher_transition_ctrl_t *ctrl,
                           watcher_transition_role_t role,
                           int kind,
                           uint64_t epoch)
{
  if (kind == 0)
    store_u64(role == WATCHER_ROLE_GNB ? &ctrl->gnb_ready_epoch : &ctrl->ue_ready_epoch, epoch);
  else if (kind == 1)
    store_u64(role == WATCHER_ROLE_GNB ? &ctrl->gnb_commit_epoch : &ctrl->ue_commit_epoch, epoch);
  else
    store_u64(role == WATCHER_ROLE_GNB ? &ctrl->gnb_active_epoch : &ctrl->ue_active_epoch, epoch);
}

static int ack_pair_is(const watcher_transition_ctrl_t *ctrl, int kind, uint64_t epoch)
{
  return role_ack_load(ctrl, WATCHER_ROLE_GNB, kind) == epoch
         && role_ack_load(ctrl, WATCHER_ROLE_UE, kind) == epoch;
}

static int ack_valid(uint64_t value, uint64_t epoch)
{
  return value == 0 || value == epoch;
}

static int acks_consistent(const watcher_transition_ctrl_t *ctrl, uint64_t epoch)
{
  return ack_valid(load_u64(&ctrl->gnb_ready_epoch), epoch)
         && ack_valid(load_u64(&ctrl->ue_ready_epoch), epoch)
         && ack_valid(load_u64(&ctrl->gnb_commit_epoch), epoch)
         && ack_valid(load_u64(&ctrl->ue_commit_epoch), epoch)
         && ack_valid(load_u64(&ctrl->gnb_active_epoch), epoch)
         && ack_valid(load_u64(&ctrl->ue_active_epoch), epoch);
}

static watcher_transition_master_event_t master_fault(watcher_transition_ctrl_t *ctrl,
                                                      uint64_t epoch,
                                                      watcher_transition_abort_reason_t reason,
                                                      uint64_t *event_epoch,
                                                      watcher_transition_abort_reason_t *event_reason)
{
  store_u64(&ctrl->abort_epoch, epoch);
  store_u32(&ctrl->abort_reason, reason);
  store_u32(&ctrl->phase, WATCHER_PHASE_FAULT);
  if (event_epoch != NULL)
    *event_epoch = epoch;
  if (event_reason != NULL)
    *event_reason = reason;
  return WATCHER_MASTER_FAULTED;
}

watcher_transition_request_result_t watcher_transition_request(watcher_transition_ctrl_t *ctrl,
                                                               watcher_transition_role_t role,
                                                               uint64_t session_id,
                                                               uint32_t target_mode,
                                                               watcher_transition_request_source_t source,
                                                               uint64_t now_abs_slot,
                                                               const watcher_transition_config_t *config,
                                                               uint64_t *epoch)
{
  if (ctrl == NULL || !watcher_transition_config_validate(config) || !mode_valid(target_mode)
      || (source != WATCHER_REQUEST_MANUAL && source != WATCHER_REQUEST_SCHEDULE))
    return WATCHER_REQUEST_INVALID;
  if (role != WATCHER_ROLE_GNB)
    return WATCHER_REQUEST_UNAUTHORIZED;
  if (load_u64(&ctrl->session_id) != session_id || session_id == 0)
    return WATCHER_REQUEST_STALE_SESSION;

  const watcher_transition_phase_t phase = (watcher_transition_phase_t)load_u32(&ctrl->phase);
  const uint64_t current_epoch = load_u64(&ctrl->request_epoch);
  if (phase == WATCHER_PHASE_FAULT)
    return WATCHER_REQUEST_FAULTED;
  if (phase != WATCHER_PHASE_ACTIVE) {
    if (load_u32(&ctrl->target_mode) == target_mode) {
      if (epoch != NULL)
        *epoch = current_epoch;
      return WATCHER_REQUEST_DUPLICATE;
    }
    return WATCHER_REQUEST_BUSY;
  }

  const uint64_t completed = load_u64(&ctrl->completed_epoch);
  if (current_epoch != completed)
    return WATCHER_REQUEST_INVALID;
  if (load_u32(&ctrl->stable_mode) == target_mode)
    return WATCHER_REQUEST_NOOP;
  if (completed == UINT64_MAX)
    return WATCHER_REQUEST_FAULTED;

  const uint64_t next = completed + 1;
  store_u64(&ctrl->gnb_ready_epoch, 0);
  store_u64(&ctrl->ue_ready_epoch, 0);
  store_u64(&ctrl->gnb_commit_epoch, 0);
  store_u64(&ctrl->ue_commit_epoch, 0);
  store_u64(&ctrl->gnb_active_epoch, 0);
  store_u64(&ctrl->ue_active_epoch, 0);
  store_u64(&ctrl->commit_abs_slot, 0);
  store_u64(&ctrl->abort_epoch, 0);
  store_u32(&ctrl->abort_reason, WATCHER_ABORT_NONE);
  store_u32(&ctrl->target_mode, target_mode);
  store_u32(&ctrl->request_source, source);
  store_u64(&ctrl->deadline_abs_slot, saturating_add(now_abs_slot, config->prepare_timeout_slots));
  store_u64(&ctrl->request_epoch, next);
  store_u32(&ctrl->phase, WATCHER_PHASE_PREPARING); /* publish last */
  if (epoch != NULL)
    *epoch = next;
  return WATCHER_REQUEST_ACCEPTED;
}

watcher_transition_master_event_t watcher_transition_master_step(watcher_transition_ctrl_t *ctrl,
                                                                 uint64_t session_id,
                                                                 uint64_t now_abs_slot,
                                                                 const watcher_transition_config_t *config,
                                                                 uint64_t *event_epoch,
                                                                 watcher_transition_abort_reason_t *event_reason)
{
  if (event_epoch != NULL)
    *event_epoch = 0;
  if (event_reason != NULL)
    *event_reason = WATCHER_ABORT_NONE;
  if (ctrl == NULL || !watcher_transition_config_validate(config) || session_id == 0
      || load_u64(&ctrl->session_id) != session_id)
    return WATCHER_MASTER_FAULTED;

  const watcher_transition_phase_t phase = (watcher_transition_phase_t)load_u32(&ctrl->phase);
  const uint64_t epoch = load_u64(&ctrl->request_epoch);
  if (phase == WATCHER_PHASE_ACTIVE)
    return WATCHER_MASTER_NONE;
  if (phase == WATCHER_PHASE_FAULT) {
    if (event_epoch != NULL)
      *event_epoch = epoch;
    if (event_reason != NULL)
      *event_reason = (watcher_transition_abort_reason_t)load_u32(&ctrl->abort_reason);
    return WATCHER_MASTER_FAULTED;
  }
  if (epoch == 0 || load_u64(&ctrl->completed_epoch) + 1 != epoch || !mode_valid(load_u32(&ctrl->target_mode))
      || !acks_consistent(ctrl, epoch))
    return master_fault(ctrl, epoch, WATCHER_ABORT_PROTOCOL_MISMATCH, event_epoch, event_reason);

  const uint64_t deadline = load_u64(&ctrl->deadline_abs_slot);
  if (phase == WATCHER_PHASE_PREPARING) {
    if (load_u64(&ctrl->gnb_commit_epoch) != 0 || load_u64(&ctrl->ue_commit_epoch) != 0
        || load_u64(&ctrl->gnb_active_epoch) != 0 || load_u64(&ctrl->ue_active_epoch) != 0)
      return master_fault(ctrl, epoch, WATCHER_ABORT_PROTOCOL_MISMATCH, event_epoch, event_reason);
    if (ack_pair_is(ctrl, 0, epoch)) {
      const uint64_t commit = saturating_add(now_abs_slot, config->commit_lead_slots);
      store_u64(&ctrl->commit_abs_slot, commit);
      store_u64(&ctrl->deadline_abs_slot, saturating_add(commit, config->activation_timeout_slots));
      store_u32(&ctrl->phase, WATCHER_PHASE_ARMED);
      if (event_epoch != NULL)
        *event_epoch = epoch;
      return WATCHER_MASTER_ARMED;
    }
    if (now_abs_slot >= deadline) {
      store_u64(&ctrl->abort_epoch, epoch);
      store_u32(&ctrl->abort_reason, WATCHER_ABORT_PREPARE_TIMEOUT);
      store_u64(&ctrl->completed_epoch, epoch);
      store_u32(&ctrl->phase, WATCHER_PHASE_ACTIVE);
      if (event_epoch != NULL)
        *event_epoch = epoch;
      if (event_reason != NULL)
        *event_reason = WATCHER_ABORT_PREPARE_TIMEOUT;
      return WATCHER_MASTER_ABORTED;
    }
    return WATCHER_MASTER_NONE;
  }

  if (phase == WATCHER_PHASE_ARMED) {
    if (ack_pair_is(ctrl, 1, epoch)) {
      store_u32(&ctrl->phase, WATCHER_PHASE_ACTIVATING);
      if (event_epoch != NULL)
        *event_epoch = epoch;
      return WATCHER_MASTER_ACTIVATING;
    }
    if (now_abs_slot >= deadline)
      return master_fault(ctrl, epoch, WATCHER_ABORT_COMMIT_TIMEOUT, event_epoch, event_reason);
    return WATCHER_MASTER_NONE;
  }

  if (phase == WATCHER_PHASE_ACTIVATING) {
    if (!ack_pair_is(ctrl, 1, epoch))
      return master_fault(ctrl, epoch, WATCHER_ABORT_PROTOCOL_MISMATCH, event_epoch, event_reason);
    if (ack_pair_is(ctrl, 2, epoch)) {
      store_u32(&ctrl->stable_mode, load_u32(&ctrl->target_mode));
      store_u64(&ctrl->completed_epoch, epoch);
      store_u32(&ctrl->phase, WATCHER_PHASE_ACTIVE);
      if (event_epoch != NULL)
        *event_epoch = epoch;
      return WATCHER_MASTER_COMPLETED;
    }
    if (now_abs_slot >= deadline)
      return master_fault(ctrl, epoch, WATCHER_ABORT_ACTIVATION_TIMEOUT, event_epoch, event_reason);
    return WATCHER_MASTER_NONE;
  }

  return master_fault(ctrl, epoch, WATCHER_ABORT_PROTOCOL_MISMATCH, event_epoch, event_reason);
}

watcher_transition_endpoint_event_t watcher_transition_endpoint_step(watcher_transition_ctrl_t *ctrl,
                                                                     watcher_transition_endpoint_t *endpoint,
                                                                     uint64_t now_abs_slot,
                                                                     int guard_ok,
                                                                     int backend_ready,
                                                                     uint64_t *event_epoch,
                                                                     uint32_t *event_mode,
                                                                     watcher_transition_abort_reason_t *event_reason)
{
  if (event_epoch != NULL)
    *event_epoch = 0;
  if (event_mode != NULL)
    *event_mode = endpoint != NULL ? endpoint->live_mode : WATCHER_TRANSITION_REAL;
  if (event_reason != NULL)
    *event_reason = WATCHER_ABORT_NONE;
  if (ctrl == NULL || endpoint == NULL || endpoint->session_id == 0
      || load_u64(&ctrl->session_id) != endpoint->session_id) {
    if (endpoint != NULL)
      endpoint->faulted = 1;
    if (event_reason != NULL)
      *event_reason = WATCHER_ABORT_SESSION_MISMATCH;
    return WATCHER_ENDPOINT_FAULTED;
  }
  if (endpoint->faulted)
    return WATCHER_ENDPOINT_FAULTED;

  const watcher_transition_phase_t phase = (watcher_transition_phase_t)load_u32(&ctrl->phase);
  const uint64_t epoch = load_u64(&ctrl->request_epoch);
  const uint32_t stable_mode = load_u32(&ctrl->stable_mode);
  const uint32_t target_mode = load_u32(&ctrl->target_mode);
  if (!mode_valid(stable_mode) || !mode_valid(target_mode)) {
    endpoint->faulted = 1;
    if (event_reason != NULL)
      *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
    return WATCHER_ENDPOINT_FAULTED;
  }
  if (phase == WATCHER_PHASE_FAULT) {
    endpoint->faulted = 1;
    if (event_epoch != NULL)
      *event_epoch = epoch;
    if (event_reason != NULL)
      *event_reason = (watcher_transition_abort_reason_t)load_u32(&ctrl->abort_reason);
    return WATCHER_ENDPOINT_FAULTED;
  }
  if (phase == WATCHER_PHASE_ACTIVE) {
    if (endpoint->live_mode != stable_mode) {
      endpoint->faulted = 1;
      if (event_reason != NULL)
        *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
      return WATCHER_ENDPOINT_FAULTED;
    }
    return WATCHER_ENDPOINT_NONE;
  }
  if (epoch == 0 || load_u64(&ctrl->completed_epoch) + 1 != epoch) {
    endpoint->faulted = 1;
    if (event_reason != NULL)
      *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
    return WATCHER_ENDPOINT_FAULTED;
  }

  if (phase == WATCHER_PHASE_PREPARING) {
    if (endpoint->live_mode != stable_mode) {
      endpoint->faulted = 1;
      if (event_reason != NULL)
        *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
      return WATCHER_ENDPOINT_FAULTED;
    }
    if (guard_ok && endpoint->last_ready_epoch < epoch) {
      role_ack_store(ctrl, (watcher_transition_role_t)endpoint->role, 0, epoch);
      endpoint->last_ready_epoch = epoch;
      if (event_epoch != NULL)
        *event_epoch = epoch;
      if (event_mode != NULL)
        *event_mode = target_mode;
      return WATCHER_ENDPOINT_READY;
    }
    return WATCHER_ENDPOINT_NONE;
  }

  if (phase == WATCHER_PHASE_ARMED) {
    if (endpoint->last_ready_epoch != epoch || role_ack_load(ctrl, (watcher_transition_role_t)endpoint->role, 0) != epoch) {
      endpoint->faulted = 1;
      if (event_reason != NULL)
        *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
      return WATCHER_ENDPOINT_FAULTED;
    }
    const uint64_t commit = load_u64(&ctrl->commit_abs_slot);
    if (commit == 0) {
      endpoint->faulted = 1;
      if (event_reason != NULL)
        *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
      return WATCHER_ENDPOINT_FAULTED;
    }
    if (now_abs_slot >= commit && endpoint->last_commit_epoch < epoch) {
      if (endpoint->live_mode != stable_mode) {
        endpoint->faulted = 1;
        if (event_reason != NULL)
          *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
        return WATCHER_ENDPOINT_FAULTED;
      }
      endpoint->live_mode = target_mode;
      endpoint->last_commit_epoch = epoch;
      role_ack_store(ctrl, (watcher_transition_role_t)endpoint->role, 1, epoch);
      if (event_epoch != NULL)
        *event_epoch = epoch;
      if (event_mode != NULL)
        *event_mode = target_mode;
      return WATCHER_ENDPOINT_APPLY_MODE;
    }
    return WATCHER_ENDPOINT_NONE;
  }

  if (phase == WATCHER_PHASE_ACTIVATING) {
    if (endpoint->last_commit_epoch != epoch || endpoint->live_mode != target_mode
        || role_ack_load(ctrl, (watcher_transition_role_t)endpoint->role, 1) != epoch) {
      endpoint->faulted = 1;
      if (event_reason != NULL)
        *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
      return WATCHER_ENDPOINT_FAULTED;
    }
    if (backend_ready && endpoint->last_active_epoch < epoch) {
      role_ack_store(ctrl, (watcher_transition_role_t)endpoint->role, 2, epoch);
      endpoint->last_active_epoch = epoch;
      if (event_epoch != NULL)
        *event_epoch = epoch;
      if (event_mode != NULL)
        *event_mode = target_mode;
      return WATCHER_ENDPOINT_ACTIVE;
    }
    return WATCHER_ENDPOINT_NONE;
  }

  endpoint->faulted = 1;
  if (event_reason != NULL)
    *event_reason = WATCHER_ABORT_PROTOCOL_MISMATCH;
  return WATCHER_ENDPOINT_FAULTED;
}

const char *watcher_transition_phase_name(watcher_transition_phase_t phase)
{
  switch (phase) {
    case WATCHER_PHASE_ACTIVE: return "ACTIVE";
    case WATCHER_PHASE_PREPARING: return "PREPARING";
    case WATCHER_PHASE_ARMED: return "ARMED";
    case WATCHER_PHASE_ACTIVATING: return "ACTIVATING";
    case WATCHER_PHASE_FAULT: return "FAULT";
  }
  return "UNKNOWN";
}

const char *watcher_transition_abort_reason_name(watcher_transition_abort_reason_t reason)
{
  switch (reason) {
    case WATCHER_ABORT_NONE: return "none";
    case WATCHER_ABORT_PREPARE_TIMEOUT: return "prepare-timeout";
    case WATCHER_ABORT_COMMIT_TIMEOUT: return "commit-timeout";
    case WATCHER_ABORT_ACTIVATION_TIMEOUT: return "activation-timeout";
    case WATCHER_ABORT_PROTOCOL_MISMATCH: return "protocol-mismatch";
    case WATCHER_ABORT_SESSION_MISMATCH: return "session-mismatch";
    case WATCHER_ABORT_SLOT_CLOCK: return "slot-clock";
  }
  return "unknown";
}

const char *watcher_transition_request_result_name(watcher_transition_request_result_t result)
{
  switch (result) {
    case WATCHER_REQUEST_ACCEPTED: return "accepted";
    case WATCHER_REQUEST_NOOP: return "noop";
    case WATCHER_REQUEST_DUPLICATE: return "duplicate";
    case WATCHER_REQUEST_BUSY: return "busy";
    case WATCHER_REQUEST_UNAUTHORIZED: return "unauthorized";
    case WATCHER_REQUEST_INVALID: return "invalid";
    case WATCHER_REQUEST_STALE_SESSION: return "stale-session";
    case WATCHER_REQUEST_FAULTED: return "faulted";
  }
  return "unknown";
}
