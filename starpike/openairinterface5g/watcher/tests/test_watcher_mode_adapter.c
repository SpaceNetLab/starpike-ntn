#include "watcher_mode.h"
#include "watcher_ntn.h"
#include "watcher_sideband.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(condition)                                                                          \
  do {                                                                                            \
    if (!(condition)) {                                                                           \
      fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #condition);           \
      return 1;                                                                                   \
    }                                                                                             \
  } while (0)

/* watcher_mode.c only needs the schedule adapter surface.  Keep this focused
 * test independent of CSV/time and force manual control-file requests. */
void watcher_ntn_init(const char *role) { (void)role; }
int watcher_ntn_enabled(void) { return 0; }
void watcher_ntn_tick(void) {}
int watcher_ntn_desired_mode(void) { return -1; }
int watcher_ntn_current(double *elevation_deg, double *delay_ms, double *doppler_hz, double *snr_db)
{
  (void)elevation_deg;
  (void)delay_ms;
  (void)doppler_hz;
  (void)snr_db;
  return 0;
}

static int write_control(const char *path, int mode)
{
  FILE *stream = fopen(path, "w");
  if (stream == NULL)
    return -1;
  const int rc = fprintf(stream, "%d\n", mode) < 0 || fclose(stream) != 0 ? -1 : 0;
  return rc;
}

static void tick_abs(uint64_t abs_slot)
{
  uint16_t frame = 0, slot = 0;
  if (watcher_abs_slot_to_sfn(abs_slot, 10, &frame, &slot) != 0)
    abort();
  watcher_mode_tick_spf(1, frame, slot, 10, 1);
}

static int wait_armed(watcher_sb_shm_t *shared, uint64_t *abs_slot, uint64_t expected_epoch)
{
  for (int attempt = 0; attempt < 100; attempt++) {
    tick_abs(++*abs_slot);
    const uint64_t epoch = __atomic_load_n(&shared->transition.request_epoch, __ATOMIC_ACQUIRE);
    const uint32_t phase = __atomic_load_n(&shared->transition.phase, __ATOMIC_ACQUIRE);
    if (epoch == expected_epoch && phase == WATCHER_PHASE_PREPARING)
      __atomic_store_n(&shared->transition.ue_ready_epoch, epoch, __ATOMIC_RELEASE);
    if (epoch == expected_epoch && phase == WATCHER_PHASE_ARMED)
      return 0;
  }
  return -1;
}

static int complete_epoch(watcher_sb_shm_t *shared,
                          uint64_t *abs_slot,
                          uint64_t epoch,
                          int target_mode,
                          uint32_t backend_bits)
{
  const uint64_t commit = __atomic_load_n(&shared->transition.commit_abs_slot, __ATOMIC_ACQUIRE);
  CHECK(commit > *abs_slot);
  while (*abs_slot + 1 < commit)
    tick_abs(++*abs_slot);
  __atomic_store_n(&shared->transition.ue_commit_epoch, epoch, __ATOMIC_RELEASE);
  tick_abs(++*abs_slot);
  CHECK(*abs_slot == commit);
  CHECK(watcher_mode_get() == target_mode);
  uint16_t frame = 0, slot = 0;
  CHECK(watcher_abs_slot_to_sfn(*abs_slot, 10, &frame, &slot) == 0);
  watcher_mode_report_backend(target_mode, backend_bits, frame, slot, 10);
  __atomic_store_n(&shared->transition.ue_active_epoch, epoch, __ATOMIC_RELEASE);
  tick_abs(++*abs_slot);
  CHECK(__atomic_load_n(&shared->transition.phase, __ATOMIC_ACQUIRE) == WATCHER_PHASE_ACTIVE);
  CHECK(__atomic_load_n(&shared->transition.completed_epoch, __ATOMIC_ACQUIRE) == epoch);
  CHECK(__atomic_load_n(&shared->transition.stable_mode, __ATOMIC_ACQUIRE) == (uint32_t)target_mode);
  return 0;
}

