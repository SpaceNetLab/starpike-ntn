#include "watcher_sideband.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(condition)                                                                          \
  do {                                                                                            \
    if (!(condition)) {                                                                           \
      fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #condition);           \
      return 1;                                                                                   \
    }                                                                                             \
  } while (0)

static void name_for(int pair_id, char *buffer, size_t size)
{
  snprintf(buffer, size, "/watcher_sb_%d", pair_id);
}

static void unlink_pair(int pair_id)
{
  char name[64];
  name_for(pair_id, name, sizeof(name));
  shm_unlink(name);
}

static int child_follower(int pair_id, uint64_t session_id)
{
  watcher_sb_shm_t *shared = watcher_sb_open_follower(pair_id, 1000);
  CHECK(shared != NULL);
  CHECK(watcher_sb_session_id(shared) == session_id);
  watcher_frame_t frame = {0};
  CHECK(watcher_sb_find(&shared->ul, 17, 3, &frame) == 1);
  CHECK(frame.session_id == session_id);
  CHECK(frame.transition_epoch == 7);
  CHECK(frame.pdu_length == 4);
  CHECK(memcmp(frame.pdu, "test", 4) == 0);

  const int other_pair = pair_id + 1;
  CHECK(watcher_sb_open_master(other_pair, WATCHER_TRANSITION_REAL) == NULL);
  char other_name[64];
  name_for(other_pair, other_name, sizeof(other_name));
  int fd = shm_open(other_name, O_RDWR, 0);
  CHECK(fd < 0 && errno == ENOENT);
  return 0;
}

static int child_duplicate_master(int pair_id)
{
  CHECK(watcher_sb_open_master(pair_id, WATCHER_TRANSITION_REAL) == NULL);
  return 0;
}

static int child_expect_follower_failure(int pair_id, unsigned wait_ms)
{
  CHECK(watcher_sb_open_follower(pair_id, wait_ms) == NULL);
  return 0;
}

static int run_child(const char *mode, int pair_id, uint64_t session_id, unsigned wait_ms)
{
  pid_t child = fork();
  CHECK(child >= 0);
  if (child == 0) {
    char pair[32], session[32], wait[32];
    snprintf(pair, sizeof(pair), "%d", pair_id);
    snprintf(session, sizeof(session), "%llu", (unsigned long long)session_id);
    snprintf(wait, sizeof(wait), "%u", wait_ms);
    char *const argv[] = {"/proc/self/exe", (char *)mode, pair, session, wait, NULL};
    execv(argv[0], argv);
    _exit(127);
  }
  int status = 0;
  CHECK(waitpid(child, &status, 0) == child);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
  return 0;
}

static int create_raw_segment(int pair_id, uint32_t init_state, uint16_t abi_version)
{
  char name[64];
  name_for(pair_id, name, sizeof(name));
  int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
  CHECK(fd >= 0);
  CHECK(ftruncate(fd, sizeof(watcher_sb_shm_t)) == 0);
  watcher_sb_shm_t *shared = mmap(NULL,
                                  sizeof(*shared),
                                  PROT_READ | PROT_WRITE,
                                  MAP_SHARED,
                                  fd,
                                  0);
  close(fd);
  CHECK(shared != MAP_FAILED);
  memset(shared, 0, sizeof(*shared));
  shared->header.magic = WATCHER_SB_MAGIC;
  shared->header.abi_version = abi_version;
  shared->header.header_size = sizeof(shared->header);
  shared->header.struct_size = sizeof(*shared);
  shared->header.session_id = 1234;
  shared->header.init_state = init_state;
  CHECK(munmap(shared, sizeof(*shared)) == 0);
  return 0;
}

enum { CONCURRENT_WRITERS = 4, CONCURRENT_WRITES_PER_THREAD = 512 };

typedef struct {
  watcher_ring_t *ring;
  pthread_barrier_t *round_barrier;
  int writer_id;
} concurrent_writer_arg_t;

static void *concurrent_writer(void *opaque)
{
  concurrent_writer_arg_t *arg = opaque;
  watcher_frame_t frame = {.session_id = 1, .transition_epoch = 1};
  for (int i = 0; i < CONCURRENT_WRITES_PER_THREAD; i++) {
    const int barrier_rc = pthread_barrier_wait(arg->round_barrier);
    if (barrier_rc != 0 && barrier_rc != PTHREAD_BARRIER_SERIAL_THREAD) {
      fprintf(stderr, "pthread_barrier_wait failed: %d\n", barrier_rc);
      return (void *)1;
    }
    const unsigned logical_slot = (unsigned)(arg->writer_id * CONCURRENT_WRITES_PER_THREAD + i);
    frame.frame = (uint16_t)((logical_slot / 10) % 1024);
    frame.slot = (uint8_t)(logical_slot % 10);
    watcher_sb_write(arg->ring, &frame);
  }
  return NULL;
}

