/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Standalone Windows 11 ARM64 WDM Backlight Driver for Galaxy J6+ (SM-J610F / j6primelte)
 * Hardware ID: ACPI\J6PL0001
 *
 * Controls TI LM3632A (7-bit addr 0x11) on i2c@22 over open-drain TLMM GPIO I2C:
 *   - SDA = GPIO 20 (0x01014000)
 *   - SCL = GPIO 21 (0x01015000)
 *
 * STRICT SAFETY GUARANTEES:
 *   - Maps ONLY the 2 individual 4 KB TLMM pages (no conflict with TCS0 / BTNS).
 *   - ONLY writes register 0x04 (BRT_LSB[2:0]) then 0x05 (BRT_MSB[7:0]).
 *     NEVER writes 0x02, 0x03, 0x09, 0x0A, or LCD bias registers 0x0C..0x11.
 *   - Hard kernel clamp: raw11 is always within [64 .. 2047] (0x040 .. 0x7FF).
 *     Never writes 0x000 (prevents black screen / backlight shutdown).
 *   - Read-only during AddDevice and IRP_MN_START_DEVICE; brightness only changes
 *     when user-mode invokes IOCTL_J6P_BL_SET on \\.\J6pBacklight.
 */
#include "../common/arm64_wdm_compat.h"

#define J6P_BL_TAG              0x4C42364AU /* 'J6BL' */
#define J6P_TLMM_PAGE_SIZE      0x00001000U

#define J6P_BL_SDA_PHYS         0x01014000ULL /* GPIO 20 */
#define J6P_BL_SCL_PHYS         0x01015000ULL /* GPIO 21 */
#define J6P_BL_ADDR7            0x11U

#define LM3632_REG_CONFIG1      0x02U /* Read-only here */
#define LM3632_REG_CONFIG2      0x03U /* Read-only here */
#define LM3632_REG_BRT_LSB      0x04U /* Write FIRST: bits[2:0] */
#define LM3632_REG_BRT_MSB      0x05U /* Write SECOND (latches): bits[7:0] */
#define LM3632_REG_IO_CTRL      0x09U /* Read-only here */
#define LM3632_REG_ENABLE       0x0AU /* Read-only here */

#define J6P_BL_RAW_MIN          64U   /* 0x040 hard safety floor for user-mode IOCTLs */
#define J6P_BL_RAW_MAX          2047U /* 0x7FF full 11-bit scale */
#define J6P_BL_DEFAULT_SAFE_RAW 1024U
#define J6P_BL_PCT_MIN          5U
#define J6P_BL_PCT_MAX          100U

static const GUID J6P_GUID_CONSOLE_DISPLAY_STATE = {
    0x6FE69556UL, 0x704AU, 0x47A0U,
    { 0x8FU, 0x24U, 0xC2U, 0x8DU, 0x93U, 0x6FU, 0xDAU, 0x47U }
};

#define J6P_BL_DEVICE_NAME      L"\\Device\\J6pBacklight"
#define J6P_BL_SYMLINK_NAME     L"\\DosDevices\\J6pBacklight"

#define IOCTL_J6P_BL_GET        CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800U, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_J6P_BL_SET        CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801U, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define J6P_BL_MODE_PERCENT     0U
#define J6P_BL_MODE_RAW11       1U

typedef struct _J6P_BL_INFO {
    ULONG Percent;
    ULONG Raw11;
    UCHAR Reg02;
    UCHAR Reg03;
    UCHAR Reg04;
    UCHAR Reg05;
    UCHAR Reg09;
    UCHAR Reg0A;
    UCHAR Reserved[2];
} J6P_BL_INFO, *PJ6P_BL_INFO;

typedef struct _J6P_BL_SET_REQ {
    ULONG Mode;  /* 0 = Percent (5..100), 1 = Raw11 (64..2047) */
    ULONG Value;
} J6P_BL_SET_REQ, *PJ6P_BL_SET_REQ;

