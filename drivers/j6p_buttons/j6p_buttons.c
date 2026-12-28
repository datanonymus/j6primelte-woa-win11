/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Standalone Windows 11 ARM64 WDM HID Minidriver for Galaxy J6+ (SM-J610F / j6primelte)
 * Physical Buttons (ACPI\SAMK0001):
 *   - Volume Up:   TLMM GPIO 127 (0x0107F000 + 0x04), active-low
 *   - Power:       PM8937 PON INT_RT_STS (0x810) BIT0 via SPMI Observer (PPID 0x008)
 *   - Volume Down: PM8937 PON INT_RT_STS (0x810) BIT1 via SPMI Observer (PPID 0x008)
 * No Home key on Galaxy J6+.
 */
#include "../common/arm64_wdm_compat.h"

#define TLMM_VOL_UP_PHYS       0x0107F000ULL
#define TLMM_VOL_UP_SPAN       0x00001000U
#define SPMI_CORE_PHYS         0x0200F000ULL
#define SPMI_CORE_SPAN         0x00002000U
#define SPMI_OBSRVR_PHYS       0x02C00000ULL
#define SPMI_OBSRVR_SPAN       0x00800000U

#define SPMI_CHNL_TABLE_OFF    0x800U
#define SPMI_MAX_CHANNELS      256U
#define SPMI_CHNL_STRIDE       0x8000U
#define SPMI_REG_CMD           0x00U
#define SPMI_REG_STATUS        0x08U
#define SPMI_REG_RDATA0        0x18U
#define SPMI_CMD_EXT_READL     0x01U
#define PM8937_PON_PPID        0x008U
#define PM8937_PON_INT_RT_STS  0x10U

#define VOLUME_REPORT          1U
#define POWER_REPORT           2U
#define VOLUME_REPORT_SIZE     2U
#define POWER_REPORT_SIZE      9U
#define MAX_REPORT_SIZE        9U
#define HID_KEY_F24            0x73U

#define PWR_PULSE_IDLE         0U
#define PWR_PULSE_SEND_DOWN    1U
#define PWR_PULSE_SEND_UP      2U

#define BTN_VOL_UP             0x01U
#define BTN_VOL_DOWN           0x02U
#define BTN_POWER              0x04U

typedef struct _J6P_KEYS_EXT {
    PDEVICE_OBJECT LowerDevice;
    PUCHAR         VolUpBase;
    PUCHAR         SpmiCoreBase;
    PUCHAR         SpmiObsBase;
    PUCHAR         FbDiag;
    LONG           PonChannel;
    IO_CSQ         ReadQueue;
    LIST_ENTRY     Reads;
    KSPIN_LOCK     Lock;
    KEVENT         StopEvent;
    HANDLE         Thread;
    BOOLEAN        Started;
    volatile LONG  SeenSystemShutdown;
} J6P_KEYS_EXT, *PJ6P_KEYS_EXT;

static const UCHAR ReportDescriptor[] = {
    /* Consumer Control: Volume Increment (0xE9) & Volume Decrement (0xEA) */
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, VOLUME_REPORT,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02,
    0x09, 0xE9, 0x09, 0xEA, 0x81, 0x02,
    0x95, 0x06, 0x81, 0x03, 0xC0,
    /* Minimal Keyboard TLC (no LED Output report) for reliable Win11 S0 display wake:
     * fires a one-shot F24 (0x73) tap (9-byte report: [ReportId=2, Mod, Res, Key0..Key5]). */
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, POWER_REPORT,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x03,
    0x95, 0x06, 0x75, 0x08,
    0x15, 0x00, 0x25, 0x73,
    0x05, 0x07, 0x19, 0x00, 0x29, 0x73, 0x81, 0x00,
    0xC0
};

static const J6P_HID_DESCRIPTOR HidDescriptor = {
    sizeof(J6P_HID_DESCRIPTOR), HID_HID_DESCRIPTOR_TYPE, 0x0111, 0, 1,
    { { HID_REPORT_DESCRIPTOR_TYPE, sizeof(ReportDescriptor) } }
};

static NTSTATUS CompleteIrp(PIRP Irp, NTSTATUS Status, ULONG_PTR Bytes)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Bytes;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static PJ6P_KEYS_EXT QueueExt(PIO_CSQ Csq)
{
    return CONTAINING_RECORD(Csq, J6P_KEYS_EXT, ReadQueue);
}

