/* SPDX-License-Identifier: LGPL-3.0-only
 * windows.h on POSIX: locks, events, threads, clocks, and the Nano's serial port as a tty
 * an Android usbfs fd (CH343 in CDC mode, or an FTDI FT232R), or a VCX SE's TCP port. */
#include "windows.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/usbdevice_fs.h>
#endif
#ifdef __APPLE__
#define IOSSIOSPEED _IOW('T', 2, speed_t) /* IOKit/serial/ioss.h: any baud rate */
#endif

static __thread DWORD last_error;
DWORD GetLastError(void) { return last_error; }
void SetLastError(DWORD e) { last_error = e; }

void InitializeCriticalSection(CRITICAL_SECTION *cs)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(cs, &a);
    pthread_mutexattr_destroy(&a);
}
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin)
{
    (void)spin;
    InitializeCriticalSection(cs);
    return TRUE;
}
void DeleteCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_destroy(cs); }
void EnterCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_lock(cs); }
void LeaveCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_unlock(cs); }

enum { H_EVENT = 1, H_THREAD, H_PORT };

typedef struct {
    int kind;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    bool manual, set;
} event_t;

typedef struct {
    int kind;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t th;
    bool done, closed;
    LPTHREAD_START_ROUTINE fn;
    LPVOID arg;
} thread_t;

static void cond_init(pthread_cond_t *cv)
{
#ifdef __APPLE__
    pthread_cond_init(cv, NULL);
#else
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(cv, &a);
    pthread_condattr_destroy(&a);
#endif
}

/* false on timeout */
static bool cond_wait_ms(pthread_cond_t *cv, pthread_mutex_t *mu, DWORD ms)
{
    if (ms == INFINITE)
        return pthread_cond_wait(cv, mu) == 0;
#ifdef __APPLE__
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    return pthread_cond_timedwait_relative_np(cv, mu, &t) != ETIMEDOUT;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(cv, mu, &t) != ETIMEDOUT;
#endif
}

/* Named events are how OpenVCX hands the port between processes on Windows; here a
 * name is ignored and OpenEventA finds nothing, so this process keeps its port. */
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name)
{
    (void)sa;
    (void)name;
    event_t *e = calloc(1, sizeof *e);
    if (!e)
        return NULL;
    e->kind = H_EVENT;
    pthread_mutex_init(&e->mu, NULL);
    cond_init(&e->cv);
    e->manual = manual;
    e->set = initial;
    return e;
}

HANDLE OpenEventA(DWORD access, BOOL inherit, LPCSTR name)
{
    (void)access;
    (void)inherit;
    (void)name;
    SetLastError(ERROR_FILE_NOT_FOUND);
    return NULL;
}

BOOL SetEvent(HANDLE h)
{
    event_t *e = h;
    if (!e || e->kind != H_EVENT)
        return FALSE;
    pthread_mutex_lock(&e->mu);
    e->set = true;
    if (e->manual)
        pthread_cond_broadcast(&e->cv);
    else
        pthread_cond_signal(&e->cv);
    pthread_mutex_unlock(&e->mu);
    return TRUE;
}

BOOL ResetEvent(HANDLE h)
{
    event_t *e = h;
    if (!e || e->kind != H_EVENT)
        return FALSE;
    pthread_mutex_lock(&e->mu);
    e->set = false;
    pthread_mutex_unlock(&e->mu);
    return TRUE;
}

static void *thread_main(void *p)
{
    thread_t *t = p;
    t->fn(t->arg);
    pthread_mutex_lock(&t->mu);
    t->done = true;
    bool closed = t->closed;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mu);
    if (closed)
        free(t);
    return NULL;
}

