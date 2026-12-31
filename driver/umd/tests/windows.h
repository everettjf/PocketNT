// Host-only stand-ins for the single-threaded UMD test. No DLL or graphics runtime required.
#pragma once
#include <cassert>
#include <cstdarg>
#include <cstddef>
#include <cstdint>

#define WINAPI
#define __declspec(x)
using BOOL = int;
using BOOLEAN = unsigned char;
using HANDLE = void*;
using LONG = int32_t;
using LONGLONG = int64_t;
struct LARGE_INTEGER { LONGLONG QuadPart; };
inline LONGLONG clock_us = 0;
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* t) { t->QuadPart = clock_us; return 1; }
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000; return 1; }
using HRESULT = LONG;
using INT = int;
using UINT = unsigned;
using UINT32 = uint32_t;
using UINT64 = uint64_t;
using SIZE_T = size_t;
using USHORT = unsigned short;
using WCHAR = wchar_t;
struct RECT { LONG left, top, right, bottom; };
struct GUID;
constexpr BOOL TRUE = 1, FALSE = 0;
constexpr HRESULT S_OK = 0, E_FAIL = -1, E_OUTOFMEMORY = -2, E_NOTIMPL = -3, E_INVALIDARG = -4;

using SRWLOCK = bool;
constexpr SRWLOCK SRWLOCK_INIT = false;
inline void AcquireSRWLockExclusive(SRWLOCK* l) { assert(!*l); *l = true; }
inline void ReleaseSRWLockExclusive(SRWLOCK* l) { assert(*l); *l = false; }
inline void YieldProcessor() {}
inline UINT GetCurrentProcessId() { return 1; }
inline HANDLE GetModuleHandleW(const WCHAR*) { return nullptr; }
void* GetProcAddress(HANDLE, const char*);
void Sleep(UINT);
