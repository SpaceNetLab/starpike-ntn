/*
 * watcher_sideband.c — fresh POSIX-SHM MAC-PDU sideband. See watcher_sideband.h.
 * Uses a Watcher-owned /dev/shm name and layout.
 */
#include "watcher_sideband.h"

#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_open_lock = PTHREAD_MUTEX_INITIALIZER;
static watcher_sb_shm_t *g_process_mapping;
static int g_process_pair_id = -1;

_Static_assert(WATCHER_RING_SLOTS > 0
                 && (WATCHER_RING_SLOTS & (WATCHER_RING_SLOTS - 1)) == 0,
               "WATCHER_RING_SLOTS must be a power of two");

static char *sb_name(int pair_id, char *buf, size_t n)
{
  snprintf(buf, n, "/watcher_sb_%d", pair_id);
  return buf;
}

static uint64_t make_session_id(int pair_id)
{
  struct timespec realtime = {0};
  struct timespec monotonic = {0};
  clock_gettime(CLOCK_REALTIME, &realtime);
  clock_gettime(CLOCK_MONOTONIC, &monotonic);
  uint64_t session = ((uint64_t)realtime.tv_sec << 32) ^ (uint32_t)realtime.tv_nsec;
  session ^= ((uint64_t)monotonic.tv_nsec << 17) ^ ((uint64_t)(uint32_t)getpid() << 1) ^ (uint32_t)pair_id;
  return session == 0 ? 1 : session;
}

static watcher_sb_shm_t *cached_mapping(int pair_id)
{
  if (g_process_mapping == NULL)
    return NULL;
  if (g_process_pair_id != pair_id)
    return NULL;
  watcher_header_status_t status = watcher_shared_header_validate(&g_process_mapping->header,
                                                                   WATCHER_SB_MAGIC,
                                                                   sizeof(*g_process_mapping),
                                                                   0);
  if (status != WATCHER_HEADER_OK) {
    fprintf(stderr, "[WATCHER] cached sideband validation failed: %s\n", watcher_header_status_name(status));
    return NULL;
  }
  return g_process_mapping;
}

