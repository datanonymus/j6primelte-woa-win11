/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Standalone Windows 11 ARM64 WDM HID Touchscreen Minidriver for
 * Samsung sec_ts (S6D7AT01A01, ACPI\SECS0048) on Galaxy J6+ (SM-J610F / j6primelte).
 *
 * Protocol verified directly against J6+ recovery.img ARM64 kernel:
 *   - I2C2 addr: 0x48 (7-bit) via TLMM bit-bang on GPIO 6 (SDA) & GPIO 7 (SCL)
 *   - Interrupt: GPIO 65 (active-low, idle high)
 *   - Panel:     720 x 1480 (0..719, 0..1479)
 *   - Opcodes:   0x10 SENSE_ON, 0x52 DEVICE_ID(3), 0x55 BOOT_STATUS(1),
 *                0x60 READ_ONE_EVENT(8), 0x61 READ_ALL_EVENT(N*8), 0x62 CLEAR_EVENT_STACK
 *
 * Note: Explicitly saves GPIO 6/7/65 configs and forces func=0 open-drain bit-bang
 * because UEFI leaves GPIO 6/7 in cfg=0x1 (blsp_i2c2). Restores on stop/remove.
 */
#include "../common/arm64_wdm_compat.h"

#undef READ_REGISTER_ULONG
#undef WRITE_REGISTER_ULONG
#define READ_REGISTER_ULONG(r)     J6pReadReg32((volatile ULONG *)(r))
#define WRITE_REGISTER_ULONG(r, v) J6pWriteReg32((volatile ULONG *)(r), (v))

#define TLMM_PHYS_BASE            0x01000000ULL
#define TLMM_SPAN                 0x0005C000U
#define GPIO_CFG(b, p)            ((PULONG)((PUCHAR)(b) + ((ULONG)(p) * 0x1000U)))
#define GPIO_IN_OUT(b, p)         ((PULONG)((PUCHAR)(b) + ((ULONG)(p) * 0x1000U) + 4U))
#define GPIO_INTR_CFG(b, p)       ((PULONG)((PUCHAR)(b) + ((ULONG)(p) * 0x1000U) + 8U))
#define GPIO_INTR_STATUS(b, p)    ((PULONG)((PUCHAR)(b) + ((ULONG)(p) * 0x1000U) + 12U))
#define GPIO_INTR_ENABLE          1U
#define GPIO_INTR_RAW             (1U << 4)
#define GPIO_INTR_FALLING         ((2U << 2) | (1U << 1))

#define GPIO_I2C_SDA              6U
#define GPIO_I2C_SCL              7U
#define GPIO_TOUCH_INT            65U

#define SEC_TS_I2C_ADDR           0x48U
#define SEC_TS_CMD_SENSE_ON       0x10U
#define SEC_TS_READ_DEVICE_ID     0x52U
#define SEC_TS_READ_BOOT_STATUS   0x55U
#define SEC_TS_READ_ONE_EVENT     0x60U
#define SEC_TS_READ_ALL_EVENT     0x61U
#define SEC_TS_CMD_CLEAR_EVENTS   0x62U
#define SEC_TS_EVENT_SIZE         8U
#define SEC_TS_MAX_LEFT_EVENTS    31U

#define SEC_TS_EID_COORDINATE     0U
#define SEC_TS_ACTION_PRESS       1U
#define SEC_TS_ACTION_MOVE        2U
#define SEC_TS_ACTION_RELEASE     3U

#define TOUCH_REPORT_ID           1U
#define TOUCH_CAPS_ID             2U
#define TOUCH_CERT_ID             0x44U
#define TOUCH_CONTACTS            10U
#define TOUCH_MAX_X               719U
#define TOUCH_MAX_Y               1479U
#define TOUCH_REPORT_SIZE         (1U + TOUCH_CONTACTS * 6U + 3U)
#define TOUCH_QUEUE_SIZE          8U

typedef struct {
    USHORT X;
    USHORT Y;
} TOUCH_POSITION;

typedef struct _SEC_TS_EXT {
    PDEVICE_OBJECT  LowerDevice;
    PUCHAR          TlmmBase;
    PUCHAR          FbDiag;
    KSPIN_LOCK      Lock;
    KMUTEX          HardwareLock;
    IO_CSQ          ReadQueue;
    LIST_ENTRY      Reads;
    HANDLE          PollThread;
    KEVENT          StopEvent;
    BOOLEAN         Started;
    BOOLEAN         PnpStarted;
    volatile LONG   SeenSystemShutdown;
    ULONG           SavedCfg[3];
    ULONG           SavedVal[3];
    ULONG           SavedIntrCfg;
    USHORT          ActiveContacts;
    TOUCH_POSITION  Positions[TOUCH_CONTACTS];
    UCHAR           Reports[TOUCH_QUEUE_SIZE][TOUCH_REPORT_SIZE];
    ULONG           ReportHead;
    ULONG           ReportCount;
} SEC_TS_EXT, *PSEC_TS_EXT;