HANDLE CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn,
                    LPVOID arg, DWORD flags, LPDWORD id)
{
    (void)sa;
    (void)stack;
    (void)flags;
    thread_t *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    t->kind = H_THREAD;
    pthread_mutex_init(&t->mu, NULL);
    cond_init(&t->cv);
    t->fn = fn;
    t->arg = arg;
    if (pthread_create(&t->th, NULL, thread_main, t)) {
        free(t);
        return NULL;
    }
    pthread_detach(t->th);
    if (id)
        *id = (DWORD)(uintptr_t)t;
    return t;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
    int kind = h ? *(int *)h : 0;
    if (kind == H_EVENT) {
        event_t *e = h;
        pthread_mutex_lock(&e->mu);
        bool ok = true;
        while (!e->set && (ok = cond_wait_ms(&e->cv, &e->mu, ms)))
            ;
        ok = e->set;
        if (ok && !e->manual)
            e->set = false;
        pthread_mutex_unlock(&e->mu);
        return ok ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    }
    if (kind == H_THREAD) {
        thread_t *t = h;
        pthread_mutex_lock(&t->mu);
        while (!t->done && cond_wait_ms(&t->cv, &t->mu, ms))
            ;
        bool done = t->done;
        pthread_mutex_unlock(&t->mu);
        return done ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    }
    return WAIT_FAILED;
}

static BOOL port_close(HANDLE h);

BOOL CloseHandle(HANDLE h)
{
    int kind = h && h != INVALID_HANDLE_VALUE ? *(int *)h : 0;
    if (kind == H_EVENT) {
        event_t *e = h;
        pthread_cond_destroy(&e->cv);
        pthread_mutex_destroy(&e->mu);
        free(e);
        return TRUE;
    }
    if (kind == H_THREAD) {
        thread_t *t = h;
        pthread_mutex_lock(&t->mu);
        bool done = t->done;
        t->closed = true;
        pthread_mutex_unlock(&t->mu);
        if (done)
            free(t);
        return TRUE;
    }
    if (kind == H_PORT)
        return port_close(h);
    return FALSE;
}

static uint64_t mono_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

void Sleep(DWORD ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR)
        ;
}
DWORD GetTickCount(void) { return (DWORD)(mono_ns() / 1000000ull); }
ULONGLONG GetTickCount64(void) { return mono_ns() / 1000000ull; }
BOOL QueryPerformanceCounter(LARGE_INTEGER *c)
{
    c->QuadPart = (LONGLONG)mono_ns();
    return TRUE;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f)
{
    f->QuadPart = 1000000000LL;
    return TRUE;
}

void GetSystemTimeAsFileTime(FILETIME *ft)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    uint64_t v = ((uint64_t)t.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)t.tv_nsec / 100;
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
}

void GetLocalTime(SYSTEMTIME *st)
{
    struct timespec t;
    struct tm tm;
    clock_gettime(CLOCK_REALTIME, &t);
    localtime_r(&t.tv_sec, &tm);
    st->wYear = (WORD)(tm.tm_year + 1900);
    st->wMonth = (WORD)(tm.tm_mon + 1);
    st->wDayOfWeek = (WORD)tm.tm_wday;
    st->wDay = (WORD)tm.tm_mday;
    st->wHour = (WORD)tm.tm_hour;
    st->wMinute = (WORD)tm.tm_min;
    st->wSecond = (WORD)tm.tm_sec;
    st->wMilliseconds = (WORD)(t.tv_nsec / 1000000L);
}

DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
DWORD GetCurrentThreadId(void) { return (DWORD)(uintptr_t)pthread_self(); }
HANDLE GetCurrentProcess(void) { return (HANDLE)(intptr_t)-1; }

BOOL ReadProcessMemory(HANDLE p, LPCVOID from, LPVOID to, SIZE_T n, SIZE_T *got)
{
    (void)p;
    memcpy(to, from, n);
    if (got)
        *got = n;
    return TRUE;
}

BOOL WriteProcessMemory(HANDLE p, LPVOID to, LPCVOID from, SIZE_T n, SIZE_T *got)
{
    (void)p;
    memcpy(to, from, n);
    if (got)
        *got = n;
    return TRUE;
}

