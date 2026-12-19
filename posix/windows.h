/* SPDX-License-Identifier: LGPL-3.0-only
 * The part of the Win32 API OpenVCX uses, on POSIX threads, a tty or an Android usbfs fd.
 * DWORD and LONG are 32 bits as on Windows; long stays the platform's own. */
#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#define WINAPI
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define INFINITE 0xFFFFFFFFu
#define MAXDWORD 0xFFFFFFFFu
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define OPEN_EXISTING 3
#define PURGE_TXABORT 1
#define PURGE_RXABORT 2
#define PURGE_TXCLEAR 4
#define PURGE_RXCLEAR 8
#define SETDTR 5
#define CLRDTR 6
#define SETRTS 3
#define CLRRTS 4
#define NOPARITY 0
#define ONESTOPBIT 0
#define DTR_CONTROL_DISABLE 0
#define DTR_CONTROL_ENABLE 1
#define RTS_CONTROL_DISABLE 0
#define RTS_CONTROL_ENABLE 1
#define EVENT_MODIFY_STATE 2
#define SYNCHRONIZE 0x100000
#define DLL_PROCESS_DETACH 0
#define DLL_PROCESS_ATTACH 1
#define DLL_THREAD_ATTACH 2
#define DLL_THREAD_DETACH 3
#define GET_MODULE_HANDLE_EX_FLAG_PIN 1
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 2
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 4
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_HANDLE 6
#define ERROR_GEN_FAILURE 31
#define ERROR_SHARING_VIOLATION 32
#define ERROR_BAD_COMMAND 22
#define ERROR_OPERATION_ABORTED 995
#define ERROR_DEVICE_NOT_CONNECTED 1167
#define ERROR_DEV_NOT_EXIST 55
#define ERROR_DEVICE_REMOVED 1617
#define ERROR_ALREADY_EXISTS 183
#define ODDPARITY 1
#define EVENPARITY 2
#define MARKPARITY 3
#define TWOSTOPBITS 2
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_SHARE_DELETE 4
#define PROV_RSA_AES 24
#define CRYPT_VERIFYCONTEXT 0xF0000000u
#define CALG_SHA_256 0x800Cu
#define HP_HASHVAL 2
#define SRWLOCK_INIT PTHREAD_RWLOCK_INITIALIZER

typedef int BOOL;
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD, *LPDWORD, ULONG, UINT;
typedef int32_t LONG;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef size_t SIZE_T;
typedef void *HANDLE, *HINSTANCE, *HMODULE, *LPVOID, *PVOID;
typedef const void *LPCVOID;
typedef char CHAR, *LPSTR;
typedef const char *LPCSTR;
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
typedef void SECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES, OVERLAPPED, *LPOVERLAPPED;
typedef pthread_mutex_t CRITICAL_SECTION;
typedef pthread_rwlock_t SRWLOCK;
typedef uintptr_t HCRYPTPROV, HCRYPTHASH;
typedef union {
    struct { DWORD LowPart; LONG HighPart; };
    LONGLONG QuadPart;
} LARGE_INTEGER;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef struct {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME;
typedef struct {
    DWORD DCBlength, BaudRate;
    DWORD fBinary : 1, fParity : 1, fOutxCtsFlow : 1, fOutxDsrFlow : 1, fDtrControl : 2,
        fDsrSensitivity : 1, fTXContinueOnXoff : 1, fOutX : 1, fInX : 1, fErrorChar : 1,
        fNull : 1, fRtsControl : 2, fAbortOnError : 1, fDummy2 : 17;
    WORD wReserved, XonLim, XoffLim;
    BYTE ByteSize, Parity, StopBits;
    char XonChar, XoffChar, ErrorChar, EofChar, EvtChar;
    WORD wReserved1;
} DCB;
typedef struct {
    DWORD ReadIntervalTimeout, ReadTotalTimeoutMultiplier, ReadTotalTimeoutConstant,
        WriteTotalTimeoutMultiplier, WriteTotalTimeoutConstant;
} COMMTIMEOUTS;
typedef struct { DWORD flags, cbInQue, cbOutQue; } COMSTAT;

#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _snprintf snprintf

void InitializeCriticalSection(CRITICAL_SECTION *cs);
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin);
void DeleteCriticalSection(CRITICAL_SECTION *cs);
void EnterCriticalSection(CRITICAL_SECTION *cs);
void LeaveCriticalSection(CRITICAL_SECTION *cs);
#define AcquireSRWLockExclusive(l) pthread_rwlock_wrlock(l)
#define ReleaseSRWLockExclusive(l) pthread_rwlock_unlock(l)
#define AcquireSRWLockShared(l) pthread_rwlock_rdlock(l)
#define ReleaseSRWLockShared(l) pthread_rwlock_unlock(l)

HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name);
#define CreateEvent CreateEventA
HANDLE OpenEventA(DWORD access, BOOL inherit, LPCSTR name);
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn,
                    LPVOID arg, DWORD flags, LPDWORD id);
BOOL CloseHandle(HANDLE h);

DWORD GetLastError(void);
void SetLastError(DWORD e);
void Sleep(DWORD ms);
DWORD GetTickCount(void);
ULONGLONG GetTickCount64(void);
BOOL QueryPerformanceCounter(LARGE_INTEGER *c);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f);
void GetSystemTimeAsFileTime(FILETIME *ft);
void GetLocalTime(SYSTEMTIME *st);
DWORD GetCurrentProcessId(void);
DWORD GetCurrentThreadId(void);
HANDLE GetCurrentProcess(void);
BOOL ReadProcessMemory(HANDLE p, LPCVOID from, LPVOID to, SIZE_T n, SIZE_T *got);
BOOL WriteProcessMemory(HANDLE p, LPVOID to, LPCVOID from, SIZE_T n, SIZE_T *got);
DWORD GetModuleFileNameA(HMODULE mod, LPSTR out, DWORD cap);
BOOL GetModuleHandleExA(DWORD flags, LPCSTR addr, HMODULE *mod);
DWORD GetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, LPSTR out, DWORD cap,
                               LPCSTR file);
void OutputDebugStringA(LPCSTR s);
unsigned timeBeginPeriod(unsigned ms);
BOOL DisableThreadLibraryCalls(HMODULE mod);
BOOL CancelSynchronousIo(HANDLE thread);
/* No CryptoAPI: the build fingerprint in the log says "unavailable". */
BOOL CryptAcquireContextA(HCRYPTPROV *p, LPCSTR c, LPCSTR prov, DWORD type, DWORD flags);
BOOL CryptCreateHash(HCRYPTPROV p, DWORD alg, uintptr_t key, DWORD flags, HCRYPTHASH *h);
BOOL CryptHashData(HCRYPTHASH h, const BYTE *d, DWORD n, DWORD flags);
BOOL CryptGetHashParam(HCRYPTHASH h, DWORD param, BYTE *out, DWORD *n, DWORD flags);
BOOL CryptDestroyHash(HCRYPTHASH h);
BOOL CryptReleaseContext(HCRYPTPROV p, DWORD flags);
unsigned timeEndPeriod(unsigned ms);

static inline LONG InterlockedExchange(volatile LONG *p, LONG v)
{
    return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedCompareExchange(volatile LONG *p, LONG v, LONG cmp)
{
    __atomic_compare_exchange_n(p, &cmp, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return cmp;
}
static inline LONG InterlockedExchangeAdd(volatile LONG *p, LONG v)
{
    return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedIncrement(volatile LONG *p)
{
    return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedDecrement(volatile LONG *p)
{
    return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST);
}

/* The port: a tty path, or "usbfd:<fd>" for the Nano's USB node opened by Android. */
HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                   DWORD disposition, DWORD flags, HANDLE tmpl);
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov);
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD wrote, LPOVERLAPPED ov);
BOOL GetCommState(HANDLE h, DCB *dcb);
BOOL SetCommState(HANDLE h, DCB *dcb);
BOOL SetupComm(HANDLE h, DWORD in, DWORD out);
BOOL GetCommTimeouts(HANDLE h, COMMTIMEOUTS *to);
BOOL SetCommTimeouts(HANDLE h, COMMTIMEOUTS *to);
BOOL PurgeComm(HANDLE h, DWORD flags);
BOOL ClearCommError(HANDLE h, LPDWORD errors, COMSTAT *st);
BOOL EscapeCommFunction(HANDLE h, DWORD fn);
