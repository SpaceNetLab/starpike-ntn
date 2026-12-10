/* Watcher REAL/LITE runtime mode and SHM transition adapter. */
#include "watcher_mode.h"
#include "watcher_ntn.h"
#include "watcher_sideband.h"
#include "watcher_transition.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

_Static_assert((int)WATCHER_REAL == (int)WATCHER_TRANSITION_REAL, "Watcher mode ABI mismatch");
_Static_assert((int)WATCHER_LITE == (int)WATCHER_TRANSITION_LITE, "Watcher mode ABI mismatch");

#define WATCHER_DEFAULT_COMMIT_LEAD_SLOTS 64u

static _Atomic int g_watcher_live_mode = WATCHER_REAL;
static _Atomic uint64_t g_current_abs_slot;
static _Atomic uint64_t g_route_epoch;
static _Atomic uint64_t g_route_before_epoch;
static _Atomic uint64_t g_route_commit_abs_slot;
static _Atomic uint32_t g_route_before_mode;
static _Atomic uint32_t g_route_after_mode;
static _Atomic uint32_t g_route_seq;
static _Atomic uint64_t g_progress_epoch;
static _Atomic uint32_t g_progress_mask;
static _Atomic uint64_t g_backend_counts[2][5];
static _Atomic uint64_t g_dual_backend_slots;
static _Atomic uint64_t g_route_mismatch;
static _Atomic uint64_t g_sideband_stale;
static _Atomic uint64_t g_sideband_missing;
static _Atomic uint64_t g_native_ready_epoch;
static _Atomic uint64_t g_native_ready_last_abs_slot;
static _Atomic uint32_t g_native_ready_observations;
static _Atomic uint64_t g_native_maintenance_event_epoch;

#define WATCHER_ACCOUNTING_SLOTS 512u
typedef struct {
  uint64_t tag;
  uint32_t real_mask;
  uint32_t lite_mask;
} watcher_accounting_slot_t;
static watcher_accounting_slot_t g_accounting[WATCHER_ACCOUNTING_SLOTS];
static pthread_mutex_t g_accounting_lock = PTHREAD_MUTEX_INITIALIZER;

static int g_watcher_inited;
static int g_is_gnb;
static int g_faulted;
static int g_last_desired;
static int g_clock_ready;
static uint32_t g_poll_div;
static uint32_t g_counter_div;
static uint32_t g_native_ready_required;
static uint32_t g_native_maintenance_period_slots;
static uint32_t g_native_maintenance_offset_slots;
static watcher_sb_shm_t *g_sb;
static watcher_transition_endpoint_t g_endpoint;
static watcher_transition_config_t g_config;
static watcher_slot_clock_t g_clock;

static int ensure_clock(int slots_per_frame);

static const char *mode_name(int mode)
{
  return mode == WATCHER_LITE ? "LITE" : "REAL";
}

static const char *role_name(void)
{
  return g_is_gnb ? "gNB" : "UE";
}

static uint64_t env_u64(const char *name, uint64_t fallback)
{
  const char *value = getenv(name);
  if (value == NULL || *value == '\0')
    return fallback;
  char *end = NULL;
  unsigned long long parsed = strtoull(value, &end, 10);
  return end != value && *end == '\0' && parsed > 0 ? (uint64_t)parsed : fallback;
}

static uint64_t env_u64_allow_zero(const char *name, uint64_t fallback)
{
  const char *value = getenv(name);
  if (value == NULL || *value == '\0' || *value == '-')
    return fallback;
  char *end = NULL;
  unsigned long long parsed = strtoull(value, &end, 10);
  return end != value && *end == '\0' ? (uint64_t)parsed : fallback;
}

static void event_times(uint64_t *wall_ns, uint64_t *mono_ns)
{
  struct timespec wall = {0};
  struct timespec mono = {0};
  clock_gettime(CLOCK_REALTIME, &wall);
  clock_gettime(CLOCK_MONOTONIC, &mono);
  *wall_ns = (uint64_t)wall.tv_sec * 1000000000ULL + (uint32_t)wall.tv_nsec;
  *mono_ns = (uint64_t)mono.tv_sec * 1000000000ULL + (uint32_t)mono.tv_nsec;
}

