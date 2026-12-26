#include "ng4coop/ui_hook_probe.hpp"

#include "ng4coop/log.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>

namespace ng4coop {
namespace {

constexpr DWORD_PTR kConfirmFunctionRva = 0x7a3e0; // DINPUT8.dll selector confirmation logic
BYTE* g_addr = nullptr;
BYTE g_original = 0;
bool g_installed = false;
PVOID g_veh = nullptr;
std::atomic<int> g_hits{0};
std::atomic<int> g_phase{0};
std::atomic<bool> g_inRoom{false};
using ConfirmFn = void(*)(void*, void*, void*, void*);
ConfirmFn g_originalConfirm = nullptr;
void** g_hookedSlot = nullptr;

void SelectorConfirmHook(void* self, void* a2, void* a3, void* a4) {
    if (g_inRoom.load() && g_phase.load() == 10) { // FlowDirector::Phase::SortieSetup
        static std::atomic<int> blocked{0};
        const int n = ++blocked;
        if (n <= 40) {
            char line[280];
            std::snprintf(line, sizeof(line),
                          "c2.enforce.vtable.block_selector_confirm phase=10 self=%llx n=%d",
                          static_cast<unsigned long long>(reinterpret_cast<DWORD_PTR>(self)), n);
            LogInfo(line);
        }
        return; // skip only the original "confirm character" virtual action
    }
    if (g_originalConfirm) g_originalConfirm(self, a2, a3, a4);
}

void InstallVtableHook(std::uintptr_t vt) {
    if (g_hookedSlot || !vt) return;
    void** slot = reinterpret_cast<void**>(vt + 0x50);
    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        LogWarn("ui.hook.vtable_install_failed VirtualProtect=0");
        return;
    }
    g_originalConfirm = reinterpret_cast<ConfirmFn>(*slot);
    *slot = reinterpret_cast<void*>(&SelectorConfirmHook);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), oldProtect, &ignored);
    g_hookedSlot = slot;
    char line[360];
    std::snprintf(line, sizeof(line),
                  "ui.hook.vtable_installed vt=%llx slot=+0x50 orig_fn=%llx hook=%llx",
                  static_cast<unsigned long long>(vt),
                  static_cast<unsigned long long>(reinterpret_cast<DWORD_PTR>(g_originalConfirm)),
                  static_cast<unsigned long long>(reinterpret_cast<DWORD_PTR>(&SelectorConfirmHook)));
    LogInfo(line);
}

LONG CALLBACK BreakpointHandler(EXCEPTION_POINTERS* ep) {
    if (!g_addr || !ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    auto* ctx = ep->ContextRecord;
    const DWORD64 bp = reinterpret_cast<DWORD64>(g_addr);
    // On x64 Windows the context RIP still points at the INT3 byte when the
    // breakpoint exception is delivered (x86 points after it). Accept both;
    // the real run crashed because only addr+1 was accepted.
    if (code == EXCEPTION_BREAKPOINT && (ctx->Rip == bp || ctx->Rip == bp + 1)) {
        if (ctx->Rip == bp + 1) ctx->Rip = bp; // re-execute the restored original instruction
        const auto rcx = static_cast<unsigned long long>(ctx->Rcx);
        const auto rdx = static_cast<unsigned long long>(ctx->Rdx);
        const auto r8 = static_cast<unsigned long long>(ctx->R8);
        const auto r9 = static_cast<unsigned long long>(ctx->R9);
        const auto ret = *reinterpret_cast<DWORD64*>(ctx->Rsp);
        const int hit = ++g_hits;
        if (hit <= 120) {
            char line[512];
            const auto vt = ctx->Rcx ? *reinterpret_cast<unsigned long long*>(ctx->Rcx) : 0ULL;
            std::snprintf(line, sizeof(line),
                          "ui.probe.selector_confirm_hit n=%d rcx=%llx vt=%llx rdx=%llx r8=%llx r9=%llx ret=%llx rsp=%llx",
                          hit, rcx, vt, rdx, r8, r9, static_cast<unsigned long long>(ret),
                          static_cast<unsigned long long>(ctx->Rsp));
            LogInfo(line);
            InstallVtableHook(static_cast<std::uintptr_t>(vt));
        }
        DWORD oldProtect = 0;
        if (VirtualProtect(g_addr, 1, PAGE_EXECUTE_READWRITE, &oldProtect)) {
            g_addr[0] = g_original;
            VirtualProtect(g_addr, 1, oldProtect, &oldProtect);
        }
        ctx->EFlags |= 0x100; // single-step one original instruction, then re-arm
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_SINGLE_STEP && g_addr) {
        // Only one thread can be in this tiny trap window at a time in practice.
        DWORD oldProtect = 0;
        if (VirtualProtect(g_addr, 1, PAGE_EXECUTE_READWRITE, &oldProtect)) {
            g_addr[0] = 0xCC;
            VirtualProtect(g_addr, 1, oldProtect, &oldProtect);
        }
        ctx->EFlags &= ~static_cast<DWORD>(0x100);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void UiHookProbeSetFlow(int phase, bool inRoom) {
    g_phase.store(phase);
    g_inRoom.store(inRoom);
}

void UiHookProbeTick() {
    if (!g_hookedSlot) {
        // Install before the first confirmation, otherwise the first "操控角色"
        // confirm would already have been dispatched through the old slot.
        // vtable RVA from the real hit: vt = exe base + 0x22105F0 (ASLR-relative).
        HMODULE exe = GetModuleHandleW(nullptr);
        if (exe) {
            const auto vt = reinterpret_cast<std::uintptr_t>(exe) + 0x22105F0;
            void** slot = reinterpret_cast<void**>(vt + 0x50);
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(slot, &mbi, sizeof(mbi)) && (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) {
                const auto fn = *slot;
                if (fn) {
                    LogInfo("ui.hook.vtable_preinstall vt_rva=22105f0");
                    InstallVtableHook(vt);
                }
            }
        }
    }
    if (g_installed) return;
    HMODULE dinput = GetModuleHandleW(L"DINPUT8.dll");
    if (!dinput) return;
    BYTE* addr = reinterpret_cast<BYTE*>(dinput) + kConfirmFunctionRva;
    DWORD oldProtect = 0;
    if (!VirtualProtect(addr, 1, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        LogWarn("ui.probe.install_failed VirtualProtect=0");
        g_installed = true; // do not spam
        return;
    }
    g_original = addr[0];
    DWORD ignored = 0;
    g_veh = AddVectoredExceptionHandler(1, &BreakpointHandler);
    addr[0] = 0xCC;
    VirtualProtect(addr, 1, oldProtect, &ignored);
    g_addr = addr;
    g_installed = true;
    char line[256];
    std::snprintf(line, sizeof(line), "ui.probe.selector_confirm_installed base=%llx rva=%llx orig=%02x",
                  static_cast<unsigned long long>(reinterpret_cast<DWORD_PTR>(dinput)),
                  static_cast<unsigned long long>(kConfirmFunctionRva), g_original);
    LogInfo(line);
}

} // namespace ng4coop