#define FINGER_COLLECTION \
    0x09, 0x22, \
    0xA1, 0x02, \
    0x09, 0x42, \
    0x15, 0x00, \
    0x25, 0x01, \
    0x75, 0x01, \
    0x95, 0x01, \
    0x81, 0x02, \
    0x95, 0x07, \
    0x81, 0x03, \
    0x09, 0x51, \
    0x75, 0x08, \
    0x95, 0x01, \
    0x25, TOUCH_CONTACTS - 1, \
    0x81, 0x02, \
    0xA4, \
    0x05, 0x01, \
    0x75, 0x10, \
    0x95, 0x01, \
    0x35, 0x00, \
    0x55, 0x0E, \
    0x65, 0x11, \
    0x09, 0x30, \
    0x26, (UCHAR)(TOUCH_MAX_X & 0xFF), (UCHAR)(TOUCH_MAX_X >> 8), \
    0x46, 0xA8, 0x02, \
    0x81, 0x02, \
    0x09, 0x31, \
    0x26, (UCHAR)(TOUCH_MAX_Y & 0xFF), (UCHAR)(TOUCH_MAX_Y >> 8), \
    0x46, 0x76, 0x05, \
    0x81, 0x02, \
    0xB4, \
    0xC0

static const UCHAR g_ReportDescriptor[] = {
    0x05, 0x0D,       /* Digitizers */
    0x09, 0x04,       /* Touch Screen */
    0xA1, 0x01,       /* Application */
    0x85, TOUCH_REPORT_ID,
    FINGER_COLLECTION, FINGER_COLLECTION, FINGER_COLLECTION, FINGER_COLLECTION,
    FINGER_COLLECTION, FINGER_COLLECTION, FINGER_COLLECTION, FINGER_COLLECTION,
    FINGER_COLLECTION, FINGER_COLLECTION,
    0x09, 0x56,       /* Scan Time, 100 us units */
    0x75, 0x10,
    0x95, 0x01,
    0x27, 0xFF, 0xFF, 0x00, 0x00,
    0x35, 0x00,
    0x47, 0xFF, 0xFF, 0x00, 0x00,
    0x55, 0x0C,
    0x66, 0x01, 0x10,
    0x81, 0x02,
    0x55, 0x00,
    0x65, 0x00,
    0x45, 0x00,
    0x25, TOUCH_CONTACTS,
    0x75, 0x08,
    0x09, 0x54,       /* Contact Count */
    0x81, 0x02,
    0x85, TOUCH_CAPS_ID,
    0x09, 0x55,       /* Contact Count Maximum */
    0xB1, 0x02,
    0x85, TOUCH_CERT_ID,
    0x06, 0x00, 0xFF, /* Vendor-defined THQA blob */
    0x09, 0xC5,
    0x26, 0xFF, 0x00,
    0x96, 0x00, 0x01,
    0xB1, 0x02,
    0xC0
};

/* Microsoft sample THQA blob for test/non-production touch controllers */
static const UCHAR TouchCertificationSample[256] = {
    0xfc, 0x28, 0xfe, 0x84, 0x40, 0xcb, 0x9a, 0x87, 0x0d, 0xbe, 0x57, 0x3c, 0xb6, 0x70, 0x09, 0x88,
    0x07, 0x97, 0x2d, 0x2b, 0xe3, 0x38, 0x34, 0xb6, 0x6c, 0xed, 0xb0, 0xf7, 0xe5, 0x9c, 0xf6, 0xc2,
    0x2e, 0x84, 0x1b, 0xe8, 0xb4, 0x51, 0x78, 0x43, 0x1f, 0x28, 0x4b, 0x7c, 0x2d, 0x53, 0xaf, 0xfc,
    0x47, 0x70, 0x1b, 0x59, 0x6f, 0x74, 0x43, 0xc4, 0xf3, 0x47, 0x18, 0x53, 0x1a, 0xa2, 0xa1, 0x71,
    0xc7, 0x95, 0x0e, 0x31, 0x55, 0x21, 0xd3, 0xb5, 0x1e, 0xe9, 0x0c, 0xba, 0xec, 0xb8, 0x89, 0x19,
    0x3e, 0xb3, 0xaf, 0x75, 0x81, 0x9d, 0x53, 0xb9, 0x41, 0x57, 0xf4, 0x6d, 0x39, 0x25, 0x29, 0x7c,
    0x87, 0xd9, 0xb4, 0x98, 0x45, 0x7d, 0xa7, 0x26, 0x9c, 0x65, 0x3b, 0x85, 0x68, 0x89, 0xd7, 0x3b,
    0xbd, 0xff, 0x14, 0x67, 0xf2, 0x2b, 0xf0, 0x2a, 0x41, 0x54, 0xf0, 0xfd, 0x2c, 0x66, 0x7c, 0xf8,
    0xc0, 0x8f, 0x33, 0x13, 0x03, 0xf1, 0xd3, 0xc1, 0x0b, 0x89, 0xd9, 0x1b, 0x62, 0xcd, 0x51, 0xb7,
    0x80, 0xb8, 0xaf, 0x3a, 0x10, 0xc1, 0x8a, 0x5b, 0xe8, 0x8a, 0x56, 0xf0, 0x8c, 0xaa, 0xfa, 0x35,
    0xe9, 0x42, 0xc4, 0xd8, 0x55, 0xc3, 0x38, 0xcc, 0x2b, 0x53, 0x5c, 0x69, 0x52, 0xd5, 0xc8, 0x73,
    0x02, 0x38, 0x7c, 0x73, 0xb6, 0x41, 0xe7, 0xff, 0x05, 0xd8, 0x2b, 0x79, 0x9a, 0xe2, 0x34, 0x60,
    0x8f, 0xa3, 0x32, 0x1f, 0x09, 0x78, 0x62, 0xbc, 0x80, 0xe3, 0x0f, 0xbd, 0x65, 0x20, 0x08, 0x13,
    0xc1, 0xe2, 0xee, 0x53, 0x2d, 0x86, 0x7e, 0xa7, 0x5a, 0xc5, 0xd3, 0x7d, 0x98, 0xbe, 0x31, 0x48,
    0x1f, 0xfb, 0xda, 0xaf, 0xa2, 0xa8, 0x6a, 0x89, 0xd6, 0xbf, 0xf2, 0xd3, 0x32, 0x2a, 0x9a, 0xe4,
    0xcf, 0x17, 0xb7, 0xb8, 0xf4, 0xe1, 0x33, 0x08, 0x24, 0x8b, 0xc4, 0x43, 0xa5, 0xe5, 0x24, 0xc2
};