DWORD GetModuleFileNameA(HMODULE mod, LPSTR out, DWORD cap)
{
    if (!cap)
        return 0;
    out[0] = 0;
    if (!mod) {
        ssize_t n = readlink("/proc/self/exe", out, cap - 1);
        if (n < 0)
            return 0;
        out[n] = 0;
        return (DWORD)n;
    }
    Dl_info info;
    if (!dladdr(mod, &info) || !info.dli_fname)
        return 0;
    snprintf(out, cap, "%s", info.dli_fname);
    return (DWORD)strlen(out);
}

/* PIN keeps the library mapped for good, as OpenVCX asks before it starts its threads */
BOOL GetModuleHandleExA(DWORD flags, LPCSTR addr, HMODULE *mod)
{
    *mod = (HMODULE)addr;
    Dl_info info;
    if ((flags & GET_MODULE_HANDLE_EX_FLAG_PIN) && dladdr(addr, &info) && info.dli_fname)
        return dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE) != NULL;
    return TRUE;
}

DWORD GetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, LPSTR out, DWORD cap,
                               LPCSTR file)
{
    (void)sec;
    (void)key;
    (void)file;
    if (!cap)
        return 0;
    snprintf(out, cap, "%s", def ? def : "");
    return (DWORD)strlen(out);
}

void OutputDebugStringA(LPCSTR s) { (void)s; }
unsigned timeBeginPeriod(unsigned ms) { (void)ms; return 0; }
unsigned timeEndPeriod(unsigned ms) { (void)ms; return 0; }
BOOL DisableThreadLibraryCalls(HMODULE mod) { (void)mod; return TRUE; }
BOOL CancelSynchronousIo(HANDLE thread) { (void)thread; return FALSE; }

BOOL CryptAcquireContextA(HCRYPTPROV *p, LPCSTR c, LPCSTR prov, DWORD type, DWORD flags)
{
    (void)p; (void)c; (void)prov; (void)type; (void)flags;
    return FALSE;
}
BOOL CryptCreateHash(HCRYPTPROV p, DWORD alg, uintptr_t key, DWORD flags, HCRYPTHASH *h)
{
    (void)p; (void)alg; (void)key; (void)flags; (void)h;
    return FALSE;
}
BOOL CryptHashData(HCRYPTHASH h, const BYTE *d, DWORD n, DWORD flags)
{
    (void)h; (void)d; (void)n; (void)flags;
    return FALSE;
}
BOOL CryptGetHashParam(HCRYPTHASH h, DWORD param, BYTE *out, DWORD *n, DWORD flags)
{
    (void)h; (void)param; (void)out; (void)n; (void)flags;
    return FALSE;
}
BOOL CryptDestroyHash(HCRYPTHASH h) { (void)h; return TRUE; }
BOOL CryptReleaseContext(HCRYPTPROV p, DWORD flags) { (void)p; (void)flags; return TRUE; }

/* ---- the serial port ---- */

enum { TTY, CDC, FTDI, NET };

typedef struct {
    int kind;
    int fd, how;
    bool dead, own_fd;
    COMMTIMEOUTS to;
    DCB dcb;
    /* bytes read ahead: OpenVCX's sync probe reads one byte at a time */
    uint8_t ring[65536];
    size_t head, tail;
#ifdef __linux__
    int ep_in, ep_out, pkt, ctrl_ifc;
    uint8_t inbuf[512];
    struct usbdevfs_urb urb; /* ends in a flexible array: last */
#endif
} port_t;

static size_t ring_used(const port_t *p) { return p->tail - p->head; }

static void ring_put(port_t *p, const uint8_t *d, size_t n)
{
    for (size_t i = 0; i < n && ring_used(p) < sizeof p->ring; i++)
        p->ring[p->tail++ % sizeof p->ring] = d[i];
}

#ifdef __linux__
static int usb_ctrl(port_t *p, uint8_t type, uint8_t req, uint16_t val, uint16_t idx,
                    void *data, uint16_t len)
{
    struct usbdevfs_ctrltransfer c = { type, req, val, idx, len, 500, data };
    return ioctl(p->fd, USBDEVFS_CONTROL, &c);
}