static void log_event(const char *event,
                      uint64_t epoch,
                      int target_mode,
                      watcher_transition_abort_reason_t reason,
                      int frame,
                      int slot,
                      int slots_per_frame)
{
  uint64_t wall_ns = 0, mono_ns = 0;
  event_times(&wall_ns, &mono_ns);
  const uint64_t session = watcher_mode_session_id();
  const uint64_t commit = g_sb == NULL ? 0 : __atomic_load_n(&g_sb->transition.commit_abs_slot, __ATOMIC_ACQUIRE);
  const uint32_t phase = g_sb == NULL ? WATCHER_PHASE_FAULT
                                     : __atomic_load_n(&g_sb->transition.phase, __ATOMIC_ACQUIRE);
  const int from_mode = target_mode == WATCHER_LITE ? WATCHER_REAL : WATCHER_LITE;
  fprintf(stderr,
          "[WATCHER_EVT] {\"schema\":\"watcher.transition.v1\",\"wall_ns\":%llu,"
          "\"mono_ns\":%llu,\"session_id\":%llu,\"role\":\"%s\",\"event\":\"%s\","
          "\"epoch\":%llu,\"from_mode\":\"%s\",\"to_mode\":\"%s\",\"phase\":\"%s\","
          "\"commit_abs_slot\":%llu,\"frame\":%d,\"slot\":%d,\"slots_per_frame\":%d,"
          "\"reason\":\"%s\"}\n",
          (unsigned long long)wall_ns,
          (unsigned long long)mono_ns,
          (unsigned long long)session,
          role_name(),
          event,
          (unsigned long long)epoch,
          mode_name(from_mode),
          mode_name(target_mode),
          watcher_transition_phase_name((watcher_transition_phase_t)phase),
          (unsigned long long)commit,
          frame,
          slot,
          slots_per_frame,
          watcher_transition_abort_reason_name(reason));
  fflush(stderr);
}

static void log_counter_snapshot(uint64_t epoch, int mode)
{
  uint64_t wall_ns = 0, mono_ns = 0;
  event_times(&wall_ns, &mono_ns);
  fprintf(stderr,
          "[WATCHER_COUNTER] {\"schema\":\"watcher.backend.v2\",\"wall_ns\":%llu,"
          "\"mono_ns\":%llu,\"session_id\":%llu,\"role\":\"%s\",\"epoch\":%llu,"
          "\"mode\":\"%s\",\"real_tx\":%llu,\"real_rx\":%llu,"
          "\"real_control\":%llu,\"real_transport\":%llu,\"real_peer\":%llu,"
          "\"lite_tx\":%llu,\"lite_rx\":%llu,\"lite_control\":%llu,"
          "\"lite_transport\":%llu,\"lite_peer\":%llu,"
          "\"dual_backend_slots\":%llu,\"route_mismatch\":%llu,"
          "\"sideband_stale\":%llu,\"sideband_missing\":%llu}\n",
          (unsigned long long)wall_ns,
          (unsigned long long)mono_ns,
          (unsigned long long)watcher_mode_session_id(),
          role_name(),
          (unsigned long long)epoch,
          mode_name(mode),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_REAL][0], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_REAL][1], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_REAL][2], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_REAL][3], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_REAL][4], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_LITE][0], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_LITE][1], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_LITE][2], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_LITE][3], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_backend_counts[WATCHER_LITE][4], memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_dual_backend_slots, memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_route_mismatch, memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_sideband_stale, memory_order_relaxed),
          (unsigned long long)atomic_load_explicit(&g_sideband_missing, memory_order_relaxed));
  fflush(stderr);
}

static const char *ctrl_path(void)
{
  static char path[128];
  const char *configured = getenv("WATCHER_CTRL");
  if (configured != NULL && *configured != '\0')
    return configured;
  const char *pair = getenv("WATCHER_PAIR_ID");
  snprintf(path, sizeof(path), "/tmp/watcher_ctrl_%d", pair != NULL ? atoi(pair) : 0);
  return path;
}

static int poll_control_file(void)
{
  FILE *stream = fopen(ctrl_path(), "r");
  if (stream == NULL)
    return -1;
  const int value = fgetc(stream);
  fclose(stream);
  if (value == '0')
    return WATCHER_REAL;
  if (value == '1')
    return WATCHER_LITE;
  return -1;
}

