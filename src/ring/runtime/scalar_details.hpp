#pragma once
// The frozen helper remains authoritative for all far queries. Only its
// corner read changes, because offsets.s now holds a 0/4 bit displacement.
namespace ring12_details {
template<class Batch>
inline dual150::CoreDetails core_details(const Batch &d, size_t i,
                                        const char *arena, const int *direct) {
    const uint32_t m0 = d.m0[i], m1 = d.m1[i];
    const unsigned flags = m1 >> 24;
    if (!(flags & 1) || (flags & 2))
        return dual150::core_details(d, i, arena, direct);
    dual150::CoreDetails result;
    int answer = ring12::read_scalar(arena + d.v[i], d.s[i]);
    result.branch = 2;
    if (flags & 4) {
        int value = direct[((m1 >> 16) & 255) * 288 + (m0 >> 16)];
        if (value < answer)
            result.branch = 3;
        answer = std::min(answer, value);
    }
    result.core_plus_geo = std::max(0, answer + int(m0 & 65535));
    return result;
}
}