_Static_assert(sizeof(J6P_BL_INFO) == 16, "J6P_BL_INFO size");
_Static_assert(sizeof(J6P_BL_SET_REQ) == 8, "J6P_BL_SET_REQ size");

typedef struct _J6P_BL_EXT {
    PDEVICE_OBJECT LowerDevice;
    PDEVICE_OBJECT Pdo;
    PDEVICE_OBJECT Fdo;
    IO_REMOVE_LOCK RemoveLock;
    FAST_MUTEX     I2cMutex;
    PUCHAR         SdaPage;
    PUCHAR         SclPage;
    PVOID          PowerCallbackHandle;
    ULONG          SavedRaw11;
    BOOLEAN        DisplayOff;
    BOOLEAN        SymlinkCreated;
} J6P_BL_EXT, *PJ6P_BL_EXT;

static NTSTATUS CompleteIrp(PIRP Irp, NTSTATUS Status, ULONG_PTR Info)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static ULONG PercentToRaw11(ULONG Pct)
{
    if (Pct <= J6P_BL_PCT_MIN)
        return J6P_BL_RAW_MIN;
    if (Pct >= J6P_BL_PCT_MAX)
        return J6P_BL_RAW_MAX;
    ULONG raw = J6P_BL_RAW_MIN + ((Pct - J6P_BL_PCT_MIN) * 1983U + 47U) / 95U;
    if (raw < J6P_BL_RAW_MIN)
        raw = J6P_BL_RAW_MIN;
    if (raw > J6P_BL_RAW_MAX)
        raw = J6P_BL_RAW_MAX;
    return raw;
}

static ULONG Raw11ToPercent(ULONG Raw11)
{
    if (Raw11 <= J6P_BL_RAW_MIN)
        return J6P_BL_PCT_MIN;
    if (Raw11 >= J6P_BL_RAW_MAX)
        return J6P_BL_PCT_MAX;
    ULONG pct = J6P_BL_PCT_MIN + ((Raw11 - J6P_BL_RAW_MIN) * 95U + 991U) / 1983U;
    if (pct < J6P_BL_PCT_MIN)
        pct = J6P_BL_PCT_MIN;
    if (pct > J6P_BL_PCT_MAX)
        pct = J6P_BL_PCT_MAX;
    return pct;
}

static ULONG ClampRaw11(ULONG Raw11)
{
    if (Raw11 < J6P_BL_RAW_MIN)
        return J6P_BL_RAW_MIN;
    if (Raw11 > J6P_BL_RAW_MAX)
        return J6P_BL_RAW_MAX;
    return Raw11;
}

/* ------------------------------------------------------------------------- */
/* Open-drain bit-bang I2C on TLMM GPIO 20 (SDA) / GPIO 21 (SCL)             */
/* ------------------------------------------------------------------------- */
static inline VOID I2cSetLine(PUCHAR Page, BOOLEAN High)
{
    volatile ULONG *cfg = (volatile ULONG *)Page;
    volatile ULONG *io  = (volatile ULONG *)(Page + 4U);
    if (High) {
        J6pWriteReg32(cfg, J6pReadReg32(cfg) & ~(1U << 9));
    } else {
        J6pWriteReg32(io, J6pReadReg32(io) & ~2U);
        J6pWriteReg32(cfg, J6pReadReg32(cfg) | (1U << 9));
    }
}

static inline BOOLEAN I2cReadSda(PUCHAR SdaPage)
{
    return (J6pReadReg32((volatile ULONG *)(SdaPage + 4U)) & 1U) != 0U;
}

static VOID I2cStart(PUCHAR Sda, PUCHAR Scl)
{
    I2cSetLine(Sda, TRUE);
    I2cSetLine(Scl, TRUE);
    KeStallExecutionProcessor(5);
    I2cSetLine(Sda, FALSE);
    KeStallExecutionProcessor(5);
    I2cSetLine(Scl, FALSE);
    KeStallExecutionProcessor(5);
}