void watcher_mode_init(const char *role)
{
  if (g_watcher_inited)
    return;
  g_watcher_inited = 1;
  g_is_gnb = role != NULL && strcmp(role, "gNB") == 0;

  int initial_mode = WATCHER_REAL;
  const char *mode_env = getenv("WATCHER_MODE");
  if (mode_env != NULL && atoi(mode_env) == WATCHER_LITE)
    initial_mode = WATCHER_LITE;
  const char *pair_env = getenv("WATCHER_PAIR_ID");
  const int pair_id = pair_env != NULL ? atoi(pair_env) : 0;

  g_config.prepare_timeout_slots = env_u64("WATCHER_TRANSITION_PREPARE_TIMEOUT_SLOTS", 500);
  g_config.activation_timeout_slots = env_u64("WATCHER_TRANSITION_ACTIVATION_TIMEOUT_SLOTS", 500);
  g_config.commit_lead_slots =
      env_u64("WATCHER_TRANSITION_COMMIT_LEAD_SLOTS", WATCHER_DEFAULT_COMMIT_LEAD_SLOTS);
  const uint64_t native_ready_required = env_u64("WATCHER_NATIVE_READY_COUNT", 2);
  g_native_ready_required = native_ready_required > UINT32_MAX ? UINT32_MAX : (uint32_t)native_ready_required;
  const uint64_t maintenance_period = env_u64_allow_zero("WATCHER_NATIVE_MAINTENANCE_PERIOD_SLOTS", 0);
  const uint64_t maintenance_offset = env_u64_allow_zero("WATCHER_NATIVE_MAINTENANCE_OFFSET_SLOTS", 0);
  g_native_maintenance_period_slots = maintenance_period > UINT32_MAX ? 0 : (uint32_t)maintenance_period;
  g_native_maintenance_offset_slots = maintenance_offset > UINT32_MAX ? 0 : (uint32_t)maintenance_offset;
  if (g_native_maintenance_period_slots > 0)
    g_native_maintenance_offset_slots %= g_native_maintenance_period_slots;
  else
    g_native_maintenance_offset_slots = 0;

  g_sb = g_is_gnb ? watcher_sb_open_master(pair_id, initial_mode) : watcher_sb_open_follower(pair_id, 15000);
  if (g_sb == NULL) {
    g_faulted = 1;
    fprintf(stderr, "[WATCHER] %s failed to initialize sideband; transition engine disabled\n", role_name());
    return;
  }
  const uint64_t session = watcher_sb_session_id(g_sb);
  const int shared_mode = (int)__atomic_load_n(&g_sb->transition.stable_mode, __ATOMIC_ACQUIRE);
  if (shared_mode != initial_mode) {
    fprintf(stderr,
            "[WATCHER] %s initial mode mismatch env=%s shared=%s; using shared mode\n",
            role_name(),
            mode_name(initial_mode),
            mode_name(shared_mode));
    initial_mode = shared_mode;
  }
  if (watcher_transition_endpoint_init(&g_endpoint,
                                       g_is_gnb ? WATCHER_ROLE_GNB : WATCHER_ROLE_UE,
                                       session,
                                       initial_mode)
      != 0) {
    g_faulted = 1;
    return;
  }
  atomic_store_explicit(&g_watcher_live_mode, initial_mode, memory_order_release);
  atomic_store_explicit(&g_route_before_mode, initial_mode, memory_order_relaxed);
  atomic_store_explicit(&g_route_after_mode, initial_mode, memory_order_relaxed);
  g_last_desired = initial_mode;

  fprintf(stderr,
          "[WATCHER] %s init: mode=%s session=%llu ctrl=%s prepare_timeout=%llu activation_timeout=%llu lead=%llu native_ready=%u native_maintenance=%u@%u\n",
          role_name(),
          mode_name(initial_mode),
          (unsigned long long)session,
          ctrl_path(),
          (unsigned long long)g_config.prepare_timeout_slots,
          (unsigned long long)g_config.activation_timeout_slots,
          (unsigned long long)g_config.commit_lead_slots,
          g_native_ready_required,
          g_native_maintenance_period_slots,
          g_native_maintenance_offset_slots);
  fflush(stderr);
  log_counter_snapshot(0, initial_mode);
  watcher_ntn_init(role);
}

int watcher_mode_get(void)
{
  return atomic_load_explicit(&g_watcher_live_mode, memory_order_acquire);
}

uint64_t watcher_mode_session_id(void)
{
  return g_sb == NULL ? 0 : watcher_sb_session_id(g_sb);
}

uint64_t watcher_mode_epoch(void)
{
  return g_sb == NULL ? 0 : __atomic_load_n(&g_sb->transition.request_epoch, __ATOMIC_ACQUIRE);
}

int watcher_dci_sideband_enabled(void)
{
  static int cached = -1;
  if (cached < 0) {
    const char *value = getenv("WATCHER_DCI_SIDEBAND");
    cached = value != NULL && atoi(value) == 1;
  }
  return cached;
}

static int native_return_phase(uint32_t *phase_out, uint64_t *epoch_out)
{
  if (g_is_gnb || g_faulted || g_sb == NULL || watcher_mode_get() != WATCHER_LITE
      || !watcher_dci_sideband_enabled())
    return 0;
  const uint32_t phase = __atomic_load_n(&g_sb->transition.phase, __ATOMIC_ACQUIRE);
  const uint32_t stable = __atomic_load_n(&g_sb->transition.stable_mode, __ATOMIC_ACQUIRE);
  const uint32_t target = __atomic_load_n(&g_sb->transition.target_mode, __ATOMIC_ACQUIRE);
  const uint64_t epoch = __atomic_load_n(&g_sb->transition.request_epoch, __ATOMIC_ACQUIRE);
  if ((phase != WATCHER_PHASE_PREPARING && phase != WATCHER_PHASE_ARMED) || stable != WATCHER_LITE
      || target != WATCHER_REAL || epoch == 0)
    return 0;
  if (phase_out != NULL)
    *phase_out = phase;
  if (epoch_out != NULL)
    *epoch_out = epoch;
  return 1;
}

int watcher_mode_native_prewarm(void)
{
  return native_return_phase(NULL, NULL);
}

static int native_maintenance_slot(uint64_t abs_slot)
{
  if (g_is_gnb || g_faulted || g_sb == NULL || watcher_mode_get() != WATCHER_LITE
      || !watcher_dci_sideband_enabled() || g_native_maintenance_period_slots == 0)
    return 0;
  const uint32_t phase = __atomic_load_n(&g_sb->transition.phase, __ATOMIC_ACQUIRE);
  const uint32_t stable = __atomic_load_n(&g_sb->transition.stable_mode, __ATOMIC_ACQUIRE);
  return phase == WATCHER_PHASE_ACTIVE && stable == WATCHER_LITE
         && abs_slot % g_native_maintenance_period_slots == g_native_maintenance_offset_slots;
}