static const J6P_HID_DESCRIPTOR g_HidDescriptor = {
    sizeof(J6P_HID_DESCRIPTOR),
    HID_HID_DESCRIPTOR_TYPE,
    0x0100,
    0x00,
    0x01,
    { { HID_REPORT_DESCRIPTOR_TYPE, sizeof(g_ReportDescriptor) } }
};

/* --- Open-drain TLMM bit-bang I2C on GPIO 6 (SDA) / GPIO 7 (SCL), func=0 --- */
static VOID I2cDelay(VOID) { KeStallExecutionProcessor(5); }

static VOID I2cSetLine(PUCHAR Tlmm, ULONG Pin, BOOLEAN High)
{
    if (High) {
        WRITE_REGISTER_ULONG(GPIO_CFG(Tlmm, Pin), 0x00000003U); /* func=0, input, pull-up */
    } else {
        WRITE_REGISTER_ULONG(GPIO_IN_OUT(Tlmm, Pin), 0U);
        WRITE_REGISTER_ULONG(GPIO_CFG(Tlmm, Pin), 0x00000200U); /* func=0, output enable */
    }
}

static BOOLEAN I2cReadPin(PUCHAR Tlmm, ULONG Pin)
{
    return (READ_REGISTER_ULONG(GPIO_IN_OUT(Tlmm, Pin)) & 1UL) != 0UL;
}

static BOOLEAN I2cRaiseClock(PUCHAR Tlmm)
{
    I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
    for (ULONG i = 0; i < 40; ++i) {
        I2cDelay();
        if (I2cReadPin(Tlmm, GPIO_I2C_SCL))
            return TRUE;
    }
    return FALSE;
}

static BOOLEAN I2cStart(PUCHAR Tlmm)
{
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
    if (!I2cRaiseClock(Tlmm))
        return FALSE;
    I2cSetLine(Tlmm, GPIO_I2C_SDA, FALSE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cDelay();
    return TRUE;
}

static VOID I2cStop(PUCHAR Tlmm)
{
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cSetLine(Tlmm, GPIO_I2C_SDA, FALSE);
    I2cDelay();
    I2cRaiseClock(Tlmm);
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
}

static BOOLEAN I2cWriteByte(PUCHAR Tlmm, UCHAR Byte)
{
    for (LONG bit = 7; bit >= 0; --bit) {
        I2cSetLine(Tlmm, GPIO_I2C_SDA, ((Byte >> bit) & 1U) != 0U);
        I2cDelay();
        if (!I2cRaiseClock(Tlmm))
            return FALSE;
        I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
        I2cDelay();
    }
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
    if (!I2cRaiseClock(Tlmm))
        return FALSE;
    BOOLEAN ack = !I2cReadPin(Tlmm, GPIO_I2C_SDA);
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cDelay();
    return ack;
}

static UCHAR I2cReadByte(PUCHAR Tlmm, BOOLEAN SendAck)
{
    UCHAR val = 0;
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    for (LONG bit = 7; bit >= 0; --bit) {
        I2cDelay();
        I2cRaiseClock(Tlmm);
        if (I2cReadPin(Tlmm, GPIO_I2C_SDA))
            val |= (UCHAR)(1U << bit);
        I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    }
    I2cSetLine(Tlmm, GPIO_I2C_SDA, !SendAck);
    I2cDelay();
    I2cRaiseClock(Tlmm);
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    return val;
}

static BOOLEAN SecTsWriteCmd(PUCHAR Tlmm, UCHAR Cmd)
{
    BOOLEAN ok = FALSE;
    if (!I2cStart(Tlmm))
        goto out;
    if (!I2cWriteByte(Tlmm, (UCHAR)(SEC_TS_I2C_ADDR << 1)))
        goto out;
    if (!I2cWriteByte(Tlmm, Cmd))
        goto out;
    ok = TRUE;
out:
    I2cStop(Tlmm);
    return ok;
}

static BOOLEAN SecTsReadReg(PUCHAR Tlmm, UCHAR Reg, PUCHAR Buf, ULONG Len)
{
    BOOLEAN ok = FALSE;
    if (!I2cStart(Tlmm))
        goto out;
    if (!I2cWriteByte(Tlmm, (UCHAR)(SEC_TS_I2C_ADDR << 1)))
        goto out;
    if (!I2cWriteByte(Tlmm, Reg))
        goto out;
    if (!I2cStart(Tlmm))
        goto out;
    if (!I2cWriteByte(Tlmm, (UCHAR)((SEC_TS_I2C_ADDR << 1) | 1U)))
        goto out;
    for (ULONG i = 0; i < Len; ++i)
        Buf[i] = I2cReadByte(Tlmm, i + 1 < Len);
    ok = TRUE;
out:
    I2cStop(Tlmm);
    return ok;
}

/* --- IRP CSQ helpers --- */
static NTSTATUS CompleteIrp(PIRP Irp, NTSTATUS Status, ULONG_PTR Info)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static PSEC_TS_EXT QueueExt(PIO_CSQ Csq)
{
    return CONTAINING_RECORD(Csq, SEC_TS_EXT, ReadQueue);
}

static NTSTATUS NTAPI InsertRead(PIO_CSQ Csq, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    PSEC_TS_EXT ext = QueueExt(Csq);
    if (!ext->Started)
        return STATUS_DEVICE_NOT_READY;
    InsertTailList(&ext->Reads, &Irp->Tail.Overlay.ListEntry);
    return STATUS_SUCCESS;
}

static VOID NTAPI RemoveRead(PIO_CSQ Csq, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Csq);
    RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
}