static int usb_submit_in(port_t *p)
{
    memset(&p->urb, 0, sizeof p->urb);
    p->urb.type = USBDEVFS_URB_TYPE_BULK;
    p->urb.endpoint = (unsigned char)p->ep_in;
    p->urb.buffer = p->inbuf;
    p->urb.buffer_length = p->pkt;
    return ioctl(p->fd, USBDEVFS_SUBMITURB, &p->urb);
}

/* Interfaces and endpoints from the descriptors the usbfs fd reads back.  A CDC device
 * (the CH343) has a 0x02 control and a 0x0A data interface; anything else with one bulk
 * pair on interface 0 is taken for an FTDI chip. */
static bool usb_open(port_t *p)
{
    uint8_t d[1024];
    lseek(p->fd, 0, SEEK_SET);
    ssize_t n = read(p->fd, d, sizeof d);
    if (n < 18)
        return false;
    uint16_t vid = (uint16_t)(d[8] | d[9] << 8);
    int ifc = -1, cls = -1, comm = -1, data = -1, first = -1;
    p->ep_in = p->ep_out = p->pkt = 0;
    for (ssize_t i = 0; i + 6 <= n && d[i] >= 2; i += d[i]) {
        if (d[i + 1] == 4) {
            ifc = d[i + 2];
            cls = d[i + 5];
            if (first < 0)
                first = ifc;
            if (cls == 0x02)
                comm = ifc;
            if (cls == 0x0A)
                data = ifc;
        } else if (d[i + 1] == 5 && (d[i + 3] & 3) == 2 && (cls == 0x0A || (data < 0 && ifc == first))) {
            if (d[i + 2] & 0x80) {
                p->ep_in = d[i + 2];
                p->pkt = d[i + 4] | d[i + 5] << 8;
            } else {
                p->ep_out = d[i + 2];
            }
        }
    }
    if (!p->ep_in || !p->ep_out || !p->pkt || p->pkt > (int)sizeof p->inbuf)
        return false;
    p->how = data >= 0 ? CDC : vid == 0x0403 ? FTDI : -1;
    if (p->how < 0)
        return false;
    int claim[2] = { p->how == CDC ? comm : -1, p->how == CDC ? data : first };
    for (int k = 0; k < 2; k++) {
        if (claim[k] < 0)
            continue;
        struct usbdevfs_ioctl dc = { .ifno = claim[k], .ioctl_code = USBDEVFS_DISCONNECT };
        ioctl(p->fd, USBDEVFS_IOCTL, &dc);
        if (ioctl(p->fd, USBDEVFS_CLAIMINTERFACE, &claim[k]) < 0 && k)
            return false;
    }
    p->ctrl_ifc = p->how == CDC ? comm : first;
    return usb_submit_in(p) == 0;
}

/* 921600 8N1, DTR and RTS on, as SetCommState asks for */
static bool usb_line(port_t *p, DWORD baud)
{
    if (p->how == CDC) {
        if (p->ctrl_ifc < 0)
            return true;
        uint8_t line[7] = { (uint8_t)baud, (uint8_t)(baud >> 8), (uint8_t)(baud >> 16),
                            (uint8_t)(baud >> 24), 0, 0, 8 };
        return usb_ctrl(p, 0x21, 0x20, 0, (uint16_t)p->ctrl_ifc, line, sizeof line) >= 0 &&
               usb_ctrl(p, 0x21, 0x22, 3, (uint16_t)p->ctrl_ifc, NULL, 0) >= 0;
    }
    /* FT232R: 3 MHz / divisor, the fraction in eighths coded 0,4,2,6,1,5,3,7 */
    static const uint8_t frac[8] = { 0, 3, 2, 4, 1, 5, 6, 7 };
    uint32_t div8 = (3000000u * 8u + baud / 2) / baud;
    uint32_t enc = (div8 >> 3) | (uint32_t)frac[div8 & 7] << 14;
    uint16_t idx = (uint16_t)(enc >> 16);
    return usb_ctrl(p, 0x40, 0, 0, 0, NULL, 0) >= 0 &&                     /* reset */
           usb_ctrl(p, 0x40, 3, (uint16_t)enc, idx, NULL, 0) >= 0 &&        /* baud */
           usb_ctrl(p, 0x40, 4, 0x0008, 0, NULL, 0) >= 0 &&                 /* 8N1 */
           usb_ctrl(p, 0x40, 2, 0, 0, NULL, 0) >= 0 &&                      /* no flow control */
           usb_ctrl(p, 0x40, 1, 0x0303, 0, NULL, 0) >= 0 &&                 /* DTR, RTS */
           usb_ctrl(p, 0x40, 9, 1, 0, NULL, 0) >= 0;                        /* 1 ms latency */
}

