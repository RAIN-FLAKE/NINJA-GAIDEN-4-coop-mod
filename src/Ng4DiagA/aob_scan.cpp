#include "aob_scan.hpp"

#include <cstring>
#include <vector>

namespace {

int HexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

AobScanResult ScanAobPattern(const uint8_t* data, size_t size, uint64_t base_address,
                             const char* pattern) {
    AobScanResult out;
    if (!data || !pattern) return out;

    std::vector<uint8_t> values;
    std::vector<uint8_t> is_wild;
    const char* p = pattern;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        if (p[0] == '?' && p[1] == '?') {
            values.push_back(0);
            is_wild.push_back(1);
            p += 2;
        } else {
            const int hi = HexNibble(p[0]);
            const int lo = HexNibble(p[1]);
            if (hi < 0 || lo < 0) return out;
            values.push_back(static_cast<uint8_t>((hi << 4) | lo));
            is_wild.push_back(0);
            p += 2;
        }
        // A separator is optional but reject a glued invalid byte.
        if (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return out;
    }
    out.pattern_valid = !values.empty();
    if (values.empty() || values.size() > size) return out;

    const size_t patlen = values.size();
    const size_t limit = size - patlen + 1;
    size_t pos = 0;
    if (!is_wild[0]) {
        const uint8_t first = values[0];
        while (pos < limit) {
            const void* found = std::memchr(data + pos, first, limit - pos);
            if (!found) break;
            pos = static_cast<size_t>(static_cast<const uint8_t*>(found) - data);
            bool ok = true;
            for (size_t j = 1; j < patlen; ++j) {
                if (!is_wild[j] && data[pos + j] != values[j]) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                if (out.hit_count == 0) out.first_address = base_address + pos;
                ++out.hit_count;
            }
            ++pos;
        }
    } else {
        for (; pos < limit; ++pos) {
            bool ok = true;
            for (size_t j = 0; j < patlen; ++j) {
                if (!is_wild[j] && data[pos + j] != values[j]) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                if (out.hit_count == 0) out.first_address = base_address + pos;
                ++out.hit_count;
            }
        }
    }
    return out;
}