static PIRP NTAPI PeekRead(PIO_CSQ Csq, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    PLIST_ENTRY head = &QueueExt(Csq)->Reads;
    PLIST_ENTRY next = Irp ? Irp->Tail.Overlay.ListEntry.Flink : head->Flink;
    return (next == head) ? NULL : CONTAINING_RECORD(next, IRP, Tail.Overlay.ListEntry);
}

static VOID NTAPI LockReads(PIO_CSQ Csq, PKIRQL Irql)
{
    KeAcquireSpinLock(&QueueExt(Csq)->Lock, Irql);
}

static VOID NTAPI UnlockReads(PIO_CSQ Csq, KIRQL Irql)
{
    KeReleaseSpinLock(&QueueExt(Csq)->Lock, Irql);
}

static VOID NTAPI CancelRead(PIO_CSQ Csq, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Csq);
    CompleteIrp(Irp, STATUS_CANCELLED, 0);
}

static VOID BuildAndEmitReport(PSEC_TS_EXT Ext, USHORT ActiveMask)
{
    UCHAR report[TOUCH_REPORT_SIZE];
    RtlZeroMemory(report, sizeof(report));
    report[0] = TOUCH_REPORT_ID;

    UCHAR count = 0;
    for (ULONG slot = 0; slot < TOUCH_CONTACTS; ++slot) {
        if (ActiveMask & (1U << slot)) {
            ULONG off = 1U + count * 6U;
            report[off + 0] = 0x01U; /* Tip Switch = 1 */
            report[off + 1] = (UCHAR)slot;
            report[off + 2] = (UCHAR)(Ext->Positions[slot].X & 0xFFU);
            report[off + 3] = (UCHAR)(Ext->Positions[slot].X >> 8);
            report[off + 4] = (UCHAR)(Ext->Positions[slot].Y & 0xFFU);
            report[off + 5] = (UCHAR)(Ext->Positions[slot].Y >> 8);
            count++;
        }
    }

    USHORT scanTime = (USHORT)(KeQueryUnbiasedInterruptTime() / 1000ULL);
    report[1 + TOUCH_CONTACTS * 6 + 0] = (UCHAR)(scanTime & 0xFFU);
    report[1 + TOUCH_CONTACTS * 6 + 1] = (UCHAR)(scanTime >> 8);
    report[1 + TOUCH_CONTACTS * 6 + 2] = count;

    PIRP irp = IoCsqRemoveNextIrp(&Ext->ReadQueue, NULL);
    if (irp && irp->UserBuffer) {
        RtlCopyMemory(irp->UserBuffer, report, sizeof(report));
        CompleteIrp(irp, STATUS_SUCCESS, sizeof(report));
    } else {
        KIRQL irql;
        KeAcquireSpinLock(&Ext->Lock, &irql);
        if (Ext->ReportCount < TOUCH_QUEUE_SIZE) {
            ULONG tail = (Ext->ReportHead + Ext->ReportCount) % TOUCH_QUEUE_SIZE;
            RtlCopyMemory(Ext->Reports[tail], report, sizeof(report));
            Ext->ReportCount++;
        } else {
            /* Overwrite oldest queued report so latest state/releases stay fresh */
            RtlCopyMemory(Ext->Reports[Ext->ReportHead], report, sizeof(report));
            Ext->ReportHead = (Ext->ReportHead + 1U) % TOUCH_QUEUE_SIZE;
        }
        KeReleaseSpinLock(&Ext->Lock, irql);
    }
}

