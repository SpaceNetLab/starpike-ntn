#pragma once

#include "../ntn/ntn_interp.hpp"

namespace ntn::cee_lite
{

// Returns true if NTN_CEE_LITE=1 is set AND the SHM block is present and
// successfully attached. Cached after first call. Safe to call repeatedly.
bool isEnabled();

// Read the current centrally-published sample, returning an InterpResult
// shaped like ntn::interpolate(...) so the caller doesn't need to branch.
// Returns true on a successful seqlock-stable read; false if SHM unavailable.
bool readNow(InterpResult &out, int64_t &trace_start_unix_ms);

// Read with retry budget; useful in hot paths where stale-but-consistent is
// preferable to failure. Returns whether last read was stable.
bool readWithRetry(InterpResult &out, int64_t &trace_start_unix_ms, int max_retries = 16);

} // namespace ntn::cee_lite
