/*
 * watcher_bler.c — NTN-aware SNR->BLER. See watcher_bler.h.
 * A compact analytic BLER waterfall (no real decoding); independent of phylite.
 */
#include "watcher_bler.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int g_enabled = -1;

int watcher_bler_enabled(void)
{
  if (g_enabled < 0) {
    const char *e = getenv("WATCHER_BLER");
    g_enabled = (e && atoi(e) == 1) ? 1 : 0;
    if (g_enabled)
      fprintf(stderr, "[WATCHER] BLER: NTN-aware SNR->BLER ENABLED (WATCHER_BLER=1)\n");
  }
  return g_enabled;
}

/* Required SNR (dB) for the ~50%-BLER point vs MCS — a rough NR-LDPC operating
 * curve: roughly linear from ~-5 dB at MCS0 to ~+22 dB at MCS28. This is a
 * statistical model, not a per-CB simulation. */
static double snr_req_db(int mcs)
{
  if (mcs < 0)
    mcs = 0;
  if (mcs > 28)
    mcs = 28;
  return -5.0 + 0.95 * (double)mcs;
}

int watcher_bler_crc_fail(double snr_db, int mcs)
{
  if (!watcher_bler_enabled())
    return 0; /* ideal channel */

  /* Logistic BLER waterfall around the MCS operating point. K = steepness/dB:
   * high SNR -> BLER ~ 0 (pass), low SNR -> BLER ~ 1 (fail). */
  const double K = 1.1;
  const double x = K * (snr_db - snr_req_db(mcs));
  const double bler = 1.0 / (1.0 + exp(x));

  const double r = (double)rand() / (double)RAND_MAX;
  return (r < bler) ? 1 : 0;
}