int watcher_mode_native_maintenance(void)
{
  return native_maintenance_slot(atomic_load_explicit(&g_current_abs_slot, memory_order_acquire));
}

void watcher_mode_report_native_maintenance(int frame, int slot, int slots_per_frame)
{
  if (!watcher_mode_native_maintenance())
    return;
  const uint64_t epoch = watcher_mode_epoch();
  if (epoch == 0 || atomic_load_explicit(&g_native_maintenance_event_epoch, memory_order_acquire) == epoch)
    return;
  atomic_store_explicit(&g_native_maintenance_event_epoch, epoch, memory_order_release);
  fprintf(stderr,
          "[WATCHER] UE native PBCH maintenance established epoch %llu at %d.%d\n",
          (unsigned long long)epoch,
          frame,
          slot);
  log_event("native_maintenance", epoch, WATCHER_LITE, WATCHER_ABORT_NONE, frame, slot, slots_per_frame);
}

void watcher_mode_report_native_ready(int frame, int slot, int slots_per_frame)
{
  uint64_t epoch = 0;
  if (!native_return_phase(NULL, &epoch) || ensure_clock(slots_per_frame) != 0)
    return;
  const uint64_t reference = atomic_load_explicit(&g_current_abs_slot, memory_order_acquire);
  uint64_t abs_slot = 0;
  if (watcher_abs_slot_near((uint16_t)frame,
                            (uint16_t)slot,
                            (uint32_t)slots_per_frame,
                            reference,
                            &abs_slot)
      != 0)
    return;

  if (atomic_load_explicit(&g_native_ready_epoch, memory_order_acquire) != epoch) {
    atomic_store_explicit(&g_native_ready_observations, 0, memory_order_relaxed);
    atomic_store_explicit(&g_native_ready_last_abs_slot, UINT64_MAX, memory_order_relaxed);
    atomic_store_explicit(&g_native_ready_epoch, epoch, memory_order_release);
  }
  if (atomic_load_explicit(&g_native_ready_last_abs_slot, memory_order_acquire) == abs_slot)
    return;
  atomic_store_explicit(&g_native_ready_last_abs_slot, abs_slot, memory_order_release);
  const uint32_t observations =
      atomic_fetch_add_explicit(&g_native_ready_observations, 1, memory_order_acq_rel) + 1;
  fprintf(stderr,
          "[WATCHER] UE native PBCH warmup epoch %llu observation %u/%u at %d.%d\n",
          (unsigned long long)epoch,
          observations,
          g_native_ready_required,
          frame,
          slot);
  if (observations == g_native_ready_required)
    log_event("native_ready", epoch, WATCHER_REAL, WATCHER_ABORT_NONE, frame, slot, slots_per_frame);
}

static int endpoint_prepare_guard(int guard_ok)
{
  if (!guard_ok)
    return 0;
  uint32_t phase = WATCHER_PHASE_ACTIVE;
  uint64_t epoch = 0;
  if (!native_return_phase(&phase, &epoch) || phase != WATCHER_PHASE_PREPARING)
    return 1;
  return atomic_load_explicit(&g_native_ready_epoch, memory_order_acquire) == epoch
         && atomic_load_explicit(&g_native_ready_observations, memory_order_acquire) >= g_native_ready_required;
}

int watcher_skip_rx_channel(void)
{
  if (watcher_mode_get() != WATCHER_LITE)
    return 0;
  /* Re-enable the native receive/channel path during a coordinated return to
   * REAL.  RF read happens before the UE's canonical transition tick, so this
   * PREPARING/ARMED prewarm is required for the commit slot to contain usable
   * native samples. */
  if (g_sb != NULL) {
    const uint32_t phase = __atomic_load_n(&g_sb->transition.phase, __ATOMIC_ACQUIRE);
    const uint32_t target = __atomic_load_n(&g_sb->transition.target_mode, __ATOMIC_ACQUIRE);
    if (phase != WATCHER_PHASE_ACTIVE && target == WATCHER_REAL)
      return 0;
    /* RF read precedes the canonical UE slot tick. Open only the next serving
     * SSB slot so shadow PBCH can keep native timing/frequency warm at low duty
     * cycle while the sideband remains the sole service backend. */
    const uint64_t next_abs_slot = atomic_load_explicit(&g_current_abs_slot, memory_order_acquire) + 1;
    if (native_maintenance_slot(next_abs_slot))
      return 0;
  }
  return g_is_gnb || watcher_dci_sideband_enabled();
}

