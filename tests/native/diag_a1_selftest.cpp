// Host-side self-test of the exact C++ AOB scanner used by Ng4DiagA.
// It only reads the offline .org; it does not load the DLL or touch a game.
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "aob_scan.hpp"

namespace {
struct DiagAobRule {
    const char* id;
    const char* name;
    uint32_t expected_rva;
    const char* pattern;
};
}  // namespace

#include "aob_table.inc"

static bool Check(const DiagAobRule& rule, const uint8_t* text, size_t text_size, uint64_t base,
                  uint64_t image_base, const char* kind, size_t index) {
    const AobScanResult r = ScanAobPattern(text, text_size, base, rule.pattern);
    const uint64_t match_rva = r.first_address - image_base;
    const bool ok = r.pattern_valid && r.hit_count == 1 && match_rva == rule.expected_rva;
    std::printf("%s %-4s %02zu id=%-32s expected=0x%X hits=%llu first=0x%llX %s\n",
                ok ? "OK  " : "FAIL", kind, index, rule.id, rule.expected_rva,
                static_cast<unsigned long long>(r.hit_count),
                static_cast<unsigned long long>(match_rva), ok ? "PASS" : "FAIL");
    return ok;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        std::wprintf(L"usage: diag_a1_selftest.exe <NINJAGAIDEN4-steam.org>\n");
        return 2;
    }
    std::ifstream in(std::filesystem::path(argv[1]), std::ios::binary | std::ios::ate);
    if (!in) {
        std::wprintf(L"cannot open %ls\n", argv[1]);
        return 2;
    }
    const std::streamsize file_size = in.tellg();
    if (file_size < 0x1000) return 2;
    std::vector<uint8_t> file(static_cast<size_t>(file_size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(file.data()), file_size);

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(file.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > file.size()) {
        std::printf("bad PE header\n");
        return 2;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(file.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 2;
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char name[9]{};
        std::memcpy(name, sections[i].Name, 8);
        if (std::strcmp(name, ".text") != 0) continue;
        const size_t off = sections[i].PointerToRawData;
        const size_t size = sections[i].Misc.VirtualSize;
        if (off + size > file.size()) {
            std::printf("bad .text bounds\n");
            return 2;
        }
        const uint64_t image_base = nt->OptionalHeader.ImageBase;
        const uint64_t base = image_base + sections[i].VirtualAddress;
        std::printf("text: file_off=0x%zX size=0x%zX base=0x%llX\n", off, size,
                    static_cast<unsigned long long>(base));
        bool all = true;
        for (size_t j = 0; j < kDiagAobRuleCount; ++j) {
            all = Check(kDiagAobRules[j], file.data() + off, size, base, image_base, "main", j) && all;
        }
        for (size_t j = 0; j < kDiagAuxRuleCount; ++j) {
            all = Check(kDiagAuxRules[j], file.data() + off, size, base, image_base, "aux", j) && all;
        }
        std::printf("RESULT %s main=%zu aux=%zu\n", all ? "PASS" : "FAIL",
                    kDiagAobRuleCount, kDiagAuxRuleCount);
        return all ? 0 : 1;
    }
    std::printf("no .text section\n");
    return 2;
}