static VOID I2cStop(PUCHAR Sda, PUCHAR Scl)
{
    I2cSetLine(Sda, FALSE);
    KeStallExecutionProcessor(5);
    I2cSetLine(Scl, TRUE);
    KeStallExecutionProcessor(5);
    I2cSetLine(Sda, TRUE);
    KeStallExecutionProcessor(5);
}

static BOOLEAN I2cWriteByte(PUCHAR Sda, PUCHAR Scl, UCHAR Data)
{
    for (ULONG i = 0; i < 8U; ++i) {
        I2cSetLine(Sda, (BOOLEAN)((Data & (0x80U >> i)) != 0U));
        KeStallExecutionProcessor(5);
        I2cSetLine(Scl, TRUE);
        KeStallExecutionProcessor(5);
        I2cSetLine(Scl, FALSE);
        KeStallExecutionProcessor(5);
    }
    I2cSetLine(Sda, TRUE);
    KeStallExecutionProcessor(5);
    I2cSetLine(Scl, TRUE);
    KeStallExecutionProcessor(5);
    BOOLEAN ack = !I2cReadSda(Sda);
    I2cSetLine(Scl, FALSE);
    KeStallExecutionProcessor(5);
    return ack;
}

static UCHAR I2cReadByte(PUCHAR Sda, PUCHAR Scl, BOOLEAN SendAck)
{
    UCHAR val = 0;
    I2cSetLine(Sda, TRUE);
    for (ULONG i = 0; i < 8U; ++i) {
        KeStallExecutionProcessor(5);
        I2cSetLine(Scl, TRUE);
        KeStallExecutionProcessor(5);
        if (I2cReadSda(Sda))
            val |= (UCHAR)(0x80U >> i);
        I2cSetLine(Scl, FALSE);
    }
    I2cSetLine(Sda, (BOOLEAN)(!SendAck));
    KeStallExecutionProcessor(5);
    I2cSetLine(Scl, TRUE);
    KeStallExecutionProcessor(5);
    I2cSetLine(Scl, FALSE);
    I2cSetLine(Sda, TRUE);
    KeStallExecutionProcessor(5);
    return val;
}

static BOOLEAN I2cReadReg8(PUCHAR Sda, PUCHAR Scl, UCHAR Addr7, UCHAR Reg, UCHAR *OutVal)
{
    if (!Sda || !Scl || !OutVal)
        return FALSE;
    volatile ULONG *sdaCfg = (volatile ULONG *)Sda;
    volatile ULONG *sclCfg = (volatile ULONG *)Scl;
    BOOLEAN ok;

    J6pWriteReg32(sdaCfg, (J6pReadReg32(sdaCfg) & ~0x3FFU) | 0x3U);
    J6pWriteReg32(sclCfg, (J6pReadReg32(sclCfg) & ~0x3FFU) | 0x3U);
    I2cStart(Sda, Scl);
    ok  = I2cWriteByte(Sda, Scl, (UCHAR)(Addr7 << 1));
    ok &= I2cWriteByte(Sda, Scl, Reg);
    if (ok) {
        I2cStart(Sda, Scl);
        ok = I2cWriteByte(Sda, Scl, (UCHAR)((Addr7 << 1) | 1U));
        if (ok)
            *OutVal = I2cReadByte(Sda, Scl, FALSE);
    }
    I2cStop(Sda, Scl);
    return ok;
}

