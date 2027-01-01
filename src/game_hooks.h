#pragma once
// Native x64 detour, near-page allocation, and silence guard utilities.
// GTA VI 1.0.2.1 radio engine offsets/layout derived with credit from
// c4k3ss/GTA-VI-Spotify-Radio (MIT License, Copyright (c) 2026 c4k3ss).
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <atomic>

namespace lr {

inline bool IsAddrReadable(uintptr_t addr, size_t len) {
    if (addr < 0x10000 || addr > 0x7FFFFFFFFFFFULL) return false;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_GUARD)) return false;
    uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    if (addr + len > end) return false;
    return (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                           PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

inline uintptr_t AllocNearPage(uintptr_t image) {
    uintptr_t a = image;
    uintptr_t limit = image + 0x70000000ULL;
    MEMORY_BASIC_INFORMATION mbi = {};
    while (a < limit) {
        if (VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi)) == 0) return 0;
        uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (mbi.State == MEM_FREE && mbi.RegionSize >= 0x20000) {
            uintptr_t want = (b + 0xFFFFULL) & ~0xFFFFULL;
            void* p = VirtualAlloc(reinterpret_cast<LPVOID>(want), 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) return reinterpret_cast<uintptr_t>(p);
        }
        a = b + mbi.RegionSize;
    }
    return 0;
}

inline void WriteRipRel(std::vector<uint8_t>& buf, uintptr_t codeBase, const uint8_t* op, size_t opLen, uintptr_t target) {
    buf.insert(buf.end(), op, op + opLen);
    uintptr_t next = codeBase + buf.size() + 4;
    int32_t disp = static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(next));
    uint8_t d[4];
    memcpy(d, &disp, 4);
    buf.insert(buf.end(), d, d + 4);
}

inline bool PatchBytes(uintptr_t site, const uint8_t* newBytes, size_t len) {
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(site), len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(reinterpret_cast<void*>(site), newBytes, len);
    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(site), len, oldProt, &tmp);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(site), len);
    return true;
}

inline void MakeJmpRel32(uintptr_t site, uintptr_t target, size_t len, uint8_t* out) {
    out[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(site + 5));
    memcpy(out + 1, &rel, 4);
    for (size_t i = 5; i < len; i++) out[i] = 0x90;
}

// Writes an absolute 14-byte jump `ff 25 00 00 00 00 <u64 target>` at `at`, advancing `at` by 16 (aligned).
inline uintptr_t EmitAbsJmp(uintptr_t& cursor, uintptr_t target) {
    uintptr_t entry = cursor;
    uint8_t code[14];
    code[0] = 0xFF; code[1] = 0x25;
    code[2] = 0; code[3] = 0; code[4] = 0; code[5] = 0;
    memcpy(code + 6, &target, 8);
    memcpy(reinterpret_cast<void*>(cursor), code, 14);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(cursor), 14);
    cursor += 16;
    return entry;
}

// Detects if another mod (e.g. VISE) already installed a jump at `site`.
// Returns true and sets `outTarget` (address to call as original) if so.
inline bool DetectForeignJump(uintptr_t site, uintptr_t& outTarget, size_t& outPatchLen) {
    if (!IsAddrReadable(site, 14)) return false;
    auto b = reinterpret_cast<const uint8_t*>(site);
    if (b[0] == 0xE9) {
        int32_t rel = 0;
        memcpy(&rel, b + 1, 4);
        outTarget = static_cast<uintptr_t>(static_cast<int64_t>(site + 5) + rel);
        outPatchLen = 5;
        return true;
    }
    if (b[0] == 0xFF && b[1] == 0x25) {
        int32_t disp = 0;
        memcpy(&disp, b + 2, 4);
        uintptr_t slot = static_cast<uintptr_t>(static_cast<int64_t>(site + 6) + disp);
        if (!IsAddrReadable(slot, 8)) return false;
        outTarget = *reinterpret_cast<const uintptr_t*>(slot);
        outPatchLen = 6;
        return true;
    }
    return false;
}