static watcher_sb_shm_t *map_fd(int fd)
{
  void *p = mmap(NULL, sizeof(watcher_sb_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (p == MAP_FAILED)
    return NULL;
  return (watcher_sb_shm_t *)p;
}

watcher_sb_shm_t *watcher_sb_open_master(int pair_id, uint32_t initial_mode)
{
  char name[64];
  sb_name(pair_id, name, sizeof(name));
  pthread_mutex_lock(&g_open_lock);
  if (g_process_mapping != NULL && g_process_pair_id != pair_id) {
    fprintf(stderr,
            "[WATCHER] one process cannot map multiple sideband pairs (%d then %d)\n",
            g_process_pair_id,
            pair_id);
    pthread_mutex_unlock(&g_open_lock);
    return NULL;
  }
  watcher_sb_shm_t *cached = cached_mapping(pair_id);
  if (cached != NULL) {
    pthread_mutex_unlock(&g_open_lock);
    return cached;
  }

  int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0660);
  if (fd < 0) {
    fprintf(stderr,
            "[WATCHER] gNB must uniquely create %s; shm_open failed: %s (stale/duplicate master?)\n",
            name,
            strerror(errno));
    pthread_mutex_unlock(&g_open_lock);
    return NULL;
  }
  if (ftruncate(fd, sizeof(watcher_sb_shm_t)) != 0) {
    fprintf(stderr, "[WATCHER] sb_open_master(%s) ftruncate failed: %s\n", name, strerror(errno));
    close(fd);
    shm_unlink(name);
    pthread_mutex_unlock(&g_open_lock);
    return NULL;
  }
  watcher_sb_shm_t *sb = map_fd(fd);
  close(fd);
  if (sb == NULL) {
    fprintf(stderr, "[WATCHER] sb_open_master(%s) mmap failed: %s\n", name, strerror(errno));
    shm_unlink(name);
    pthread_mutex_unlock(&g_open_lock);
    return NULL;
  }

  memset(sb, 0, sizeof(*sb));
  const uint64_t session = make_session_id(pair_id);
  sb->header.magic = WATCHER_SB_MAGIC;
  sb->header.abi_version = WATCHER_SHARED_ABI_VERSION;
  sb->header.header_size = sizeof(sb->header);
  sb->header.struct_size = sizeof(*sb);
  sb->header.session_id = session;
  sb->header.creator_pid = (uint32_t)getpid();
  __atomic_store_n(&sb->header.init_state, WATCHER_SHM_INITIALIZING, __ATOMIC_RELAXED);
  if (watcher_transition_ctrl_init(&sb->transition, session, initial_mode) != 0) {
    munmap(sb, sizeof(*sb));
    shm_unlink(name);
    pthread_mutex_unlock(&g_open_lock);
    return NULL;
  }
  __atomic_thread_fence(__ATOMIC_RELEASE);
  __atomic_store_n(&sb->header.init_state, WATCHER_SHM_READY, __ATOMIC_RELEASE);
  g_process_mapping = sb;
  g_process_pair_id = pair_id;
  fprintf(stderr,
          "[WATCHER] sideband %s created READY (ABI=%u size=%zu session=%llu)\n",
          name,
          WATCHER_SHARED_ABI_VERSION,
          sizeof(*sb),
          (unsigned long long)session);
  fflush(stderr);
  pthread_mutex_unlock(&g_open_lock);
  return sb;
}

watcher_sb_shm_t *watcher_sb_open_follower(int pair_id, unsigned wait_ms)
{
  char name[64];
  sb_name(pair_id, name, sizeof(name));
  pthread_mutex_lock(&g_open_lock);
  if (g_process_mapping != NULL && g_process_pair_id != pair_id) {
    fprintf(stderr,
            "[WATCHER] one process cannot map multiple sideband pairs (%d then %d)\n",
            g_process_pair_id,
            pair_id);
    pthread_mutex_unlock(&g_open_lock);
    return NULL;
  }
  watcher_sb_shm_t *cached = cached_mapping(pair_id);
  if (cached != NULL) {
    pthread_mutex_unlock(&g_open_lock);
    return cached;
  }

  const unsigned step_ms = 10;
  unsigned waited_ms = 0;
  for (;;) {
    int fd = shm_open(name, O_RDWR, 0);
    if (fd >= 0) {
      struct stat st = {0};
      if (fstat(fd, &st) != 0 || st.st_size != (off_t)sizeof(watcher_sb_shm_t)) {
        fprintf(stderr,
                "[WATCHER] sideband %s size mismatch (got=%lld expected=%zu)\n",
                name,
                (long long)st.st_size,
                sizeof(watcher_sb_shm_t));
        close(fd);
        pthread_mutex_unlock(&g_open_lock);
        return NULL;
      }
      watcher_sb_shm_t *sb = map_fd(fd);
      close(fd);
      if (sb == NULL) {
        pthread_mutex_unlock(&g_open_lock);
        return NULL;
      }
      watcher_header_status_t status = watcher_shared_header_validate(&sb->header,
                                                                      WATCHER_SB_MAGIC,
                                                                      sizeof(*sb),
                                                                      0);
      if (status == WATCHER_HEADER_OK) {
        g_process_mapping = sb;
        g_process_pair_id = pair_id;
        fprintf(stderr,
                "[WATCHER] sideband %s attached (ABI=%u session=%llu waited=%ums)\n",
                name,
                WATCHER_SHARED_ABI_VERSION,
                (unsigned long long)watcher_sb_session_id(sb),
                waited_ms);
        fflush(stderr);
        pthread_mutex_unlock(&g_open_lock);
        return sb;
      }
      munmap(sb, sizeof(*sb));
      if (status != WATCHER_HEADER_NOT_READY) {
        fprintf(stderr, "[WATCHER] sideband %s rejected: %s\n", name, watcher_header_status_name(status));
        pthread_mutex_unlock(&g_open_lock);
        return NULL;
      }
    } else if (errno != ENOENT) {
      fprintf(stderr, "[WATCHER] sb_open_follower(%s) failed: %s\n", name, strerror(errno));
      pthread_mutex_unlock(&g_open_lock);
      return NULL;
    }
    if (waited_ms >= wait_ms)
      break;
    struct timespec delay = {.tv_sec = 0, .tv_nsec = step_ms * 1000000L};
    nanosleep(&delay, NULL);
    waited_ms += step_ms;
  }
  fprintf(stderr, "[WATCHER] timed out waiting %ums for READY sideband %s\n", wait_ms, name);
  pthread_mutex_unlock(&g_open_lock);
  return NULL;
}

watcher_sb_shm_t *watcher_sb_open(int pair_id, int create)
{
  if (create) {
    const char *mode = getenv("WATCHER_MODE");
    const uint32_t initial_mode = mode != NULL && atoi(mode) == WATCHER_TRANSITION_LITE
                                      ? WATCHER_TRANSITION_LITE
                                      : WATCHER_TRANSITION_REAL;
    return watcher_sb_open_master(pair_id, initial_mode);
  }
  return watcher_sb_open_follower(pair_id, 5000);
}

uint64_t watcher_sb_session_id(const watcher_sb_shm_t *sb)
{
  return sb == NULL ? 0 : __atomic_load_n(&sb->header.session_id, __ATOMIC_ACQUIRE);
}

void watcher_sb_write(watcher_ring_t *ring, const watcher_frame_t *f)
{
  /* OAI may execute UE UL slots on multiple actor threads. Reserve the ticket
   * atomically: a plain read/add/store lets two actors select the same entry
   * and intermittently erase a valid PUSCH before the gNB consumes it. */
  uint64_t ticket = __atomic_add_fetch(&ring->write_ticket, 1, __ATOMIC_RELAXED);
  uint32_t idx = (uint32_t)(ticket - 1) & WATCHER_RING_MASK;
  watcher_frame_t *e = &ring->entries[idx];

  /* Multi-producer seqlock: acquire this entry before publishing it. Tickets
   * normally map to distinct entries; the CAS also makes a delayed producer
   * safe if another actor wraps the bounded ring before it resumes. */
  uint32_t s = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
  for (;;) {
    if ((s & 1u) == 0
        && __atomic_compare_exchange_n(&e->seq,
                                       &s,
                                       s + 1u,
                                       false,
                                       __ATOMIC_ACQ_REL,
                                       __ATOMIC_ACQUIRE))
      break;
    s = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
  }
  if (e->write_ticket > ticket) {
    __atomic_store_n(&e->seq, s + 2u, __ATOMIC_RELEASE);
    return;
  }

  e->frame = f->frame;
  e->slot = f->slot;
  e->rnti_type = f->rnti_type;
  e->rnti = f->rnti;
  e->harq_id = f->harq_id;
  e->mcs = f->mcs;
  e->ndi = f->ndi;
  e->k1 = f->k1;
  e->flags = f->flags;
  e->preamble_index = f->preamble_index;
  e->ta_raw = f->ta_raw;
  e->session_id = f->session_id;
  e->transition_epoch = f->transition_epoch;
  e->write_ticket = ticket;
  uint16_t len = f->pdu_length;
  if (len > WATCHER_MAX_TBS)
    len = WATCHER_MAX_TBS;
  e->pdu_length = len;
  if (len)
    memcpy(e->pdu, f->pdu, len);

  /* publish: bump to the next even sequence value */
  __atomic_store_n(&e->seq, s + 2u, __ATOMIC_RELEASE);
}

int watcher_sb_find(watcher_ring_t *ring, uint16_t frame, uint8_t slot, watcher_frame_t *out)
{
  /* Walk logical tickets newest-first. Successful NTN lookups normally stop
   * at the producer/consumer lag (about 32 slots in the REGEN scenario), so a
   * 512-slot retention window does not impose a full scan on every hit. */
  const uint64_t newest = __atomic_load_n(&ring->write_ticket, __ATOMIC_ACQUIRE);
  const uint64_t count = newest < WATCHER_RING_SLOTS ? newest : WATCHER_RING_SLOTS;
  for (uint64_t offset = 0; offset < count; offset++) {
    const uint64_t expected_ticket = newest - offset;
    const uint32_t idx = (uint32_t)(expected_ticket - 1) & WATCHER_RING_MASK;
    watcher_frame_t *e = &ring->entries[idx];
    for (int retry = 0; retry < 4; retry++) {
      uint32_t s1 = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
      if (s1 & 1u)
        continue; /* writer mid-update */
      if (e->write_ticket != expected_ticket || e->frame != frame || e->slot != slot)
        break; /* not our entry; no point retrying */
      watcher_frame_t candidate;
      memcpy(&candidate, e, sizeof(candidate));
      __atomic_thread_fence(__ATOMIC_ACQUIRE);
      uint32_t s2 = __atomic_load_n(&e->seq, __ATOMIC_RELAXED);
      if (s1 == s2 && candidate.write_ticket == expected_ticket) {
        memcpy(out, &candidate, sizeof(*out));
        return 1;
      }
      /* changed under us → retry this entry */
    }
  }
  return 0;
}

void watcher_sb_dci_write(watcher_dci_ring_t *ring, const watcher_dci_frame_t *f)
{
  uint64_t ticket = __atomic_add_fetch(&ring->write_ticket, 1, __ATOMIC_RELAXED);
  uint32_t idx = (uint32_t)(ticket - 1) & WATCHER_RING_MASK;
  watcher_dci_frame_t *e = &ring->entries[idx];

  uint32_t s = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
  for (;;) {
    if ((s & 1u) == 0
        && __atomic_compare_exchange_n(&e->seq,
                                       &s,
                                       s + 1u,
                                       false,
                                       __ATOMIC_ACQ_REL,
                                       __ATOMIC_ACQUIRE))
      break;
    s = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
  }
  if (e->write_ticket > ticket) {
    __atomic_store_n(&e->seq, s + 2u, __ATOMIC_RELEASE);
    return;
  }

  e->frame = f->frame;
  e->slot = f->slot;
  e->num_dci = f->num_dci > WATCHER_MAX_DCI ? WATCHER_MAX_DCI : f->num_dci;
  e->session_id = f->session_id;
  e->transition_epoch = f->transition_epoch;
  e->write_ticket = ticket;
  for (int i = 0; i < e->num_dci; i++)
    e->dci[i] = f->dci[i];

  __atomic_store_n(&e->seq, s + 2u, __ATOMIC_RELEASE);
}

int watcher_sb_dci_find(watcher_dci_ring_t *ring, uint16_t frame, uint8_t slot, watcher_dci_frame_t *out)
{
  const uint64_t newest = __atomic_load_n(&ring->write_ticket, __ATOMIC_ACQUIRE);
  const uint64_t count = newest < WATCHER_RING_SLOTS ? newest : WATCHER_RING_SLOTS;
  for (uint64_t offset = 0; offset < count; offset++) {
    const uint64_t expected_ticket = newest - offset;
    const uint32_t idx = (uint32_t)(expected_ticket - 1) & WATCHER_RING_MASK;
    watcher_dci_frame_t *e = &ring->entries[idx];
    for (int retry = 0; retry < 4; retry++) {
      uint32_t s1 = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
      if (s1 & 1u)
        continue;
      if (e->write_ticket != expected_ticket || e->frame != frame || e->slot != slot)
        break;
      watcher_dci_frame_t candidate;
      memcpy(&candidate, e, sizeof(candidate));
      __atomic_thread_fence(__ATOMIC_ACQUIRE);
      uint32_t s2 = __atomic_load_n(&e->seq, __ATOMIC_RELAXED);
      if (s1 == s2 && candidate.write_ticket == expected_ticket) {
        memcpy(out, &candidate, sizeof(*out));
        return 1;
      }
    }
  }
  return 0;
}

int watcher_slot_cmp(uint16_t fa, uint8_t sa, uint16_t fb, uint8_t sb)
{
  /* Compatibility helper for existing mu=0 callers. New transition code uses
   * the numerology-aware absolute-slot helpers in watcher_transition.c. */
  const int SPF = 10;
  int a = ((int)fa) * SPF + sa;
  int b = ((int)fb) * SPF + sb;
  int d = a - b;
  const int HALF = (1024 * SPF) / 2;
  if (d >= HALF)
    d -= 1024 * SPF;
  else if (d < -HALF)
    d += 1024 * SPF;
  return d;
}