static BOOLEAN ProcessEvent(PSEC_TS_EXT Ext, const UCHAR Evt[SEC_TS_EVENT_SIZE])
{
    UCHAR eid = Evt[0] & 0x03U;
    if (eid != SEC_TS_EID_COORDINATE)
        return FALSE;

    UCHAR rawTid = (Evt[0] >> 2) & 0x0FU;
    if (rawTid == 0)
        return FALSE;
    ULONG slot = (ULONG)(rawTid - 1U);
    if (slot >= TOUCH_CONTACTS)
        return FALSE;

    UCHAR action = (Evt[0] >> 6) & 0x03U;
    USHORT x = (USHORT)(((ULONG)Evt[1] << 4) | ((Evt[3] >> 4) & 0x0FU));
    USHORT y = (USHORT)(((ULONG)Evt[2] << 4) | (Evt[3] & 0x0FU));
    if (x > TOUCH_MAX_X) x = TOUCH_MAX_X;
    if (y > TOUCH_MAX_Y) y = TOUCH_MAX_Y;

    if (action == SEC_TS_ACTION_PRESS || action == SEC_TS_ACTION_MOVE) {
        Ext->Positions[slot].X = x;
        Ext->Positions[slot].Y = y;
        Ext->ActiveContacts |= (USHORT)(1U << slot);
        return TRUE;
    } else if (action == SEC_TS_ACTION_RELEASE) {
        Ext->ActiveContacts &= (USHORT)~(1U << slot);
        return TRUE;
    }
    return FALSE;
}