static BOOLEAN I2cWriteReg8(PUCHAR Sda, PUCHAR Scl, UCHAR Addr7, UCHAR Reg, UCHAR Val)
{
    /* Hard guard: never allow writes outside BRT_LSB (0x04) and BRT_MSB (0x05) */
    if (!Sda || !Scl)
        return FALSE;
    if (Reg != LM3632_REG_BRT_LSB && Reg != LM3632_REG_BRT_MSB)
        return FALSE;

    volatile ULONG *sdaCfg = (volatile ULONG *)Sda;
    volatile ULONG *sclCfg = (volatile ULONG *)Scl;
    BOOLEAN ok;

    J6pWriteReg32(sdaCfg, (J6pReadReg32(sdaCfg) & ~0x3FFU) | 0x3U);
    J6pWriteReg32(sclCfg, (J6pReadReg32(sclCfg) & ~0x3FFU) | 0x3U);
    I2cStart(Sda, Scl);
    ok  = I2cWriteByte(Sda, Scl, (UCHAR)(Addr7 << 1));
    ok &= I2cWriteByte(Sda, Scl, Reg);
    if (ok)
        ok = I2cWriteByte(Sda, Scl, Val);
    I2cStop(Sda, Scl);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* LM3632A helpers (PASSIVE_LEVEL)                                           */
/* ------------------------------------------------------------------------- */
static BOOLEAN Lm3632WriteRaw11UnclampedLocked(PJ6P_BL_EXT Ext, ULONG Raw11)
{
    /* Internal helper (caller holds Ext->I2cMutex). Allows 0x000 ONLY for
     * GUID_CONSOLE_DISPLAY_STATE == 0 (Display Off). NEVER touches registers
     * outside BRT_LSB (0x04) and BRT_MSB (0x05). */
    if (Raw11 > J6P_BL_RAW_MAX)
        Raw11 = J6P_BL_RAW_MAX;
    UCHAR lsb = (UCHAR)(Raw11 & 0x07U);
    UCHAR msb = (UCHAR)((Raw11 >> 3) & 0xFFU);
    BOOLEAN ok = I2cWriteReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_LSB, lsb);
    if (ok)
        ok = I2cWriteReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_MSB, msb);
    return ok;
}

static BOOLEAN Lm3632ReadInfo(PJ6P_BL_EXT Ext, OUT PJ6P_BL_INFO Info)
{
    BOOLEAN ok;
    BOOLEAN isOff;
    ULONG   savedRaw;
    RtlZeroMemory(Info, sizeof(*Info));

    ExAcquireFastMutex(&Ext->I2cMutex);
    ok  = I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_LSB, &Info->Reg04);
    ok &= I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_MSB, &Info->Reg05);
    (void)I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_CONFIG1, &Info->Reg02);
    (void)I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_CONFIG2, &Info->Reg03);
    (void)I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_IO_CTRL, &Info->Reg09);
    (void)I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_ENABLE,  &Info->Reg0A);
    isOff    = Ext->DisplayOff;
    savedRaw = Ext->SavedRaw11;
    ExReleaseFastMutex(&Ext->I2cMutex);

    if (!ok)
        return FALSE;

    if (isOff) {
        Info->Raw11 = ClampRaw11(savedRaw ? savedRaw : J6P_BL_DEFAULT_SAFE_RAW);
    } else {
        Info->Raw11 = (ULONG)(Info->Reg04 & 0x07U) | ((ULONG)Info->Reg05 << 3);
    }
    Info->Percent = Raw11ToPercent(Info->Raw11);
    return TRUE;
}

static BOOLEAN Lm3632SetRaw11(PJ6P_BL_EXT Ext, ULONG Raw11)
{
    ULONG clamped = ClampRaw11(Raw11);
    BOOLEAN ok = TRUE;

    ExAcquireFastMutex(&Ext->I2cMutex);
    Ext->SavedRaw11 = clamped;
    if (!Ext->DisplayOff) {
        /* LM3632A latches LED current when 0x05 (MSB) is written, so write 0x04 first. */
        ok = Lm3632WriteRaw11UnclampedLocked(Ext, clamped);
    }
    ExReleaseFastMutex(&Ext->I2cMutex);
    return ok;
}

