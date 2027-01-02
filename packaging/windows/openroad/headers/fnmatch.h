#pragma once
// A name against a pattern of *, ? and [a-z], as a shell has them
#include <cctype>
#define FNM_NOMATCH 1
#define FNM_CASEFOLD 16
inline int fnmatch(const char* p, const char* s, int flags) {
    const auto as = [&](char c) { return (flags & FNM_CASEFOLD) ? char(std::tolower((unsigned char)c)) : c; };
    for (; *p; ++p, ++s) {
        if (*p == '*') {
            while (*p == '*') ++p;
            for (;; ++s) {
                if (fnmatch(p, s, flags) == 0) return 0;
                if (!*s) return FNM_NOMATCH;
            }
        }
        if (!*s) return FNM_NOMATCH;
        if (*p == '?') continue;
        if (*p == '[') {
            const char* q = p + 1;
            const bool other = *q == '!' || *q == '^';
            bool in = false;
            for (q += other; *q && (*q != ']' || q == p + 1 + other); ++q) {
                if (q[1] == '-' && q[2] && q[2] != ']') {
                    in |= as(*q) <= as(*s) && as(*s) <= as(q[2]);
                    q += 2;
                } else {
                    in |= as(*q) == as(*s);
                }
            }
            if (*q) {
                if (in == other) return FNM_NOMATCH;
                p = q;
                continue;
            }
        } else if (*p == '\\' && p[1]) {
            ++p;
        }
        if (as(*p) != as(*s)) return FNM_NOMATCH;
    }
    return *s ? FNM_NOMATCH : 0;
}
