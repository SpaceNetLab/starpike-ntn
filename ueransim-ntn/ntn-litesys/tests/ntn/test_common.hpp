//
// Tiny assert helpers for ntn unit tests. Header-only.
//

#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace ntn_test
{

inline int g_fail_count = 0;
inline int g_total = 0;

inline void fail(const char *expr, const char *file, int line, const std::string &extra = "")
{
    std::fprintf(stderr, "FAIL %s:%d: %s %s\n", file, line, expr, extra.c_str());
    g_fail_count++;
}

inline int report(const char *name)
{
    std::printf("[%s] %d/%d passed, %d failed\n", name, g_total - g_fail_count, g_total, g_fail_count);
    return g_fail_count == 0 ? 0 : 1;
}

} // namespace ntn_test

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        ::ntn_test::g_total++;                                                                                         \
        if (!(cond))                                                                                                   \
            ::ntn_test::fail(#cond, __FILE__, __LINE__);                                                               \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        ::ntn_test::g_total++;                                                                                         \
        double _da = (a), _db = (b), _de = (eps);                                                                      \
        if (std::fabs(_da - _db) > _de)                                                                                \
        {                                                                                                              \
            char _buf[128];                                                                                            \
            std::snprintf(_buf, sizeof(_buf), "(%g vs %g, eps=%g)", _da, _db, _de);                                    \
            ::ntn_test::fail(#a " ~= " #b, __FILE__, __LINE__, _buf);                                                  \
        }                                                                                                              \
    } while (0)