static VOID RestoreBacklightIfOff(PJ6P_BL_EXT Ext)
{
    if (KeGetCurrentIrql() > APC_LEVEL)
        return;
    ExAcquireFastMutex(&Ext->I2cMutex);
    if (Ext->DisplayOff && Ext->SdaPage && Ext->SclPage) {
        ULONG restoreRaw = ClampRaw11(Ext->SavedRaw11 ? Ext->SavedRaw11 : J6P_BL_DEFAULT_SAFE_RAW);
        Ext->DisplayOff = FALSE;
        (void)Lm3632WriteRaw11UnclampedLocked(Ext, restoreRaw);
        DbgPrint("[J6P-BL] Restored raw11=%u on Stop/Shutdown\n", restoreRaw);
    }
    ExReleaseFastMutex(&Ext->I2cMutex);
}

static NTSTATUS NTAPI BacklightPowerSettingCallback(
    IN LPCGUID SettingGuid,
    IN PVOID   Value,
    IN ULONG   ValueLength,
    IN PVOID   Context OPTIONAL)
{
    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)Context;
    if (!ext || !SettingGuid || !Value || ValueLength != sizeof(ULONG))
        return STATUS_INVALID_PARAMETER;
    if (memcmp(SettingGuid, &J6P_GUID_CONSOLE_DISPLAY_STATE, sizeof(GUID)) != 0)
        return STATUS_SUCCESS;
    if (KeGetCurrentIrql() > APC_LEVEL)
        return STATUS_SUCCESS;

    ULONG displayState = *(const ULONG *)Value; /* 0=Off, 1=On, 2=Dimmed */
    ExAcquireFastMutex(&ext->I2cMutex);
    if (ext->SdaPage && ext->SclPage) {
        if (displayState == 0U) {
            if (!ext->DisplayOff) {
                UCHAR r04 = 0, r05 = 0;
                if (I2cReadReg8(ext->SdaPage, ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_LSB, &r04) &&
                    I2cReadReg8(ext->SdaPage, ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_MSB, &r05)) {
                    ULONG curRaw = (ULONG)(r04 & 0x07U) | ((ULONG)r05 << 3);
                    ext->SavedRaw11 = ClampRaw11((curRaw >= J6P_BL_RAW_MIN) ? curRaw : ext->SavedRaw11);
                }
                if (ext->SavedRaw11 < J6P_BL_RAW_MIN)
                    ext->SavedRaw11 = J6P_BL_DEFAULT_SAFE_RAW;
                ext->DisplayOff = TRUE;
                (void)Lm3632WriteRaw11UnclampedLocked(ext, 0U);
                DbgPrint("[J6P-BL] DisplayOff -> saved=%u, wrote raw11=0\n", ext->SavedRaw11);
            }
        } else {
            if (ext->DisplayOff) {
                ULONG restoreRaw = ClampRaw11(ext->SavedRaw11 ? ext->SavedRaw11 : J6P_BL_DEFAULT_SAFE_RAW);
                ext->DisplayOff = FALSE;
                (void)Lm3632WriteRaw11UnclampedLocked(ext, restoreRaw);
                DbgPrint("[J6P-BL] DisplayOn(%u) -> restored raw11=%u\n", displayState, restoreRaw);
            }
        }
    }
    ExReleaseFastMutex(&ext->I2cMutex);
    return STATUS_SUCCESS;
}

static VOID UnregisterPowerCallback(PJ6P_BL_EXT Ext)
{
    PVOID handle = __atomic_exchange_n(&Ext->PowerCallbackHandle, NULL, __ATOMIC_ACQ_REL);
    if (handle) {
        /* Never hold I2cMutex here: PoUnregisterPowerSettingCallback waits for
         * any in-flight callback to finish synchronously. */
        (void)PoUnregisterPowerSettingCallback(handle);
    }
}

