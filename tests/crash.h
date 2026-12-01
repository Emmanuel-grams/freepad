// Says where a test program crashed: module and offset of every frame, for addr2line.
#pragma once
#include <cstdio>
#include <cstring>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

inline LONG CALLBACK sayWhere(EXCEPTION_POINTERS* e) {
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    static bool once = false;
    if (once || (code != 0xC0000005 && code != 0xC0000374 && code != 0xC00000FD)) return EXCEPTION_CONTINUE_SEARCH;
    once = true;
    void* frames[60];
    const USHORT n = CaptureStackBackTrace(0, 60, frames, nullptr);
    std::fprintf(stderr, "CRASH %lx touching %p\n", code, reinterpret_cast<void*>(e->ExceptionRecord->ExceptionInformation[1]));
    for (int i = 0; i < n; ++i) {
        HMODULE m = nullptr;
        char name[300] = "";
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(frames[i]), &m);
        GetModuleFileNameA(m, name, sizeof(name));
        const char* last = std::strrchr(name, 92);
        std::fprintf(stderr, "%s +%llx\n", last ? last + 1 : name, static_cast<unsigned long long>(static_cast<char*>(frames[i]) - reinterpret_cast<char*>(m)));
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