static int check_concurrent_writers(void)
{
  watcher_ring_t *ring = calloc(1, sizeof(*ring));
  CHECK(ring != NULL);
  pthread_barrier_t round_barrier;
  CHECK(pthread_barrier_init(&round_barrier, NULL, CONCURRENT_WRITERS) == 0);
  pthread_t threads[CONCURRENT_WRITERS];
  concurrent_writer_arg_t args[CONCURRENT_WRITERS];
  for (int i = 0; i < CONCURRENT_WRITERS; i++) {
    args[i] = (concurrent_writer_arg_t){.ring = ring, .round_barrier = &round_barrier, .writer_id = i};
    CHECK(pthread_create(&threads[i], NULL, concurrent_writer, &args[i]) == 0);
  }
  for (int i = 0; i < CONCURRENT_WRITERS; i++) {
    void *thread_result = NULL;
    CHECK(pthread_join(threads[i], &thread_result) == 0);
    CHECK(thread_result == NULL);
  }
  CHECK(__atomic_load_n(&ring->write_ticket, __ATOMIC_ACQUIRE)
        == (uint64_t)CONCURRENT_WRITERS * CONCURRENT_WRITES_PER_THREAD);
  CHECK(pthread_barrier_destroy(&round_barrier) == 0);
  free(ring);
  return 0;
}

static int check_ntn_retention_window(void)
{
  watcher_ring_t *ring = calloc(1, sizeof(*ring));
  CHECK(ring != NULL);
  watcher_frame_t target = {.session_id = 9,
                            .transition_epoch = 4,
                            .frame = 17,
                            .slot = 3,
                            .pdu_length = 4};
  memcpy(target.pdu, "keep", 4);
  watcher_sb_write(ring, &target);

  watcher_frame_t filler = {.session_id = 9, .transition_epoch = 4};
  for (int i = 0; i < WATCHER_RING_SLOTS - 1; i++) {
    filler.frame = (uint16_t)(800 + (i / 10) % 100);
    filler.slot = (uint8_t)(i % 10);
    watcher_sb_write(ring, &filler);
  }
  watcher_frame_t out = {0};
  CHECK(watcher_sb_find(ring, target.frame, target.slot, &out) == 1);
  CHECK(out.write_ticket == 1);
  CHECK(out.pdu_length == 4 && memcmp(out.pdu, "keep", 4) == 0);

  watcher_sb_write(ring, &filler);
  CHECK(watcher_sb_find(ring, target.frame, target.slot, &out) == 0);
  free(ring);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc >= 3) {
    const int pair_id = atoi(argv[2]);
    const uint64_t session_id = argc >= 4 ? strtoull(argv[3], NULL, 10) : 0;
    const unsigned wait_ms = argc >= 5 ? (unsigned)strtoul(argv[4], NULL, 10) : 50;
    if (strcmp(argv[1], "--follower") == 0)
      return child_follower(pair_id, session_id);
    if (strcmp(argv[1], "--duplicate-master") == 0)
      return child_duplicate_master(pair_id);
    if (strcmp(argv[1], "--expect-follower-failure") == 0)
      return child_expect_follower_failure(pair_id, wait_ms);
    return 2;
  }

  const int base = 100000 + (int)(getpid() % 100000);
  for (int offset = 0; offset < 5; offset++)
    unlink_pair(base + offset);

  watcher_sb_shm_t *master = watcher_sb_open_master(base, WATCHER_TRANSITION_REAL);
  CHECK(master != NULL);
  const uint64_t session = watcher_sb_session_id(master);
  CHECK(session != 0);
  CHECK(watcher_shared_header_validate(&master->header,
                                       WATCHER_SB_MAGIC,
                                       sizeof(*master),
                                       session)
        == WATCHER_HEADER_OK);
  watcher_frame_t frame = {.session_id = session,
                           .transition_epoch = 7,
                           .frame = 17,
                           .slot = 3,
                           .pdu_length = 4};
  memcpy(frame.pdu, "test", 4);
  watcher_sb_write(&master->ul, &frame);
  CHECK(run_child("--follower", base, session, 1000) == 0);
  CHECK(run_child("--duplicate-master", base, 0, 0) == 0);
  CHECK(check_concurrent_writers() == 0);
  CHECK(check_ntn_retention_window() == 0);

  CHECK(run_child("--expect-follower-failure", base + 2, 0, 30) == 0);
  CHECK(create_raw_segment(base + 3, WATCHER_SHM_READY, WATCHER_SHARED_ABI_VERSION + 1) == 0);
  CHECK(run_child("--expect-follower-failure", base + 3, 0, 30) == 0);
  CHECK(create_raw_segment(base + 4, WATCHER_SHM_INITIALIZING, WATCHER_SHARED_ABI_VERSION) == 0);
  CHECK(run_child("--expect-follower-failure", base + 4, 0, 30) == 0);

  for (int offset = 0; offset < 5; offset++)
    unlink_pair(base + offset);
  puts("watcher_sideband_session: PASS");
  return 0;
}