int watcher_skip_iq_transport(void)
{
  static int no_radio = -1;
  if (no_radio < 0) {
    const char *value = getenv("WATCHER_NO_RADIO");
    no_radio = value != NULL && atoi(value) == 1;
  }
  if (!no_radio || watcher_mode_get() != WATCHER_LITE || !watcher_dci_sideband_enabled() || g_sb == NULL)
    return 0;
  const uint64_t epoch = __atomic_load_n(&g_sb->transition.request_epoch, __ATOMIC_ACQUIRE);
  if (epoch == 0)
    return 0;
  const uint64_t gnb_epoch = __atomic_load_n(&g_sb->transition.gnb_commit_epoch, __ATOMIC_ACQUIRE);
  const uint64_t ue_epoch = __atomic_load_n(&g_sb->transition.ue_commit_epoch, __ATOMIC_ACQUIRE);
  return gnb_epoch == epoch && ue_epoch == epoch;
}

static int ensure_clock(int slots_per_frame)
{
  if (slots_per_frame <= 0)
    return -1;
  if (!g_clock_ready) {
    if (watcher_slot_clock_init(&g_clock, (uint32_t)slots_per_frame) != 0)
      return -1;
    g_clock_ready = 1;
    return 0;
  }
  return g_clock.slots_per_frame == (uint32_t)slots_per_frame ? 0 : -1;
}

/* The gNB publishes the numerology contract once.  A follower may briefly see
 * zero before the master's first canonical tick and simply retries next slot. */
static int ensure_shared_slots_per_frame(int is_master, int slots_per_frame)
{
  if (g_sb == NULL || slots_per_frame <= 0)
    return -1;
  uint32_t shared = __atomic_load_n(&g_sb->transition.slots_per_frame, __ATOMIC_ACQUIRE);
  if (shared == 0 && is_master) {
    uint32_t expected = 0;
    (void)__atomic_compare_exchange_n(&g_sb->transition.slots_per_frame,
                                      &expected,
                                      (uint32_t)slots_per_frame,
                                      0,
                                      __ATOMIC_RELEASE,
                                      __ATOMIC_ACQUIRE);
    shared = __atomic_load_n(&g_sb->transition.slots_per_frame, __ATOMIC_ACQUIRE);
  }
  if (shared == 0)
    return 1;
  return shared == (uint32_t)slots_per_frame ? 0 : -1;
}

