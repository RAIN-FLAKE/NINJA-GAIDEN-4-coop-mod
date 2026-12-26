#pragma once

#include <cstddef>
#include <cstdint>

struct AobScanResult {
    bool pattern_valid = false;
    uint64_t hit_count = 0;
    uint64_t first_address = 0;
};

// Scan one AOB pattern ("48 89 ?? ..." / '??' wildcard) over a readable byte
// range.  This function is deliberately side-effect free so the same scanner
// can be self-tested on the offline .org image and used on the live module.
AobScanResult ScanAobPattern(const uint8_t* data, size_t size, uint64_t base_address,
                             const char* pattern);