static int assert_future_route(uint64_t current_abs,
                               uint64_t commit,
                               int source,
                               int target,
                               uint64_t source_epoch,
                               uint64_t target_epoch)
{
  uint16_t frame = 0, slot = 0;
  watcher_mode_snapshot_t snapshot = {0};
  CHECK(current_abs < commit);
  CHECK(watcher_abs_slot_to_sfn(current_abs, 10, &frame, &slot) == 0);
  CHECK(watcher_mode_snapshot(frame, slot, 10, &snapshot) == 0);
  CHECK(snapshot.mode == source);
  CHECK(snapshot.epoch == source_epoch);
  CHECK(watcher_abs_slot_to_sfn(commit, 10, &frame, &slot) == 0);
  CHECK(watcher_mode_snapshot(frame, slot, 10, &snapshot) == 0);
  CHECK(snapshot.mode == target);
  CHECK(snapshot.epoch == target_epoch);
  CHECK(snapshot.commit_abs_slot == commit);
  return 0;
}

int main(void)
{
  const int pair_id = 300000 + (int)(getpid() % 100000);
  char shm_name[64], control_path[128], pair[32];
  snprintf(shm_name, sizeof(shm_name), "/watcher_sb_%d", pair_id);
  snprintf(control_path, sizeof(control_path), "/tmp/watcher_mode_adapter_%d.ctrl", pair_id);
  snprintf(pair, sizeof(pair), "%d", pair_id);
  shm_unlink(shm_name);
  unlink(control_path);
  CHECK(write_control(control_path, WATCHER_REAL) == 0);
  CHECK(setenv("WATCHER_PAIR_ID", pair, 1) == 0);
  CHECK(setenv("WATCHER_CTRL", control_path, 1) == 0);
  CHECK(setenv("WATCHER_MODE", "0", 1) == 0);
  CHECK(unsetenv("WATCHER_DCI_SIDEBAND") == 0);
  CHECK(unsetenv("WATCHER_TRANSITION_COMMIT_LEAD_SLOTS") == 0);

  watcher_mode_init("gNB");
  watcher_sb_shm_t *shared = watcher_sb_open_master(pair_id, WATCHER_TRANSITION_REAL);
  CHECK(shared != NULL);
  uint64_t abs_slot = 0;
  tick_abs(abs_slot);
  CHECK(__atomic_load_n(&shared->transition.slots_per_frame, __ATOMIC_ACQUIRE) == 10);

  CHECK(write_control(control_path, WATCHER_LITE) == 0);
  CHECK(wait_armed(shared, &abs_slot, 1) == 0);
  uint64_t commit = __atomic_load_n(&shared->transition.commit_abs_slot, __ATOMIC_ACQUIRE);
  CHECK(commit - abs_slot == 64);
  CHECK(watcher_mode_get() == WATCHER_REAL);
  CHECK(assert_future_route(abs_slot, commit, WATCHER_REAL, WATCHER_LITE, 0, 1) == 0);
  CHECK(complete_epoch(shared,
                       &abs_slot,
                       1,
                       WATCHER_LITE,
                       WATCHER_BACKEND_TX | WATCHER_BACKEND_RX | WATCHER_BACKEND_PEER)
        == 0);

  CHECK(write_control(control_path, WATCHER_REAL) == 0);
  CHECK(wait_armed(shared, &abs_slot, 2) == 0);
  commit = __atomic_load_n(&shared->transition.commit_abs_slot, __ATOMIC_ACQUIRE);
  CHECK(commit - abs_slot == 64);
  CHECK(watcher_mode_get() == WATCHER_LITE);
  CHECK(assert_future_route(abs_slot, commit, WATCHER_LITE, WATCHER_REAL, 1, 2) == 0);
  CHECK(complete_epoch(shared,
                       &abs_slot,
                       2,
                       WATCHER_REAL,
                       WATCHER_BACKEND_TX | WATCHER_BACKEND_RX | WATCHER_BACKEND_TRANSPORT)
        == 0);

  shm_unlink(shm_name);
  unlink(control_path);
  puts("watcher_mode_adapter: PASS");
  return 0;
}
