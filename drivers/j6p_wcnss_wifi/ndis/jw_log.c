/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * jw_log.c - Lightweight PASSIVE_LEVEL diagnostic logger for Galaxy J6+ Wi-Fi
 * Writes to \??\C:\J6P_Stage\wifi_drv.log (capped at 128 KB with wrap).
 * Strictly no-op above PASSIVE_LEVEL; closes handle after every flush so
 * TWRP / Notepad can read the file safely at any time.
 */
#include "J250fWifi.h"
#include <stdarg.h>

extern int __cdecl _vsnprintf(char *buffer, size_t count, const char *format, va_list argptr);

#define JW_LOG_MAX_BYTES 131072u
#define JW_EARLY_CAP     8192u

static KSPIN_LOCK g_LogLock;
static LONG g_LogInit;
static volatile LONG g_LogDisabled;
static volatile LONG g_LastLogStatus;
static volatile LONG g_LogWrites;
static CHAR g_EarlyBuf[JW_EARLY_CAP];
static CHAR g_FlushBuf[JW_EARLY_CAP];
static ULONG g_EarlyLen;

void JwLogSetEnabled(BOOLEAN enabled)
{
    InterlockedExchange(&g_LogDisabled, enabled ? 0 : 1);
}

void JwLogStats(LONG *lastStatus, ULONG *writes)
{
    if (lastStatus) *lastStatus = g_LastLogStatus;
    if (writes) *writes = (ULONG)g_LogWrites;
}

static void JwLogEnsureInit(void)
{
    if (InterlockedCompareExchange(&g_LogInit, 1, 0) == 0) {
        KeInitializeSpinLock(&g_LogLock);
    }
}

static void JwEarlyAppend(const char *data, ULONG len)
{
    KIRQL oldIrql;
    if (!data || !len) return;
    JwLogEnsureInit();
    KeAcquireSpinLock(&g_LogLock, &oldIrql);
    if (len < JW_EARLY_CAP - g_EarlyLen) {
        RtlCopyMemory(g_EarlyBuf + g_EarlyLen, data, len);
        g_EarlyLen += len;
    }
    KeReleaseSpinLock(&g_LogLock, oldIrql);
}

static void JwWriteRaw(const char *data, ULONG len)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    FILE_STANDARD_INFORMATION fsi;
    LARGE_INTEGER eof;
    NTSTATUS st;
    BOOLEAN wrap = FALSE;

    if (g_LogDisabled || !data || !len || KeGetCurrentIrql() != PASSIVE_LEVEL) return;

    eof.LowPart = FILE_WRITE_TO_END_OF_FILE;
    eof.HighPart = -1;

    RtlInitUnicodeString(&path, L"\\??\\C:\\J6P_Stage\\wifi_drv.log");
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    RtlZeroMemory(&iosb, sizeof(iosb));
    st = ZwCreateFile(&h, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                      &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                      FILE_OPEN_IF,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE,
                      NULL, 0);
    InterlockedExchange(&g_LastLogStatus, (LONG)st);
    if (!NT_SUCCESS(st)) {
        JwEarlyAppend(data, len);
        return;
    }

    RtlZeroMemory(&fsi, sizeof(fsi));
    RtlZeroMemory(&iosb, sizeof(iosb));
    if (NT_SUCCESS(ZwQueryInformationFile(h, &iosb, &fsi, sizeof(fsi), FileStandardInformation))) {
        if (fsi.EndOfFile.QuadPart >= (LONGLONG)JW_LOG_MAX_BYTES) {
            wrap = TRUE;
        }
    }
    if (wrap) {
        static const char wrapHdr[] = "[WRAP 128KB]\r\n";
        ZwClose(h);
        h = NULL;
        RtlZeroMemory(&iosb, sizeof(iosb));
        st = ZwCreateFile(&h, FILE_WRITE_DATA | FILE_APPEND_DATA | SYNCHRONIZE,
                          &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ | FILE_SHARE_WRITE,
                          FILE_OVERWRITE_IF,
                          FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE,
                          NULL, 0);
        if (!NT_SUCCESS(st)) return;
        RtlZeroMemory(&iosb, sizeof(iosb));
        (void)ZwWriteFile(h, NULL, NULL, NULL, &iosb, (PVOID)wrapHdr, sizeof(wrapHdr) - 1, &eof, NULL);
    }

    /* Flush any buffered early lines first (static buffer avoids 8 KB stack usage). */
    if (g_EarlyLen) {
        ULONG flushLen = 0;
        KIRQL oldIrql;
        JwLogEnsureInit();
        KeAcquireSpinLock(&g_LogLock, &oldIrql);
        if (g_EarlyLen) {
            flushLen = g_EarlyLen;
            RtlCopyMemory(g_FlushBuf, g_EarlyBuf, flushLen);
            g_EarlyLen = 0;
        }
        KeReleaseSpinLock(&g_LogLock, oldIrql);
        if (flushLen) {
            RtlZeroMemory(&iosb, sizeof(iosb));
            (void)ZwWriteFile(h, NULL, NULL, NULL, &iosb, g_FlushBuf, flushLen, &eof, NULL);
        }
    }

    RtlZeroMemory(&iosb, sizeof(iosb));
    st = ZwWriteFile(h, NULL, NULL, NULL, &iosb, (PVOID)data, len, &eof, NULL);
    InterlockedExchange(&g_LastLogStatus, (LONG)st);
    if (NT_SUCCESS(st)) InterlockedIncrement(&g_LogWrites);
    ZwClose(h);
}

void JwLogf(const char *fmt, ...)
{
    char line[512];
    ULONGLONG ms;
    int prefix, body;
    va_list ap;

    if (g_LogDisabled || !fmt || KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    JwLogEnsureInit();

    ms = KeQueryInterruptTime() / 10000ULL;
    /* Manual unsigned prefix to avoid format specifier quirks. */
    prefix = 0;
    {
        va_list dummy;
        (void)dummy;
    }
    /* Build timestamp + formatted body via _vsnprintf helper. */
    {
        ULONGLONG sec = ms / 1000ULL;
        ULONG rem = (ULONG)(ms % 1000ULL);
        char rev[24];
        int n = 0;
        line[prefix++] = '[';
        if (sec == 0) {
            rev[n++] = '0';
        } else {
            while (sec && n < 20) { rev[n++] = (char)('0' + (sec % 10)); sec /= 10; }
        }
        while (n > 0) line[prefix++] = rev[--n];
        line[prefix++] = '.';
        line[prefix++] = (char)('0' + ((rem / 100) % 10));
        line[prefix++] = (char)('0' + ((rem / 10) % 10));
        line[prefix++] = (char)('0' + (rem % 10));
        line[prefix++] = ']';
        line[prefix++] = ' ';
    }

    va_start(ap, fmt);
    body = _vsnprintf(line + prefix, sizeof(line) - prefix - 3, fmt, ap);
    va_end(ap);
    if (body < 0) body = (int)(sizeof(line) - prefix - 3);
    prefix += body;
    line[prefix++] = '\r';
    line[prefix++] = '\n';
    line[prefix] = '\0';

    JwWriteRaw(line, (ULONG)prefix);
}