static NTSTATUS NTAPI InsertRead(PIO_CSQ Csq, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    PJ6P_KEYS_EXT ext = QueueExt(Csq);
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

static LONG FindPonChannel(PUCHAR SpmiCore)
{
    for (ULONG ch = 0; ch < SPMI_MAX_CHANNELS; ++ch) {
        ULONG val = J6pReadReg32((volatile ULONG *)(SpmiCore + SPMI_CHNL_TABLE_OFF + ch * 4U));
        if (((val >> 8) & 0xFFFU) == PM8937_PON_PPID)
            return (LONG)ch;
    }
    return -1;
}

static UCHAR ReadPonRtSts(PJ6P_KEYS_EXT Ext)
{
    if (!Ext->SpmiObsBase || Ext->PonChannel < 0)
        return 0;

    PUCHAR chBase = Ext->SpmiObsBase + (ULONG)Ext->PonChannel * SPMI_CHNL_STRIDE;
    ULONG cmd = (SPMI_CMD_EXT_READL << 27) | (PM8937_PON_INT_RT_STS << 4);
    J6pWriteReg32((volatile ULONG *)(chBase + SPMI_REG_CMD), cmd);

    for (ULONG retry = 0; retry < 1000; ++retry) {
        ULONG status = J6pReadReg32((volatile ULONG *)(chBase + SPMI_REG_STATUS));
        if (status & 1U) {
            if (status & 0x0EU)
                return 0;
            return (UCHAR)(J6pReadReg32((volatile ULONG *)(chBase + SPMI_REG_RDATA0)) & 0xFFU);
        }
        KeStallExecutionProcessor(1);
    }
    return 0;
}

static BOOLEAN ReportKey(PJ6P_KEYS_EXT Ext, UCHAR ReportId, UCHAR Value)
{
    PIRP irp = IoCsqRemoveNextIrp(&Ext->ReadQueue, NULL);
    if (!irp || !irp->UserBuffer)
        return FALSE;
    PUCHAR buf = (PUCHAR)irp->UserBuffer;
    if (ReportId == POWER_REPORT) {
        RtlZeroMemory(buf, POWER_REPORT_SIZE);
        buf[0] = POWER_REPORT;
        buf[3] = Value;
        CompleteIrp(irp, STATUS_SUCCESS, POWER_REPORT_SIZE);
    } else {
        buf[0] = ReportId;
        buf[1] = Value;
        CompleteIrp(irp, STATUS_SUCCESS, VOLUME_REPORT_SIZE);
    }
    return TRUE;
}

static VOID NTAPI PollKeys(PVOID Context)
{
    PJ6P_KEYS_EXT ext = (PJ6P_KEYS_EXT)Context;
    LARGE_INTEGER delay;
    delay.QuadPart = -100000LL; /* 10 ms */
    UCHAR prev = 0, stable = 0, reported = 0;
    UCHAR pwrPulse = PWR_PULSE_IDLE;
    BOOLEAN armed = FALSE;

    while (KeWaitForSingleObject(&ext->StopEvent, Executive, KernelMode,
                                 FALSE, &delay) == STATUS_TIMEOUT) {
        UCHAR state = 0;
        if (ext->VolUpBase) {
            ULONG io = J6pReadReg32((volatile ULONG *)(ext->VolUpBase + 4U));
            if ((io & 1U) == 0U)
                state |= BTN_VOL_UP;
        }
        UCHAR pon = ReadPonRtSts(ext);
        if (pon & 0x01U) state |= BTN_POWER;
        if (pon & 0x02U) state |= BTN_VOL_DOWN;

        if (!armed) {
            armed = (state == 0);
            continue;
        }
        UCHAR oldStable = stable;
        if (state == prev)
            stable = state;
        prev = state;

        UCHAR pressed = stable & ~oldStable;
        if (pressed & BTN_POWER) {
            /* Request display wake + user activity once per physical press,
             * even if no HID read IRP is pending. Never repeat on hold. */
            PoSetSystemState(ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED | ES_USER_PRESENT);
            if (pwrPulse == PWR_PULSE_IDLE)
                pwrPulse = PWR_PULSE_SEND_DOWN;
        }

        /* One-shot F24 pulse: deliver down (0x73) then release (0x00) on the
         * next read regardless of how long Power is held. */
        if (pwrPulse == PWR_PULSE_SEND_DOWN) {
            if (ReportKey(ext, POWER_REPORT, HID_KEY_F24))
                pwrPulse = PWR_PULSE_SEND_UP;
        } else if (pwrPulse == PWR_PULSE_SEND_UP) {
            if (ReportKey(ext, POWER_REPORT, 0U))
                pwrPulse = PWR_PULSE_IDLE;
        }

        UCHAR changed = stable ^ reported;
        UCHAR volMask = BTN_VOL_UP | BTN_VOL_DOWN;
        if ((changed & volMask) && ReportKey(ext, VOLUME_REPORT, stable & volMask))
            reported = (reported & ~volMask) | (stable & volMask);
    }

    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS NTAPI HidRequest(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PJ6P_KEYS_EXT ext = hid->MiniDeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    ULONG len = sp->Parameters.DeviceIoControl.OutputBufferLength;
    const VOID *data = NULL;
    ULONG size = 0;

    switch (sp->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
        data = &HidDescriptor;
        size = sizeof(HidDescriptor);
        break;
    case IOCTL_HID_GET_REPORT_DESCRIPTOR:
        data = ReportDescriptor;
        size = sizeof(ReportDescriptor);
        break;
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        static const J6P_HID_DEVICE_ATTRIBUTES attrs = {
            sizeof(J6P_HID_DEVICE_ATTRIBUTES), 0x04E8, 0x6101, 0x0100, {0}
        };
        data = &attrs;
        size = sizeof(attrs);
        break;
    }
    case IOCTL_HID_READ_REPORT: {
        if (!Irp->UserBuffer || len < MAX_REPORT_SIZE)
            return CompleteIrp(Irp, STATUS_BUFFER_TOO_SMALL, 0);
        NTSTATUS st = IoCsqInsertIrpEx(&ext->ReadQueue, Irp, NULL, NULL);
        return NT_SUCCESS(st) ? STATUS_PENDING : CompleteIrp(Irp, st, 0);
    }
    case IOCTL_HID_WRITE_REPORT:
    case IOCTL_HID_SET_OUTPUT_REPORT:
    case IOCTL_HID_ACTIVATE_DEVICE:
    case IOCTL_HID_DEACTIVATE_DEVICE:
        return CompleteIrp(Irp, STATUS_SUCCESS, 0);
    case IOCTL_HID_GET_FEATURE:
    case IOCTL_HID_SET_FEATURE:
    case IOCTL_HID_GET_INPUT_REPORT:
    case IOCTL_HID_GET_STRING:
    default:
        return CompleteIrp(Irp, STATUS_NOT_SUPPORTED, 0);
    }

    if (!Irp->UserBuffer || len < size)
        return CompleteIrp(Irp, STATUS_BUFFER_TOO_SMALL, 0);
    RtlCopyMemory(Irp->UserBuffer, data, size);
    return CompleteIrp(Irp, STATUS_SUCCESS, size);
}

static VOID StopKeys(PJ6P_KEYS_EXT Ext)
{
    KIRQL irql;
    KeAcquireSpinLock(&Ext->Lock, &irql);
    Ext->Started = FALSE;
    KeReleaseSpinLock(&Ext->Lock, irql);

    if (Ext->Thread) {
        KeSetEvent(&Ext->StopEvent, IO_NO_INCREMENT, FALSE);
        ZwWaitForSingleObject(Ext->Thread, FALSE, NULL);
        ZwClose(Ext->Thread);
        Ext->Thread = NULL;
    }
    PIRP irp;
    while ((irp = IoCsqRemoveNextIrp(&Ext->ReadQueue, NULL)) != NULL)
        CompleteIrp(irp, STATUS_DEVICE_NOT_READY, 0);

    if (Ext->VolUpBase)    { MmUnmapIoSpace(Ext->VolUpBase, TLMM_VOL_UP_SPAN); Ext->VolUpBase = NULL; }
    if (Ext->SpmiCoreBase) { MmUnmapIoSpace(Ext->SpmiCoreBase, SPMI_CORE_SPAN); Ext->SpmiCoreBase = NULL; }
    if (Ext->SpmiObsBase)  { MmUnmapIoSpace(Ext->SpmiObsBase, SPMI_OBSRVR_SPAN); Ext->SpmiObsBase = NULL; }
    if (Ext->FbDiag)       { MmUnmapIoSpace(Ext->FbDiag, J6P_FB_DIAG_SPAN); Ext->FbDiag = NULL; }
}

static NTSTATUS StartKeys(PJ6P_KEYS_EXT Ext)
{
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = TLMM_VOL_UP_PHYS;
    Ext->VolUpBase = MmMapIoSpace(pa, TLMM_VOL_UP_SPAN, MmNonCached);
    pa.QuadPart = SPMI_CORE_PHYS;
    Ext->SpmiCoreBase = MmMapIoSpace(pa, SPMI_CORE_SPAN, MmNonCached);
    pa.QuadPart = SPMI_OBSRVR_PHYS;
    Ext->SpmiObsBase = MmMapIoSpace(pa, SPMI_OBSRVR_SPAN, MmNonCached);
#ifdef J6P_SHUTDOWN_DIAG_BARS
    if (!Ext->FbDiag) {
        PHYSICAL_ADDRESS fbAddr;
        fbAddr.QuadPart = J6P_FB_DIAG_PHYS;
        Ext->FbDiag = MmMapIoSpace(fbAddr, J6P_FB_DIAG_SPAN, MmNonCached);
    }
#endif

    if (!Ext->VolUpBase || !Ext->SpmiCoreBase || !Ext->SpmiObsBase) {
        StopKeys(Ext);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Ext->PonChannel = FindPonChannel(Ext->SpmiCoreBase);

    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    KeClearEvent(&Ext->StopEvent);
    NTSTATUS status = PsCreateSystemThread(&Ext->Thread, SYNCHRONIZE, &oa,
                                           NULL, NULL, PollKeys, Ext);
    if (!NT_SUCCESS(status)) {
        StopKeys(Ext);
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
    PJ6P_KEYS_EXT ext = hid->MiniDeviceExtension;
    UCHAR minor = IoGetCurrentIrpStackLocation(Irp)->MinorFunction;

    if (minor == IRP_MN_START_DEVICE) {
        if (!IoForwardIrpSynchronously(ext->LowerDevice, Irp))
            return CompleteIrp(Irp, STATUS_UNSUCCESSFUL, 0);
        NTSTATUS st = Irp->IoStatus.Status;
        if (NT_SUCCESS(st))
            st = StartKeys(ext);
        return CompleteIrp(Irp, st, 0);
    }
    if (minor == IRP_MN_STOP_DEVICE ||
        minor == IRP_MN_SURPRISE_REMOVAL ||
        minor == IRP_MN_REMOVE_DEVICE)
        StopKeys(ext);

    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ext->LowerDevice, Irp);
}

static NTSTATUS NTAPI ButtonsPostS5D3Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PJ6P_KEYS_EXT ext = (PJ6P_KEYS_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* GOLD row 16..31 quad 3: j6p_buttons post-S5 D3 genuinely completed */
    J6pDrawDiagBarRow(ext->FbDiag, 16U, 3U, 0x00FFD700U);
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI DispatchPower(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PJ6P_KEYS_EXT ext = hid->MiniDeviceExtension;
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
            J6pDrawDiagBar(ext->FbDiag, 3U, 0x00FF8000U); /* ORANGE: j6p_buttons shutdown */
            KIRQL irql;
            KeAcquireSpinLock(&ext->Lock, &irql);
            ext->Started = FALSE;
            KeReleaseSpinLock(&ext->Lock, irql);
            KeSetEvent(&ext->StopEvent, IO_NO_INCREMENT, FALSE);
            PIRP readIrp;
            while ((readIrp = IoCsqRemoveNextIrp(&ext->ReadQueue, NULL)) != NULL)
                CompleteIrp(readIrp, STATUS_DEVICE_NOT_READY, 0);
            HANDLE th = ext->Thread;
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
        IoSetCompletionRoutine(Irp, ButtonsPostS5D3Completion, ext, TRUE, TRUE, TRUE);
        return PoCallDriver(hid->NextDeviceObject, Irp);
    }
    IoSkipCurrentIrpStackLocation(Irp);
    NTSTATUS st = PoCallDriver(hid->NextDeviceObject, Irp);
    if (systemShutdown)
        J6pDrawDiagBarRow(ext->FbDiag, 48U, 1U, 0x00FFFF00U); /* YELLOW: j6p_buttons exited S5 */
    return st;
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Driver, PDEVICE_OBJECT Device)
{
    UNREFERENCED_PARAMETER(Driver);
    PJ6P_HID_DEVICE_EXTENSION hid = Device->DeviceExtension;
    PJ6P_KEYS_EXT ext = hid->MiniDeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->LowerDevice = hid->NextDeviceObject;
    InitializeListHead(&ext->Reads);
    KeInitializeSpinLock(&ext->Lock);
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
    Driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = HidRequest;
    Driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = HidRequest;
    Driver->MajorFunction[IRP_MJ_PNP] = DispatchPnp;
    Driver->MajorFunction[IRP_MJ_POWER] = DispatchPower;
    Driver->DriverExtension->AddDevice = AddDevice;
    Driver->DriverUnload = Unload;
    reg.Revision = HID_REVISION;
    reg.DriverObject = Driver;
    reg.RegistryPath = RegistryPath;
    reg.DeviceExtensionSize = sizeof(J6P_KEYS_EXT);
    return HidRegisterMinidriver(&reg);
}