static VOID NTAPI PollThreadProc(PVOID Context)
{
    PSEC_TS_EXT ext = (PSEC_TS_EXT)Context;
    LARGE_INTEGER interval;
    interval.QuadPart = -80000LL; /* 8 ms (~125 Hz) */
    UCHAR bulk[SEC_TS_MAX_LEFT_EVENTS * SEC_TS_EVENT_SIZE];

    while (KeWaitForSingleObject(&ext->StopEvent, Executive, KernelMode,
                                 FALSE, &interval) == STATUS_TIMEOUT) {
        if (!ext->TlmmBase)
            continue;

        ULONG intrSts = READ_REGISTER_ULONG(GPIO_INTR_STATUS(ext->TlmmBase, GPIO_TOUCH_INT));
        BOOLEAN intLow = !I2cReadPin(ext->TlmmBase, GPIO_TOUCH_INT);
        if (!intLow && !(intrSts & 1U))
            continue;
        if (intrSts & 1U)
            WRITE_REGISTER_ULONG(GPIO_INTR_STATUS(ext->TlmmBase, GPIO_TOUCH_INT), 0U);

        /* Drain pending events safely */
        for (ULONG pass = 0; pass < 4; ++pass) {
            UCHAR one[SEC_TS_EVENT_SIZE];
            RtlZeroMemory(one, sizeof(one));
            if (!SecTsReadReg(ext->TlmmBase, SEC_TS_READ_ONE_EVENT, one, SEC_TS_EVENT_SIZE))
                break;
            if (one[0] == 0)
                break;

            UCHAR left = one[7] & 0x3FU;
            if (left > SEC_TS_MAX_LEFT_EVENTS) {
                SecTsWriteCmd(ext->TlmmBase, SEC_TS_CMD_CLEAR_EVENTS);
                if (ext->ActiveContacts != 0) {
                    ext->ActiveContacts = 0;
                    BuildAndEmitReport(ext, 0);
                }
                break;
            }

            USHORT prevMask = ext->ActiveContacts;
            BOOLEAN dirty = ProcessEvent(ext, one);

            if (left > 0) {
                ULONG bytes = (ULONG)left * SEC_TS_EVENT_SIZE;
                if (SecTsReadReg(ext->TlmmBase, SEC_TS_READ_ALL_EVENT, bulk, bytes)) {
                    for (UCHAR i = 0; i < left; ++i) {
                        if (ProcessEvent(ext, &bulk[i * SEC_TS_EVENT_SIZE]))
                            dirty = TRUE;
                    }
                }
            }

            if (dirty || prevMask != ext->ActiveContacts)
                BuildAndEmitReport(ext, ext->ActiveContacts);

            if (I2cReadPin(ext->TlmmBase, GPIO_TOUCH_INT))
                break;
        }
    }

    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* --- HID / PnP / Power --- */
static NTSTATUS NTAPI DispatchInternalIoctl(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PSEC_TS_EXT ext = hid->MiniDeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status = STATUS_NOT_SUPPORTED;
    ULONG_PTR info = 0;

    switch (sp->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
        if (!Irp->UserBuffer || sp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(g_HidDescriptor)) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        RtlCopyMemory(Irp->UserBuffer, &g_HidDescriptor, sizeof(g_HidDescriptor));
        info = sizeof(g_HidDescriptor);
        status = STATUS_SUCCESS;
        break;

    case IOCTL_HID_GET_REPORT_DESCRIPTOR:
        if (!Irp->UserBuffer || sp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(g_ReportDescriptor)) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        RtlCopyMemory(Irp->UserBuffer, g_ReportDescriptor, sizeof(g_ReportDescriptor));
        info = sizeof(g_ReportDescriptor);
        status = STATUS_SUCCESS;
        break;

    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        static const J6P_HID_DEVICE_ATTRIBUTES attrs = {
            sizeof(J6P_HID_DEVICE_ATTRIBUTES), 0x04E8, 0x7A70, 0x0100, {0}
        };
        if (!Irp->UserBuffer || sp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(attrs)) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        RtlCopyMemory(Irp->UserBuffer, &attrs, sizeof(attrs));
        info = sizeof(attrs);
        status = STATUS_SUCCESS;
        break;
    }

    case IOCTL_HID_GET_FEATURE: {
        PJ6P_HID_XFER_PACKET pkt = (PJ6P_HID_XFER_PACKET)Irp->UserBuffer;
        if (!pkt || !pkt->reportBuffer) {
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        if (pkt->reportId == TOUCH_CAPS_ID && pkt->reportBufferLen >= 2) {
            pkt->reportBuffer[0] = TOUCH_CAPS_ID;
            pkt->reportBuffer[1] = TOUCH_CONTACTS;
            info = 2;
            status = STATUS_SUCCESS;
        } else if (pkt->reportId == TOUCH_CERT_ID &&
                   pkt->reportBufferLen >= sizeof(TouchCertificationSample) + 1) {
            pkt->reportBuffer[0] = TOUCH_CERT_ID;
            RtlCopyMemory(pkt->reportBuffer + 1, TouchCertificationSample, sizeof(TouchCertificationSample));
            info = sizeof(TouchCertificationSample) + 1;
            status = STATUS_SUCCESS;
        }
        break;
    }

    case IOCTL_HID_READ_REPORT: {
        if (!Irp->UserBuffer || sp->Parameters.DeviceIoControl.OutputBufferLength < TOUCH_REPORT_SIZE) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        UCHAR queuedReport[TOUCH_REPORT_SIZE];
        BOOLEAN haveQueued = FALSE;
        KIRQL irql;
        KeAcquireSpinLock(&ext->Lock, &irql);
        if (ext->ReportCount > 0) {
            RtlCopyMemory(queuedReport, ext->Reports[ext->ReportHead], TOUCH_REPORT_SIZE);
            ext->ReportHead = (ext->ReportHead + 1U) % TOUCH_QUEUE_SIZE;
            ext->ReportCount--;
            haveQueued = TRUE;
        }
        KeReleaseSpinLock(&ext->Lock, irql);
        if (haveQueued) {
            RtlCopyMemory(Irp->UserBuffer, queuedReport, TOUCH_REPORT_SIZE);
            info = TOUCH_REPORT_SIZE;
            status = STATUS_SUCCESS;
            break;
        }
        status = IoCsqInsertIrpEx(&ext->ReadQueue, Irp, NULL, NULL);
        if (NT_SUCCESS(status))
            return STATUS_PENDING;
        break;
    }

    case IOCTL_HID_ACTIVATE_DEVICE:
    case IOCTL_HID_DEACTIVATE_DEVICE:
        status = STATUS_SUCCESS;
        break;
    }

    return CompleteIrp(Irp, status, info);
}

static const ULONG kTouchPins[3] = { GPIO_I2C_SDA, GPIO_I2C_SCL, GPIO_TOUCH_INT };

static VOID I2cRecoverBus(PUCHAR Tlmm)
{
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
    for (ULONG i = 0; i < 9; ++i) {
        I2cRaiseClock(Tlmm);
        I2cDelay();
        I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
        I2cDelay();
    }
    I2cStop(Tlmm);
}

static VOID StopTouch(PSEC_TS_EXT Ext)
{
    KIRQL irql;
    KeAcquireSpinLock(&Ext->Lock, &irql);
    Ext->Started = FALSE;
    Ext->ReportHead = 0;
    Ext->ReportCount = 0;
    KeReleaseSpinLock(&Ext->Lock, irql);

    if (Ext->PollThread) {
        KeSetEvent(&Ext->StopEvent, IO_NO_INCREMENT, FALSE);
        ZwWaitForSingleObject(Ext->PollThread, FALSE, NULL);
        ZwClose(Ext->PollThread);
        Ext->PollThread = NULL;
    }

    PIRP irp;
    while ((irp = IoCsqRemoveNextIrp(&Ext->ReadQueue, NULL)) != NULL)
        CompleteIrp(irp, STATUS_DEVICE_NOT_READY, 0);

    if (Ext->TlmmBase) {
        WRITE_REGISTER_ULONG(GPIO_INTR_CFG(Ext->TlmmBase, GPIO_TOUCH_INT), Ext->SavedIntrCfg);
        for (ULONG i = 0; i < 3; ++i) {
            WRITE_REGISTER_ULONG(GPIO_IN_OUT(Ext->TlmmBase, kTouchPins[i]), Ext->SavedVal[i]);
            WRITE_REGISTER_ULONG(GPIO_CFG(Ext->TlmmBase, kTouchPins[i]), Ext->SavedCfg[i]);
        }
        MmUnmapIoSpace(Ext->TlmmBase, TLMM_SPAN);
        Ext->TlmmBase = NULL;
    }
    if (Ext->FbDiag) {
        MmUnmapIoSpace(Ext->FbDiag, J6P_FB_DIAG_SPAN);
        Ext->FbDiag = NULL;
    }
}

static NTSTATUS StartTouch(PSEC_TS_EXT Ext)
{
    PHYSICAL_ADDRESS addr;
    addr.QuadPart = TLMM_PHYS_BASE;
    PUCHAR tlmm = MmMapIoSpace(addr, TLMM_SPAN, MmNonCached);
    if (!tlmm)
        return STATUS_INSUFFICIENT_RESOURCES;

    Ext->TlmmBase = tlmm;
#ifdef J6P_SHUTDOWN_DIAG_BARS
    if (!Ext->FbDiag) {
        PHYSICAL_ADDRESS fbAddr;
        fbAddr.QuadPart = J6P_FB_DIAG_PHYS;
        Ext->FbDiag = MmMapIoSpace(fbAddr, J6P_FB_DIAG_SPAN, MmNonCached);
    }
#endif
    for (ULONG i = 0; i < 3; ++i) {
        Ext->SavedCfg[i] = READ_REGISTER_ULONG(GPIO_CFG(tlmm, kTouchPins[i]));
        Ext->SavedVal[i] = READ_REGISTER_ULONG(GPIO_IN_OUT(tlmm, kTouchPins[i]));
    }
    Ext->SavedIntrCfg = READ_REGISTER_ULONG(GPIO_INTR_CFG(tlmm, GPIO_TOUCH_INT));

    /* Force GPIO 6/7 to func=0 open-drain bit-bang I2C (overrides UEFI cfg=0x1) */
    WRITE_REGISTER_ULONG(GPIO_CFG(tlmm, GPIO_I2C_SDA), 0x00000003U);
    WRITE_REGISTER_ULONG(GPIO_CFG(tlmm, GPIO_I2C_SCL), 0x00000003U);
    WRITE_REGISTER_ULONG(GPIO_CFG(tlmm, GPIO_TOUCH_INT), 0x00000000U);
    WRITE_REGISTER_ULONG(GPIO_INTR_CFG(tlmm, GPIO_TOUCH_INT),
        (Ext->SavedIntrCfg & ~(GPIO_INTR_ENABLE | (7U << 1))) | GPIO_INTR_RAW | GPIO_INTR_FALLING);
    WRITE_REGISTER_ULONG(GPIO_INTR_STATUS(tlmm, GPIO_TOUCH_INT), 0U);

    LARGE_INTEGER delay;
    delay.QuadPart = -100000LL; /* 10 ms settle */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);

    UCHAR bootSts = 0;
    UCHAR devId[3] = {0, 0, 0};
    BOOLEAN probed = FALSE;
    for (ULONG attempt = 0; attempt < 3; ++attempt) {
        I2cRecoverBus(tlmm);
        if (SecTsReadReg(tlmm, SEC_TS_READ_BOOT_STATUS, &bootSts, 1)) {
            probed = TRUE;
            break;
        }
        delay.QuadPart = -100000LL; /* 10 ms between retries */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    if (!probed) {
        StopTouch(Ext);
        return STATUS_IO_DEVICE_ERROR;
    }
    SecTsReadReg(tlmm, SEC_TS_READ_DEVICE_ID, devId, sizeof(devId));
    SecTsWriteCmd(tlmm, SEC_TS_CMD_CLEAR_EVENTS);
    SecTsWriteCmd(tlmm, SEC_TS_CMD_SENSE_ON);

    DbgPrint("sec_ts_touch: BootSts=0x%02x DevId=%02x %02x %02x\n",
             bootSts, devId[0], devId[1], devId[2]);

    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    KeClearEvent(&Ext->StopEvent);
    Ext->ActiveContacts = 0;

    NTSTATUS status = PsCreateSystemThread(&Ext->PollThread, SYNCHRONIZE, &oa,
                                           NULL, NULL, PollThreadProc, Ext);
    if (!NT_SUCCESS(status)) {
        StopTouch(Ext);
        return status;
    }

    KIRQL irql;
    KeAcquireSpinLock(&Ext->Lock, &irql);
    Ext->Started = TRUE;
    KeReleaseSpinLock(&Ext->Lock, irql);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI DispatchPnp(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PSEC_TS_EXT ext = hid->MiniDeviceExtension;
    UCHAR minor = IoGetCurrentIrpStackLocation(Irp)->MinorFunction;

    if (minor == IRP_MN_START_DEVICE) {
        if (!IoForwardIrpSynchronously(ext->LowerDevice, Irp))
            return CompleteIrp(Irp, STATUS_UNSUCCESSFUL, 0);
        NTSTATUS status = Irp->IoStatus.Status;
        KeWaitForSingleObject(&ext->HardwareLock, Executive, KernelMode, FALSE, NULL);
        if (NT_SUCCESS(status))
            status = StartTouch(ext);
        ext->PnpStarted = NT_SUCCESS(status);
        KeReleaseMutex(&ext->HardwareLock, FALSE);
        return CompleteIrp(Irp, status, 0);
    }

    if (minor == IRP_MN_STOP_DEVICE ||
        minor == IRP_MN_SURPRISE_REMOVAL ||
        minor == IRP_MN_REMOVE_DEVICE) {
        KeWaitForSingleObject(&ext->HardwareLock, Executive, KernelMode, FALSE, NULL);
        ext->PnpStarted = FALSE;
        StopTouch(ext);
        KeReleaseMutex(&ext->HardwareLock, FALSE);
    }

    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ext->LowerDevice, Irp);
}

static NTSTATUS NTAPI TouchPostS5D3Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PSEC_TS_EXT ext = (PSEC_TS_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* MINT/TEAL row 16..31 quad 2: sec_ts_touch post-S5 D3 genuinely completed */
    J6pDrawDiagBarRow(ext->FbDiag, 16U, 2U, 0x0000FF80U);
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI DispatchPower(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PSEC_TS_EXT ext = hid->MiniDeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);

    BOOLEAN systemShutdown = FALSE;
    BOOLEAN isPostS5D3 = FALSE;
    if (sp->MinorFunction == IRP_MN_SET_POWER) {
        systemShutdown =
            (sp->Parameters.Power.Type == SystemPowerState &&
             sp->Parameters.Power.State.SystemState >= PowerSystemShutdown);
        isPostS5D3 =
            (sp->Parameters.Power.Type == DevicePowerState &&
             sp->Parameters.Power.State.DeviceState >= PowerDeviceD3 &&
             __atomic_load_n(&ext->SeenSystemShutdown, __ATOMIC_ACQUIRE));
        if (systemShutdown) {
            __atomic_store_n(&ext->SeenSystemShutdown, 1, __ATOMIC_RELEASE);
            J6pDrawDiagBar(ext->FbDiag, 2U, 0x00FF00FFU); /* MAGENTA: sec_ts_touch shutdown */
            KIRQL irql;
            KeAcquireSpinLock(&ext->Lock, &irql);
            ext->Started = FALSE;
            ext->ReportHead = 0;
            ext->ReportCount = 0;
            KeReleaseSpinLock(&ext->Lock, irql);
            KeSetEvent(&ext->StopEvent, IO_NO_INCREMENT, FALSE);
            PIRP readIrp;
            while ((readIrp = IoCsqRemoveNextIrp(&ext->ReadQueue, NULL)) != NULL)
                CompleteIrp(readIrp, STATUS_DEVICE_NOT_READY, 0);
            HANDLE th = ext->PollThread;
            if (th && KeGetCurrentIrql() == PASSIVE_LEVEL) {
                LARGE_INTEGER waitTimeout;
                waitTimeout.QuadPart = -2000000LL; /* 200 ms bounded wait */
                ZwWaitForSingleObject(th, FALSE, &waitTimeout);
            }
        }
    }

    PoStartNextPowerIrp(Irp);
    if (isPostS5D3) {
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, TouchPostS5D3Completion, ext, TRUE, TRUE, TRUE);
        return PoCallDriver(hid->NextDeviceObject, Irp);
    }
    IoSkipCurrentIrpStackLocation(Irp);
    NTSTATUS st = PoCallDriver(hid->NextDeviceObject, Irp);
    if (systemShutdown)
        J6pDrawDiagBarRow(ext->FbDiag, 48U, 0U, 0x0000FF00U); /* GREEN: sec_ts_touch exited S5 */
    return st;
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Driver, PDEVICE_OBJECT Device)
{
    UNREFERENCED_PARAMETER(Driver);
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PSEC_TS_EXT ext = hid->MiniDeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->LowerDevice = hid->NextDeviceObject;
    InitializeListHead(&ext->Reads);
    KeInitializeSpinLock(&ext->Lock);
    KeInitializeMutex(&ext->HardwareLock, 0);
    KeInitializeEvent(&ext->StopEvent, NotificationEvent, FALSE);
    return IoCsqInitializeEx(&ext->ReadQueue, InsertRead, RemoveRead, PeekRead,
                             LockReads, UnlockReads, CancelRead);
}

static VOID NTAPI Unload(PDRIVER_OBJECT Driver)
{
    UNREFERENCED_PARAMETER(Driver);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath);
static const VOID * volatile g_RelocAnchor = (const VOID *)&DriverEntry;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath)
{
    if (!g_RelocAnchor)
        return STATUS_UNSUCCESSFUL;
    J6P_HID_MINIDRIVER_REGISTRATION reg = {0};
    Driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DispatchInternalIoctl;
    Driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchInternalIoctl;
    Driver->MajorFunction[IRP_MJ_PNP] = DispatchPnp;
    Driver->MajorFunction[IRP_MJ_POWER] = DispatchPower;
    Driver->DriverExtension->AddDevice = AddDevice;
    Driver->DriverUnload = Unload;
    reg.Revision = HID_REVISION;
    reg.DriverObject = Driver;
    reg.RegistryPath = RegistryPath;
    reg.DeviceExtensionSize = sizeof(SEC_TS_EXT);
    return HidRegisterMinidriver(&reg);
}