// Installs a clean detour at `site`:
// - If `site` starts with `expect` (len bytes, >=5): builds trampoline executing `expect` + abs jmp to `site+len`.
// - If `site` already has a foreign hook (E9 rel32 or FF 25 [rip+disp]): chains in front of it!
// Uses a 5-byte `jmp rel32` relay inside `cursor` (within +-2 GB of image) -> abs jmp to `hookFn`.
inline bool InstallDetour(uintptr_t& cursor, uintptr_t site, const uint8_t* expect, size_t expectLen,
                          uintptr_t hookFn, uintptr_t& outOrig, const char* name, void (*logFn)(const char*, ...)) {
    if (!IsAddrReadable(site, expectLen)) {
        if (logFn) logFn("hook: %s unreadable at 0x%llX", name, (unsigned long long)site);
        return false;
    }
    auto cur = reinterpret_cast<const uint8_t*>(site);
    uintptr_t foreignTarget = 0;
    size_t foreignLen = 0;
    if (memcmp(cur, expect, expectLen) == 0) {
        // Build trampoline: <expect bytes> + jmp abs (site + expectLen)
        uintptr_t tramp = cursor;
        memcpy(reinterpret_cast<void*>(tramp), expect, expectLen);
        uint8_t jmp[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
        uintptr_t cont = site + expectLen;
        memcpy(jmp + 6, &cont, 8);
        memcpy(reinterpret_cast<void*>(tramp + expectLen), jmp, 14);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(tramp), expectLen + 14);
        cursor = (cursor + expectLen + 14 + 15) & ~15ULL;
        outOrig = tramp;

        uintptr_t relay = EmitAbsJmp(cursor, hookFn);
        uint8_t patch[16] = {};
        MakeJmpRel32(site, relay, expectLen, patch);
        if (!PatchBytes(site, patch, expectLen)) {
            if (logFn) logFn("hook: %s VirtualProtect failed", name);
            return false;
        }
        return true;
    }
    if (DetectForeignJump(site, foreignTarget, foreignLen)) {
        // Chain cleanly in front of foreign hook (e.g. VISE at text resolve 0x37580D0)
        // Only patch 5 bytes if it was E9, or 6 bytes (leaving [rip+disp32] target untouched in place if disp!=0)
        if (cur[0] == 0xFF && cur[1] == 0x25) {
            int32_t disp = 0;
            memcpy(&disp, cur + 2, 4);
            if (disp == 0) {
                // Direct FF 25 00 00 00 00 <u64> (14 bytes total): save original target in our slot, replace ONLY the 8-byte target!
                uintptr_t slot = site + 6;
                outOrig = *reinterpret_cast<const uintptr_t*>(slot);
                if (!PatchBytes(slot, reinterpret_cast<const uint8_t*>(&hookFn), 8)) {
                    if (logFn) logFn("hook: %s failed to chain FF 25 target", name);
                    return false;
                }
                if (logFn) logFn("hook: %s chained onto existing FF 25 hook (prev=0x%llX)", name, (unsigned long long)outOrig);
                return true;
            }
        }
        outOrig = foreignTarget;
        uintptr_t relay = EmitAbsJmp(cursor, hookFn);
        uint8_t patch[16] = {};
        MakeJmpRel32(site, relay, foreignLen, patch);
        if (!PatchBytes(site, patch, foreignLen)) {
            if (logFn) logFn("hook: %s failed to chain foreign jump", name);
            return false;
        }
        if (logFn) logFn("hook: %s chained in front of foreign hook (prev=0x%llX)", name, (unsigned long long)outOrig);
        return true;
    }
    if (logFn) logFn("hook: %s unexpected bytes %02X %02X %02X %02X %02X", name, cur[0], cur[1], cur[2], cur[3], cur[4]);
    return false;
}

} // namespace lr
