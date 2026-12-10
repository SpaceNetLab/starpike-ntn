/*
 * watcher_ntn.c — leo-sim schedule consumer. See watcher_ntn.h.
 * Reads the precomputed schedule CSV only; no orbital math here.
 */
#include "watcher_ntn.h"
#include "watcher_mode.h" /* WATCHER_REAL / WATCHER_LITE */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WATCHER_NTN_MAX_ROWS 8192

typedef struct {
  double time_s;
  double elevation_deg;
  double delay_ms;
  double doppler_hz;
  double snr_db;
  int mode; /* WATCHER_REAL / WATCHER_LITE */
} ntn_row_t;

static ntn_row_t g_rows[WATCHER_NTN_MAX_ROWS];
static int g_nrows = 0;
static int g_enabled = 0;
static long g_slots = 0; /* elapsed slots since first tick (mu0: 1 slot = 1 ms) */

/* Map a header name to its column index (robust to column order). */
static int find_col(char **names, int n, const char *want)
{
  for (int i = 0; i < n; i++)
    if (names[i] && strcmp(names[i], want) == 0)
      return i;
  return -1;
}

static int split_csv(char *line, char **out, int max)
{
  int n = 0;
  char *p = line;
  while (n < max) {
    out[n++] = p;
    char *comma = strchr(p, ',');
    if (!comma)
      break;
    *comma = '\0';
    p = comma + 1;
  }
  return n;
}

void watcher_ntn_init(const char *role)
{
  static int tried = 0;
  if (tried)
    return;
  tried = 1;

  const char *path = getenv("WATCHER_SCHED");
  if (!path || !*path) {
    fprintf(stderr, "[WATCHER] %s ntn: no schedule (WATCHER_SCHED unset)\n", role ? role : "?");
    return;
  }
  FILE *f = fopen(path, "r");
  if (!f) {
    fprintf(stderr, "[WATCHER] %s ntn: cannot open schedule %s\n", role ? role : "?", path);
    return;
  }

  char line[1024];
  /* header */
  if (!fgets(line, sizeof(line), f)) {
    fclose(f);
    return;
  }
  line[strcspn(line, "\r\n")] = '\0';
  char *hdr[16];
  int nh = split_csv(line, hdr, 16);
  int c_t = find_col(hdr, nh, "time_s");
  int c_el = find_col(hdr, nh, "elevation_deg");
  int c_dl = find_col(hdr, nh, "delay_ms");
  int c_dp = find_col(hdr, nh, "doppler_hz");
  int c_sn = find_col(hdr, nh, "snr_db");
  int c_md = find_col(hdr, nh, "mode");
  if (c_t < 0 || c_md < 0) {
    fprintf(stderr, "[WATCHER] ntn: schedule missing time_s/mode columns\n");
    fclose(f);
    return;
  }

  while (g_nrows < WATCHER_NTN_MAX_ROWS && fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = '\0';
    if (line[0] == '\0')
      continue;
    char *col[16];
    int nc = split_csv(line, col, 16);
    if (nc <= c_md || nc <= c_t)
      continue;
    ntn_row_t *r = &g_rows[g_nrows];
    r->time_s = atof(col[c_t]);
    r->elevation_deg = (c_el >= 0 && c_el < nc) ? atof(col[c_el]) : 0.0;
    r->delay_ms = (c_dl >= 0 && c_dl < nc) ? atof(col[c_dl]) : 0.0;
    r->doppler_hz = (c_dp >= 0 && c_dp < nc) ? atof(col[c_dp]) : 0.0;
    r->snr_db = (c_sn >= 0 && c_sn < nc) ? atof(col[c_sn]) : 0.0;
    r->mode = (strcmp(col[c_md], "LITE") == 0) ? WATCHER_LITE : WATCHER_REAL;
    g_nrows++;
  }
  fclose(f);

  g_enabled = (g_nrows > 0);
  fprintf(stderr, "[WATCHER] %s ntn: loaded %d schedule rows from %s (span %.1f..%.1f s)\n",
          role ? role : "?", g_nrows, path,
          g_enabled ? g_rows[0].time_s : 0.0,
          g_enabled ? g_rows[g_nrows - 1].time_s : 0.0);
  fflush(stderr);
}

int watcher_ntn_enabled(void)
{
  return g_enabled;
}

void watcher_ntn_tick(void)
{
  if (g_enabled)
    g_slots++;
}

/* Index of the schedule row covering the current elapsed time (largest
 * time_s <= elapsed). Rows are in ascending time order; small N -> linear scan
 * with a remembered cursor is plenty. */
static int current_row(void)
{
  if (!g_enabled)
    return -1;
  double elapsed_s = (double)g_slots / 1000.0; /* mu0: 1 slot = 1 ms */
  int idx = 0;
  for (int i = 0; i < g_nrows; i++) {
    if (g_rows[i].time_s <= elapsed_s)
      idx = i;
    else
      break;
  }
  return idx;
}

int watcher_ntn_desired_mode(void)
{
  int i = current_row();
  if (i < 0)
    return -1;
  return g_rows[i].mode;
}

int watcher_ntn_current(double *elevation_deg, double *delay_ms,
                        double *doppler_hz, double *snr_db)
{
  int i = current_row();
  if (i < 0)
    return 0;
  if (elevation_deg)
    *elevation_deg = g_rows[i].elevation_deg;
  if (delay_ms)
    *delay_ms = g_rows[i].delay_ms;
  if (doppler_hz)
    *doppler_hz = g_rows[i].doppler_hz;
  if (snr_db)
    *snr_db = g_rows[i].snr_db;
  return 1;
}