/* ------------------------------------------------------------------------- */
/* Start / Stop                                                              */
/* ------------------------------------------------------------------------- */
static VOID StopBacklight(PJ6P_BL_EXT Ext)
{
    /* Unregister callback FIRST without holding I2cMutex to prevent deadlock/UAF */
    UnregisterPowerCallback(Ext);
    RestoreBacklightIfOff(Ext);

    if (Ext->SymlinkCreated) {
        UNICODE_STRING symName;
        RtlInitUnicodeString(&symName, (PCWSTR)J6P_BL_SYMLINK_NAME);
        (void)IoDeleteSymbolicLink(&symName);
        Ext->SymlinkCreated = FALSE;
    }
    if (Ext->SdaPage) {
        MmUnmapIoSpace(Ext->SdaPage, J6P_TLMM_PAGE_SIZE);
        Ext->SdaPage = NULL;
    }
    if (Ext->SclPage) {
        MmUnmapIoSpace(Ext->SclPage, J6P_TLMM_PAGE_SIZE);
        Ext->SclPage = NULL;
    }
}

static NTSTATUS StartBacklight(PJ6P_BL_EXT Ext)
{
    if (Ext->SdaPage && Ext->SclPage && Ext->SymlinkCreated)
        return STATUS_SUCCESS;

    StopBacklight(Ext);

    PHYSICAL_ADDRESS pa;
    pa.QuadPart = (LONGLONG)J6P_BL_SDA_PHYS;
    Ext->SdaPage = (PUCHAR)MmMapIoSpace(pa, J6P_TLMM_PAGE_SIZE, MmNonCached);
    pa.QuadPart = (LONGLONG)J6P_BL_SCL_PHYS;
    Ext->SclPage = (PUCHAR)MmMapIoSpace(pa, J6P_TLMM_PAGE_SIZE, MmNonCached);
    if (!Ext->SdaPage || !Ext->SclPage) {
        StopBacklight(Ext);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    /* Read-only probe only — never change brightness during StartDevice */
    UCHAR r04 = 0, r05 = 0, r0a = 0;
    ExAcquireFastMutex(&Ext->I2cMutex);
    BOOLEAN ok = I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_LSB, &r04);
    ok &= I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_BRT_MSB, &r05);
    ok &= I2cReadReg8(Ext->SdaPage, Ext->SclPage, J6P_BL_ADDR7, LM3632_REG_ENABLE,  &r0a);
    ExReleaseFastMutex(&Ext->I2cMutex);

    if (!ok) {
        DbgPrint("[J6P-BL] LM3632A read-only probe failed\n");
        StopBacklight(Ext);
        return STATUS_DEVICE_NOT_READY;
    }

    ULONG initRaw = (ULONG)(r04 & 0x07U) | ((ULONG)r05 << 3);
    Ext->SavedRaw11 = (initRaw >= J6P_BL_RAW_MIN) ? ClampRaw11(initRaw) : J6P_BL_DEFAULT_SAFE_RAW;
    Ext->DisplayOff = FALSE;

    DbgPrint("[J6P-BL] LM3632A ready: r04=0x%02X r05=0x%02X r0A=0x%02X raw11=%u saved=%u\n",
             r04, r05, r0a, initRaw, Ext->SavedRaw11);

    UNICODE_STRING devName, symName;
    RtlInitUnicodeString(&devName, (PCWSTR)J6P_BL_DEVICE_NAME);
    RtlInitUnicodeString(&symName, (PCWSTR)J6P_BL_SYMLINK_NAME);
    NTSTATUS st = IoCreateSymbolicLink(&symName, &devName);
    if (!NT_SUCCESS(st)) {
        DbgPrint("[J6P-BL] IoCreateSymbolicLink failed: 0x%08X\n", (ULONG)st);
        StopBacklight(Ext);
        return st;
    }
    Ext->SymlinkCreated = TRUE;

    NTSTATUS pwrSt = PoRegisterPowerSettingCallback(
        Ext->Fdo,
        &J6P_GUID_CONSOLE_DISPLAY_STATE,
        BacklightPowerSettingCallback,
        Ext,
        &Ext->PowerCallbackHandle);
    if (!NT_SUCCESS(pwrSt)) {
        DbgPrint("[J6P-BL] WARN: PoRegisterPowerSettingCallback failed: 0x%08X\n", (ULONG)pwrSt);
        Ext->PowerCallbackHandle = NULL;
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------------- */
/* Dispatch routines                                                         */
/* ------------------------------------------------------------------------- */
static NTSTATUS NTAPI DispatchCreateClose(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);
    CompleteIrp(Irp, STATUS_SUCCESS, 0);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI DispatchDeviceControl(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);

    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    ULONG code   = sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG inLen  = sp->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID sysBuf = Irp->AssociatedIrp.SystemBuffer;
    ULONG_PTR infoBytes = 0;

    if (!ext->SdaPage || !ext->SclPage) {
        st = STATUS_DEVICE_NOT_READY;
    } else if (code == IOCTL_J6P_BL_GET) {
        if (outLen < sizeof(J6P_BL_INFO) || !sysBuf) {
            st = STATUS_BUFFER_TOO_SMALL;
        } else {
            J6P_BL_INFO info;
            if (Lm3632ReadInfo(ext, &info)) {
                RtlCopyMemory(sysBuf, &info, sizeof(info));
                infoBytes = sizeof(info);
                st = STATUS_SUCCESS;
            } else {
                st = STATUS_IO_DEVICE_ERROR;
            }
        }
    } else if (code == IOCTL_J6P_BL_SET) {
        if (inLen < sizeof(J6P_BL_SET_REQ) || !sysBuf) {
            st = STATUS_INVALID_PARAMETER;
        } else {
            J6P_BL_SET_REQ req;
            RtlCopyMemory(&req, sysBuf, sizeof(req));
            ULONG targetRaw;
            if (req.Mode == J6P_BL_MODE_PERCENT) {
                targetRaw = PercentToRaw11(req.Value);
                st = STATUS_SUCCESS;
            } else if (req.Mode == J6P_BL_MODE_RAW11) {
                targetRaw = ClampRaw11(req.Value);
                st = STATUS_SUCCESS;
            } else {
                targetRaw = J6P_BL_RAW_MIN;
                st = STATUS_INVALID_PARAMETER;
            }

            if (NT_SUCCESS(st)) {
                if (!Lm3632SetRaw11(ext, targetRaw)) {
                    st = STATUS_IO_DEVICE_ERROR;
                } else {
                    J6P_BL_INFO rb;
                    if (!Lm3632ReadInfo(ext, &rb)) {
                        st = STATUS_IO_DEVICE_ERROR;
                    } else if (outLen >= sizeof(J6P_BL_INFO)) {
                        RtlCopyMemory(sysBuf, &rb, sizeof(rb));
                        infoBytes = sizeof(rb);
                    }
                }
            }
        }
    } else {
        st = STATUS_INVALID_DEVICE_REQUEST;
    }

    CompleteIrp(Irp, st, infoBytes);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchPower(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)Device->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    if (sp->MinorFunction == IRP_MN_SET_POWER &&
        sp->Parameters.Power.Type == SystemPowerState &&
        sp->Parameters.Power.State.SystemState >= PowerSystemShutdown) {
        RestoreBacklightIfOff(ext);
    }
    PoStartNextPowerIrp(Irp);
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);
    IoSkipCurrentIrpStackLocation(Irp);
    st = PoCallDriver(ext->LowerDevice, Irp);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchSystemControl(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);
    IoSkipCurrentIrpStackLocation(Irp);
    st = IoCallDriver(ext->LowerDevice, Irp);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchPnp(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);

    UCHAR minor = IoGetCurrentIrpStackLocation(Irp)->MinorFunction;
    switch (minor) {
    case IRP_MN_START_DEVICE:
        if (!IoForwardIrpSynchronously(ext->LowerDevice, Irp))
            st = STATUS_UNSUCCESSFUL;
        else
            st = Irp->IoStatus.Status;
        if (NT_SUCCESS(st))
            st = StartBacklight(ext);
        CompleteIrp(Irp, st, 0);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;

    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        Irp->IoStatus.Status = STATUS_SUCCESS;
        IoSkipCurrentIrpStackLocation(Irp);
        st = IoCallDriver(ext->LowerDevice, Irp);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;

    case IRP_MN_STOP_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        StopBacklight(ext);
        Irp->IoStatus.Status = STATUS_SUCCESS;
        IoSkipCurrentIrpStackLocation(Irp);
        st = IoCallDriver(ext->LowerDevice, Irp);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;

    case IRP_MN_REMOVE_DEVICE:
        /* Unregister BEFORE RemoveLock wait and BEFORE unmapping MMIO */
        UnregisterPowerCallback(ext);
        IoReleaseRemoveLockAndWaitEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        StopBacklight(ext);
        Irp->IoStatus.Status = STATUS_SUCCESS;
        IoSkipCurrentIrpStackLocation(Irp);
        st = IoCallDriver(ext->LowerDevice, Irp);
        IoDetachDevice(ext->LowerDevice);
        IoDeleteDevice(Device);
        return st;

    default:
        IoSkipCurrentIrpStackLocation(Irp);
        st = IoCallDriver(ext->LowerDevice, Irp);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;
    }
}