/* whatever has arrived, without waiting */
static bool usb_pump(port_t *p)
{
    struct usbdevfs_urb *u;
    while (ioctl(p->fd, USBDEVFS_REAPURBNDELAY, &u) == 0) {
        if (u->status < 0)
            return false;
        uint8_t *b = p->inbuf;
        int n = u->actual_length;
        if (p->how == FTDI) {
            /* two modem status bytes lead every max-size packet */
            for (int off = 0; off < n; off += 64) {
                int end = off + 64 < n ? off + 64 : n;
                if (end - off > 2)
                    ring_put(p, b + off + 2, (size_t)(end - off - 2));
            }
        } else {
            ring_put(p, b, (size_t)n);
        }
        if (usb_submit_in(p) < 0)
            return false;
    }
    return errno == EAGAIN;
}
#endif

#ifdef __APPLE__
/* a rate termios takes; IOSSIOSPEED sets the real one after it */
static speed_t tty_speed(DWORD baud) { return baud > B230400 ? B230400 : baud; }
#else
static speed_t tty_speed(DWORD baud)
{
    switch (baud) {
    case 115200: return B115200;
    case 230400: return B230400;
    case 460800: return B460800;
    default: return B921600;
    }
}
#endif

static int tcp_connect(const char *host, const char *svc)
{
    struct addrinfo hint = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM,
                             .ai_flags = AI_NUMERICHOST | AI_NUMERICSERV }, *ai;
    if (getaddrinfo(host, svc, &hint, &ai))
        return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0), err = -1, one = 1;
    if (fd >= 0) {
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        fcntl(fd, F_SETFL, O_NONBLOCK);
        err = connect(fd, ai->ai_addr, ai->ai_addrlen) ? errno : 0;
        if (err == EINPROGRESS) {
            struct pollfd pf = { fd, POLLOUT, 0 };
            socklen_t n = sizeof err;
            if (poll(&pf, 1, 1500) <= 0)
                err = ETIMEDOUT;
            else
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &n);
        }
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef TCP_USER_TIMEOUT
        unsigned ms = 5000; /* out of WiFi range nothing else ends the connection */
        setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, &ms, sizeof ms);
#endif
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    }
    freeaddrinfo(ai);
    if (err && fd >= 0) {
        close(fd);
        fd = -1;
    }
    return fd;
}

/* "<ip>[:port]", or nothing for the two addresses a VCX SE has. */
static int net_open(const char *where)
{
    char host[64];
    snprintf(host, sizeof host, "%s", where);
    char *colon = strchr(host, ':');
    if (colon)
        *colon++ = 0;
    const char *svc = colon && *colon ? colon : "6820";
    if (*host)
        return tcp_connect(host, svc);
    int fd = tcp_connect("192.168.171.1", svc);
    return fd >= 0 ? fd : tcp_connect("192.168.8.1", svc);
}

HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                   DWORD disposition, DWORD flags, HANDLE tmpl)
{
    (void)access; (void)share; (void)sa; (void)disposition; (void)flags; (void)tmpl;
    if (!strncmp(path, "\\\\.\\", 4))
        path += 4;
    port_t *p = calloc(1, sizeof *p);
    if (!p) {
        SetLastError(ERROR_GEN_FAILURE);
        return INVALID_HANDLE_VALUE;
    }
    p->kind = H_PORT;
    p->dcb.BaudRate = 921600;
    p->dcb.ByteSize = 8;
#ifdef __linux__
    if (!strncmp(path, "usbfd:", 6)) {
        p->fd = fcntl(atoi(path + 6), F_DUPFD_CLOEXEC, 0);
        p->own_fd = true;
        if (p->fd < 0 || !usb_open(p)) {
            if (p->fd >= 0)
                close(p->fd);
            free(p);
            SetLastError(ERROR_FILE_NOT_FOUND);
            return INVALID_HANDLE_VALUE;
        }
        return p;
    }
#endif
    bool net = !strncmp(path, "tcp:", 4);
    p->how = net ? NET : TTY;
    p->own_fd = true;
    p->fd = net ? net_open(path + 4) : open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (p->fd < 0) {
        SetLastError(errno == EACCES ? ERROR_ACCESS_DENIED
                     : errno == EBUSY ? ERROR_SHARING_VIOLATION : ERROR_FILE_NOT_FOUND);
        free(p);
        return INVALID_HANDLE_VALUE;
    }
    return p;
}

static BOOL port_close(HANDLE h)
{
    port_t *p = h;
#ifdef __linux__
    if (p->how == CDC || p->how == FTDI) {
        ioctl(p->fd, USBDEVFS_DISCARDURB, &p->urb);
        struct usbdevfs_urb *u;
        while (ioctl(p->fd, USBDEVFS_REAPURBNDELAY, &u) == 0)
            ;
    }
#endif
    if (p->own_fd)
        close(p->fd);
    free(p);
    return TRUE;
}

static port_t *port(HANDLE h)
{
    port_t *p = h;
    if (!p || h == INVALID_HANDLE_VALUE || p->kind != H_PORT) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (p->dead) {
        SetLastError(ERROR_DEVICE_REMOVED);
        return NULL;
    }
    return p;
}

/* Never blocks: OpenVCX sets ReadIntervalTimeout = MAXDWORD and polls. */
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{
    (void)ov;
    *got = 0;
    port_t *p = port(h);
    if (!p)
        return FALSE;
    if (p->how == TTY || p->how == NET) {
        uint8_t tmp[4096];
        ssize_t r;
        while ((r = read(p->fd, tmp, sizeof tmp)) > 0)
            ring_put(p, tmp, (size_t)r);
        bool gone = r < 0 && errno != EAGAIN && errno != EINTR;
        gone |= r == 0 && p->how == NET;
#ifdef __APPLE__ /* no poll() on devices */
        gone |= r == 0;
#else
        struct pollfd pf = { p->fd, POLLIN, 0 };
        gone |= poll(&pf, 1, 0) > 0 && (pf.revents & (POLLHUP | POLLERR | POLLNVAL));
#endif
        if (gone)
            p->dead = true;
    }
#ifdef __linux__
    else if (!usb_pump(p)) {
        p->dead = true;
    }
#endif
    if (p->dead && !ring_used(p)) {
        SetLastError(ERROR_DEVICE_REMOVED);
        return FALSE;
    }
    uint8_t *out = buf;
    while (*got < n && ring_used(p))
        out[(*got)++] = p->ring[p->head++ % sizeof p->ring];
    return TRUE;
}

BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD wrote, LPOVERLAPPED ov)
{
    (void)ov;
    *wrote = 0;
    port_t *p = port(h);
    if (!p)
        return FALSE;
    const uint8_t *b = buf;
    uint64_t until = mono_ns() + (uint64_t)(p->to.WriteTotalTimeoutConstant ?
                                            p->to.WriteTotalTimeoutConstant : 500) * 1000000ull;
    while (*wrote < n) {
        ssize_t w;
#ifdef __linux__
        if (p->how == CDC || p->how == FTDI) {
            struct usbdevfs_bulktransfer bt = { (unsigned)p->ep_out, n - *wrote, 1000,
                                                (void *)(b + *wrote) };
            w = ioctl(p->fd, USBDEVFS_BULK, &bt);
        } else
#endif
            w = p->how == NET ? send(p->fd, b + *wrote, n - *wrote, MSG_NOSIGNAL)
                              : write(p->fd, b + *wrote, n - *wrote);
        if (w > 0) {
            *wrote += (DWORD)w;
            continue;
        }
        if (w < 0 && (errno == EINTR || errno == EAGAIN) && mono_ns() < until) {
            Sleep(1);
            continue;
        }
        if (w < 0 && errno != EAGAIN)
            p->dead = true;
        SetLastError(p->dead ? ERROR_DEVICE_REMOVED : ERROR_GEN_FAILURE);
        return FALSE;
    }
    return TRUE;
}

BOOL GetCommState(HANDLE h, DCB *dcb)
{
    port_t *p = port(h);
    if (!p)
        return FALSE;
    *dcb = p->dcb;
    return TRUE;
}

BOOL SetCommState(HANDLE h, DCB *dcb)
{
    port_t *p = port(h);
    if (!p)
        return FALSE;
    p->dcb = *dcb;
    if (p->how == NET)
        return TRUE;
#ifdef __linux__
    if (p->how != TTY)
        return usb_line(p, dcb->BaudRate);
#endif
    struct termios t;
    if (tcgetattr(p->fd, &t))
        return FALSE;
    cfmakeraw(&t);
    cfsetspeed(&t, tty_speed(dcb->BaudRate));
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cflag &= ~(tcflag_t)CRTSCTS;
    t.c_cc[VMIN] = 1; /* with 0, an empty read returns 0 instead of EAGAIN */
    t.c_cc[VTIME] = 0;
    if (tcsetattr(p->fd, TCSANOW, &t))
        return FALSE;
#ifdef __APPLE__
    speed_t speed = dcb->BaudRate;
    if (ioctl(p->fd, IOSSIOSPEED, &speed) && errno != ENOTTY) /* a pty has no speed */
        return FALSE;
#endif
    int lines = TIOCM_DTR | TIOCM_RTS;
    ioctl(p->fd, dcb->fDtrControl ? TIOCMBIS : TIOCMBIC, &lines);
    return TRUE;
}

BOOL SetupComm(HANDLE h, DWORD in, DWORD out)
{
    (void)in;
    (void)out;
    return port(h) != NULL;
}

BOOL GetCommTimeouts(HANDLE h, COMMTIMEOUTS *to)
{
    port_t *p = port(h);
    if (!p)
        return FALSE;
    *to = p->to;
    return TRUE;
}

BOOL SetCommTimeouts(HANDLE h, COMMTIMEOUTS *to)
{
    port_t *p = port(h);
    if (!p)
        return FALSE;
    p->to = *to;
    return TRUE;
}

BOOL PurgeComm(HANDLE h, DWORD flags)
{
    port_t *p = port(h);
    if (!p)
        return FALSE;
    if (flags & PURGE_RXCLEAR) {
        DWORD got;
        uint8_t junk[256];
        while (ReadFile(h, junk, sizeof junk, &got, NULL) && got)
            ;
        p->head = p->tail;
    }
    if (p->how == TTY)
        tcflush(p->fd, (flags & PURGE_RXCLEAR ? TCIFLUSH : 0) | (flags & PURGE_TXCLEAR ? TCOFLUSH : 0));
    return TRUE;
}

BOOL ClearCommError(HANDLE h, LPDWORD errors, COMSTAT *st)
{
    port_t *p = port(h);
    if (errors)
        *errors = 0;
    if (!p)
        return FALSE;
    if (st) {
        memset(st, 0, sizeof *st);
        st->cbInQue = (DWORD)ring_used(p);
    }
    return TRUE;
}

BOOL EscapeCommFunction(HANDLE h, DWORD fn)
{
    (void)fn;
    return port(h) != NULL;
}