int watcher_mode_snapshot(int frame,
                          int slot,
                          int slots_per_frame,
                          watcher_mode_snapshot_t *snapshot)
{
  if (snapshot == NULL || g_faulted || g_sb == NULL)
    return -1;
  const uint64_t reference = atomic_load_explicit(&g_current_abs_slot, memory_order_acquire);
  uint64_t abs_slot = 0;
  if (watcher_abs_slot_near((uint16_t)frame,
                            (uint16_t)slot,
                            (uint32_t)slots_per_frame,
                            reference,
                            &abs_slot)
      != 0)
    return -1;
  uint64_t route_epoch = 0;
  uint64_t before_epoch = 0;
  uint64_t commit = 0;
  int before = WATCHER_REAL;
  int after = WATCHER_REAL;
  int consistent = 0;
  for (int retry = 0; retry < 8; retry++) {
    const uint32_t seq1 = atomic_load_explicit(&g_route_seq, memory_order_acquire);
    if (seq1 & 1u)
      continue;
    route_epoch = atomic_load_explicit(&g_route_epoch, memory_order_relaxed);
    before_epoch = atomic_load_explicit(&g_route_before_epoch, memory_order_relaxed);
    commit = atomic_load_explicit(&g_route_commit_abs_slot, memory_order_relaxed);
    before = (int)atomic_load_explicit(&g_route_before_mode, memory_order_relaxed);
    after = (int)atomic_load_explicit(&g_route_after_mode, memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    const uint32_t seq2 = atomic_load_explicit(&g_route_seq, memory_order_relaxed);
    if (seq1 == seq2 && !(seq2 & 1u)) {
      consistent = 1;
      break;
    }
  }
  if (!consistent)
    return -1;
  snapshot->mode = route_epoch != 0 && abs_slot >= commit ? after : before;
  /* Publishing a new descriptor at ARMED must not relabel already-produced
   * pre-commit LITE sideband frames with the new epoch.  Those frames remain
   * part of the last completed route until the exact commit slot. */
  snapshot->epoch = route_epoch != 0 && abs_slot >= commit ? route_epoch : before_epoch;
  snapshot->abs_slot = abs_slot;
  snapshot->commit_abs_slot = commit;
  snapshot->phase = __atomic_load_n(&g_sb->transition.phase, __ATOMIC_ACQUIRE);
  return 0;
}

static uint32_t backend_required_mask(void)
{
  const uint32_t target = g_sb == NULL ? WATCHER_REAL
                                      : __atomic_load_n(&g_sb->transition.target_mode, __ATOMIC_ACQUIRE);
  uint32_t required = g_is_gnb ? WATCHER_BACKEND_TX | WATCHER_BACKEND_RX
                               : WATCHER_BACKEND_TX | WATCHER_BACKEND_RX | WATCHER_BACKEND_CONTROL;
  if (target == WATCHER_REAL)
    required |= WATCHER_BACKEND_TRANSPORT;
  else
    required |= WATCHER_BACKEND_PEER;
  return required;
}

static void account_backend(uint64_t abs_slot, int mode, uint32_t progress_bits)
{
  const uint64_t tag = abs_slot + 1;
  watcher_accounting_slot_t *entry = &g_accounting[abs_slot % WATCHER_ACCOUNTING_SLOTS];
  pthread_mutex_lock(&g_accounting_lock);
  if (entry->tag != tag) {
    entry->tag = tag;
    entry->real_mask = 0;
    entry->lite_mask = 0;
  }
  uint32_t *mode_mask = mode == WATCHER_REAL ? &entry->real_mask : &entry->lite_mask;
  const uint32_t new_bits = progress_bits & ~*mode_mask;
  const uint32_t old_overlap = entry->real_mask & entry->lite_mask;
  *mode_mask |= progress_bits;
  const uint32_t new_overlap = entry->real_mask & entry->lite_mask;
  if (old_overlap == 0 && new_overlap != 0)
    atomic_fetch_add_explicit(&g_dual_backend_slots, 1, memory_order_relaxed);
  for (unsigned bit = 0; bit < 5; bit++) {
    if (new_bits & (1u << bit))
      atomic_fetch_add_explicit(&g_backend_counts[mode][bit], 1, memory_order_relaxed);
  }
  pthread_mutex_unlock(&g_accounting_lock);
}

void watcher_mode_report_sideband_missing(void)
{
  atomic_fetch_add_explicit(&g_sideband_missing, 1, memory_order_relaxed);
}

void watcher_mode_report_sideband_stale(void)
{
  atomic_fetch_add_explicit(&g_sideband_stale, 1, memory_order_relaxed);
}

void watcher_mode_report_backend(int mode,
                                 uint32_t progress_bits,
                                 int frame,
                                 int slot,
                                 int slots_per_frame)
{
  progress_bits &= WATCHER_BACKEND_TX | WATCHER_BACKEND_RX | WATCHER_BACKEND_CONTROL
                   | WATCHER_BACKEND_TRANSPORT | WATCHER_BACKEND_PEER;
  if (g_faulted || g_sb == NULL || (mode != WATCHER_REAL && mode != WATCHER_LITE) || progress_bits == 0)
    return;
  watcher_mode_snapshot_t snapshot;
  if (watcher_mode_snapshot(frame, slot, slots_per_frame, &snapshot) != 0) {
    atomic_fetch_add_explicit(&g_route_mismatch, 1, memory_order_relaxed);
    return;
  }
  account_backend(snapshot.abs_slot, mode, progress_bits);
  if (snapshot.mode != mode) {
    atomic_fetch_add_explicit(&g_route_mismatch, 1, memory_order_relaxed);
    return;
  }
  const uint64_t epoch = __atomic_load_n(&g_sb->transition.request_epoch, __ATOMIC_ACQUIRE);
  const uint32_t target = __atomic_load_n(&g_sb->transition.target_mode, __ATOMIC_ACQUIRE);
  const uint64_t committed = __atomic_load_n(g_is_gnb ? &g_sb->transition.gnb_commit_epoch
                                                       : &g_sb->transition.ue_commit_epoch,
                                               __ATOMIC_ACQUIRE);
  if (epoch == 0 || snapshot.epoch != epoch || committed != epoch || target != (uint32_t)mode
      || snapshot.abs_slot < snapshot.commit_abs_slot)
    return;
  uint64_t progress_epoch = atomic_load_explicit(&g_progress_epoch, memory_order_acquire);
  if (progress_epoch != epoch) {
    atomic_store_explicit(&g_progress_mask, 0, memory_order_relaxed);
    atomic_store_explicit(&g_progress_epoch, epoch, memory_order_release);
  }
  atomic_fetch_or_explicit(&g_progress_mask, progress_bits, memory_order_acq_rel);
}

static int backend_ready(void)
{
  if (g_sb == NULL)
    return 0;
  const uint64_t epoch = __atomic_load_n(&g_sb->transition.request_epoch, __ATOMIC_ACQUIRE);
  return atomic_load_explicit(&g_progress_epoch, memory_order_acquire) == epoch
         && (atomic_load_explicit(&g_progress_mask, memory_order_acquire) & backend_required_mask())
                == backend_required_mask();
}

/* Publish the immutable per-slot route as soon as an epoch is ARMED.  OAI
 * schedules TX work ahead of the canonical RX clock, so waiting until the
 * endpoint itself reaches commit would let a future post-commit TX slot run on
 * the source backend.  g_watcher_live_mode remains unchanged until commit; it
 * is only a coarse compatibility/status value. */
static void publish_route_descriptor(uint64_t epoch,
                                     uint64_t old_epoch,
                                     int old_mode,
                                     int new_mode,
                                     uint64_t commit)
{
  atomic_fetch_add_explicit(&g_route_seq, 1, memory_order_acq_rel);
  atomic_store_explicit(&g_route_before_epoch, old_epoch, memory_order_relaxed);
  atomic_store_explicit(&g_route_before_mode, old_mode, memory_order_relaxed);
  atomic_store_explicit(&g_route_after_mode, new_mode, memory_order_relaxed);
  atomic_store_explicit(&g_route_commit_abs_slot, commit, memory_order_relaxed);
  atomic_store_explicit(&g_route_epoch, epoch, memory_order_relaxed);
  atomic_fetch_add_explicit(&g_route_seq, 1, memory_order_release);
  atomic_store_explicit(&g_progress_mask, 0, memory_order_relaxed);
  atomic_store_explicit(&g_progress_epoch, epoch, memory_order_release);
}

static int refresh_armed_route(void)
{
  if (g_sb == NULL)
    return -1;
  const uint32_t phase = __atomic_load_n(&g_sb->transition.phase, __ATOMIC_ACQUIRE);
  if (phase != WATCHER_PHASE_ARMED && phase != WATCHER_PHASE_ACTIVATING)
    return 0;
  const uint64_t epoch = __atomic_load_n(&g_sb->transition.request_epoch, __ATOMIC_ACQUIRE);
  if (epoch == 0 || atomic_load_explicit(&g_route_epoch, memory_order_acquire) == epoch)
    return 0;
  const uint64_t commit = __atomic_load_n(&g_sb->transition.commit_abs_slot, __ATOMIC_ACQUIRE);
  const uint64_t old_epoch = __atomic_load_n(&g_sb->transition.completed_epoch, __ATOMIC_ACQUIRE);
  const int old_mode = (int)__atomic_load_n(&g_sb->transition.stable_mode, __ATOMIC_ACQUIRE);
  const int new_mode = (int)__atomic_load_n(&g_sb->transition.target_mode, __ATOMIC_ACQUIRE);
  if (commit == 0 || (old_mode != WATCHER_REAL && old_mode != WATCHER_LITE)
      || (new_mode != WATCHER_REAL && new_mode != WATCHER_LITE) || old_mode == new_mode)
    return -1;
  publish_route_descriptor(epoch, old_epoch, old_mode, new_mode, commit);
  return 0;
}

static int activate_route(uint64_t epoch, int new_mode)
{
  if (refresh_armed_route() != 0 || atomic_load_explicit(&g_route_epoch, memory_order_acquire) != epoch
      || atomic_load_explicit(&g_route_after_mode, memory_order_relaxed) != (uint32_t)new_mode)
    return -1;
  atomic_store_explicit(&g_watcher_live_mode, new_mode, memory_order_release);
  return 0;
}

static void handle_request(uint64_t abs_slot, int frame, int slot, int slots_per_frame)
{
  int desired = watcher_ntn_desired_mode();
  watcher_transition_request_source_t source = WATCHER_REQUEST_SCHEDULE;
  if (desired < 0) {
    desired = poll_control_file();
    source = WATCHER_REQUEST_MANUAL;
  }
  if (desired < 0 || desired == g_last_desired)
    return;
  uint64_t epoch = 0;
  watcher_transition_request_result_t result = watcher_transition_request(&g_sb->transition,
                                                                          WATCHER_ROLE_GNB,
                                                                          watcher_mode_session_id(),
                                                                          (uint32_t)desired,
                                                                          source,
                                                                          abs_slot,
                                                                          &g_config,
                                                                          &epoch);
  if (result == WATCHER_REQUEST_ACCEPTED) {
    g_last_desired = desired;
    log_event("request_accepted", epoch, desired, WATCHER_ABORT_NONE, frame, slot, slots_per_frame);
  } else if (result == WATCHER_REQUEST_NOOP || result == WATCHER_REQUEST_DUPLICATE) {
    g_last_desired = desired;
    log_event("request_rejected", epoch, desired, WATCHER_ABORT_NONE, frame, slot, slots_per_frame);
  } else {
    log_event("request_rejected", epoch, desired, WATCHER_ABORT_PROTOCOL_MISMATCH, frame, slot, slots_per_frame);
  }
}

void watcher_mode_tick_spf(int is_master,
                           int cur_frame,
                           int cur_slot,
                           int slots_per_frame,
                           int guard_ok)
{
  if (!g_watcher_inited)
    watcher_mode_init(is_master ? "gNB" : "UE");
  if (g_faulted || g_sb == NULL || ensure_clock(slots_per_frame) != 0) {
    g_faulted = 1;
    return;
  }
  const int shared_spf = ensure_shared_slots_per_frame(is_master, slots_per_frame);
  if (shared_spf > 0)
    return;
  if (shared_spf < 0) {
    log_event("fault",
              watcher_mode_epoch(),
              watcher_mode_get(),
              WATCHER_ABORT_PROTOCOL_MISMATCH,
              cur_frame,
              cur_slot,
              slots_per_frame);
    g_faulted = 1;
    return;
  }
  uint64_t abs_slot = 0;
  watcher_clock_result_t clock_result = watcher_slot_clock_observe(&g_clock,
                                                                   (uint16_t)cur_frame,
                                                                   (uint16_t)cur_slot,
                                                                   &abs_slot);
  if (clock_result == WATCHER_CLOCK_INVALID || clock_result == WATCHER_CLOCK_STALE) {
    log_event("fault",
              watcher_mode_epoch(),
              watcher_mode_get(),
              WATCHER_ABORT_SLOT_CLOCK,
              cur_frame,
              cur_slot,
              slots_per_frame);
    g_faulted = 1;
    return;
  }
  atomic_store_explicit(&g_current_abs_slot, abs_slot, memory_order_release);

  if (++g_counter_div >= (uint32_t)slots_per_frame * 100u) {
    g_counter_div = 0;
    log_counter_snapshot(watcher_mode_epoch(), watcher_mode_get());
  }

  if (is_master) {
    watcher_ntn_tick();
    if (++g_poll_div >= (uint32_t)slots_per_frame) {
      g_poll_div = 0;
      handle_request(abs_slot, cur_frame, cur_slot, slots_per_frame);
    }
  }

  /* Followers learn the route descriptor through SHM.  The master also calls
   * this on later ticks; the tick that creates ARMED publishes explicitly below. */
  if (refresh_armed_route() != 0) {
    log_event("fault",
              watcher_mode_epoch(),
              watcher_mode_get(),
              WATCHER_ABORT_PROTOCOL_MISMATCH,
              cur_frame,
              cur_slot,
              slots_per_frame);
    g_faulted = 1;
    return;
  }

  uint64_t event_epoch = 0;
  uint32_t event_mode = watcher_mode_get();
  watcher_transition_abort_reason_t reason = WATCHER_ABORT_NONE;
  watcher_transition_endpoint_event_t endpoint_event = watcher_transition_endpoint_step(&g_sb->transition,
                                                                                         &g_endpoint,
                                                                                         abs_slot,
                                                                                         endpoint_prepare_guard(guard_ok),
                                                                                         backend_ready(),
                                                                                         &event_epoch,
                                                                                         &event_mode,
                                                                                         &reason);
  if (endpoint_event == WATCHER_ENDPOINT_READY) {
    log_event("ready", event_epoch, (int)event_mode, reason, cur_frame, cur_slot, slots_per_frame);
  } else if (endpoint_event == WATCHER_ENDPOINT_APPLY_MODE) {
    if (activate_route(event_epoch, (int)event_mode) != 0) {
      log_event("fault",
                event_epoch,
                (int)event_mode,
                WATCHER_ABORT_PROTOCOL_MISMATCH,
                cur_frame,
                cur_slot,
                slots_per_frame);
      g_faulted = 1;
      return;
    }
    log_event("commit", event_epoch, (int)event_mode, reason, cur_frame, cur_slot, slots_per_frame);
  } else if (endpoint_event == WATCHER_ENDPOINT_ACTIVE) {
    log_event("backend_ready", event_epoch, (int)event_mode, reason, cur_frame, cur_slot, slots_per_frame);
    log_event("active", event_epoch, (int)event_mode, reason, cur_frame, cur_slot, slots_per_frame);
    log_counter_snapshot(event_epoch, (int)event_mode);
  } else if (endpoint_event == WATCHER_ENDPOINT_FAULTED) {
    log_event("fault", event_epoch, (int)event_mode, reason, cur_frame, cur_slot, slots_per_frame);
    g_faulted = 1;
  }

  if (is_master && !g_faulted) {
    watcher_transition_master_event_t master_event = watcher_transition_master_step(&g_sb->transition,
                                                                                    watcher_mode_session_id(),
                                                                                    abs_slot,
                                                                                    &g_config,
                                                                                    &event_epoch,
                                                                                    &reason);
    const int target = (int)__atomic_load_n(&g_sb->transition.target_mode, __ATOMIC_ACQUIRE);
    if (master_event == WATCHER_MASTER_ARMED) {
      if (refresh_armed_route() != 0) {
        log_event("fault",
                  event_epoch,
                  target,
                  WATCHER_ABORT_PROTOCOL_MISMATCH,
                  cur_frame,
                  cur_slot,
                  slots_per_frame);
        g_faulted = 1;
        return;
      }
      log_event("armed", event_epoch, target, reason, cur_frame, cur_slot, slots_per_frame);
    } else if (master_event == WATCHER_MASTER_ACTIVATING)
      log_event("activating", event_epoch, target, reason, cur_frame, cur_slot, slots_per_frame);
    else if (master_event == WATCHER_MASTER_COMPLETED)
      log_event("complete", event_epoch, target, reason, cur_frame, cur_slot, slots_per_frame);
    else if (master_event == WATCHER_MASTER_ABORTED)
      log_event("abort", event_epoch, target, reason, cur_frame, cur_slot, slots_per_frame);
    else if (master_event == WATCHER_MASTER_FAULTED) {
      log_event("fault", event_epoch, target, reason, cur_frame, cur_slot, slots_per_frame);
      g_faulted = 1;
    }
  }
}

void watcher_mode_tick(int is_master, int cur_frame, int cur_slot, int guard_ok)
{
  watcher_mode_tick_spf(is_master, cur_frame, cur_slot, 10, guard_ok);
}