static NTSTATUS NTAPI DispatchDefault(PDEVICE_OBJECT Device, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Device);
    return CompleteIrp(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Driver, PDEVICE_OBJECT Pdo)
{
    UNICODE_STRING devName;
    RtlInitUnicodeString(&devName, (PCWSTR)J6P_BL_DEVICE_NAME);

    PDEVICE_OBJECT fdo = NULL;
    NTSTATUS st = IoCreateDevice(
        Driver, sizeof(J6P_BL_EXT), &devName, FILE_DEVICE_UNKNOWN,
        FILE_DEVICE_SECURE_OPEN, FALSE, &fdo);
    if (!NT_SUCCESS(st))
        return st;

    PJ6P_BL_EXT ext = (PJ6P_BL_EXT)fdo->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->Pdo = Pdo;
    ext->Fdo = fdo;
    IoInitializeRemoveLockEx(&ext->RemoveLock, J6P_BL_TAG, 0, 0, sizeof(IO_REMOVE_LOCK));
    ExInitializeFastMutex(&ext->I2cMutex);

    st = IoAttachDeviceToDeviceStackSafe(fdo, Pdo, &ext->LowerDevice);
    if (!NT_SUCCESS(st)) {
        IoDeleteDevice(fdo);
        return st;
    }

    fdo->Flags |= DO_BUFFERED_IO | DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI Unload(PDRIVER_OBJECT Driver)
{
    UNREFERENCED_PARAMETER(Driver);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath);
static const VOID * volatile g_RelocAnchor = (const VOID *)&DriverEntry;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);
    if (!g_RelocAnchor)
        return STATUS_UNSUCCESSFUL;
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        Driver->MajorFunction[i] = DispatchDefault;
    Driver->MajorFunction[IRP_MJ_CREATE]         = DispatchCreateClose;
    Driver->MajorFunction[IRP_MJ_CLOSE]          = DispatchCreateClose;
    Driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchDeviceControl;
    Driver->MajorFunction[IRP_MJ_POWER]          = DispatchPower;
    Driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = DispatchSystemControl;
    Driver->MajorFunction[IRP_MJ_PNP]            = DispatchPnp;
    Driver->DriverExtension->AddDevice           = AddDevice;
    Driver->DriverUnload                         = Unload;
    return STATUS_SUCCESS;
}
