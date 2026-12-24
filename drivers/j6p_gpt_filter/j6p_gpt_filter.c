/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * Boot-Start (Start=0) DiskDrive UpperFilter for Windows 11 21H2 ARM64 on
 * Samsung Galaxy J6+ (SM-J610F / j6primelte).
 *
 * Placed strictly BEFORE partmgr in Class\{4d36e967-e325-11ce-bfc1-08002be10318}
 * UpperFilters. Caches & patches the full 33-sector Primary GPT (LBA 1..33) and
 * matching Backup GPT (bakLba-32..bakLba) in NonPagedPoolNx so stock:
 *   - p50 (cache,    8814592..9428991,  300 MiB) -> EFI System Partition (ESP)
 *   - p53 (userdata, 9674752..61071319 on 32 GB / ..122142679 on 64 GB)
 *                                                -> Microsoft Basic Data (WIN)
 *
 * Data reads/writes to p50 and p53 pass through 1:1 with zero LBA translation,
 * preserving full Pagefile and Minidump support. Writes overlapping Primary or
 * Backup GPT are rejected with STATUS_MEDIA_WRITE_PROTECTED.
 */
#include "../common/arm64_wdm_compat.h"

#define GPT_FILTER_TAG              0x4750364AU /* 'J6PG' */
#ifndef FILE_DEVICE_BUS_EXTENDER
#define FILE_DEVICE_BUS_EXTENDER    0x0000002AUL
#endif
#define J6P_MODE_DISK               1U /* Tier 3: disk.sys (FILE_DEVICE_DISK 0x07) */
#define J6P_MODE_SDSTOR             2U /* Tier 2: sdstor.sys (FILE_DEVICE_BUS_EXTENDER 0x2A) */
#define J6P_MODE_SDBUS              3U /* Tier 1: sdbus.sys (FILE_DEVICE_CONTROLLER 0x04) */
#define SECTOR_SIZE                 512ULL
#define GPT_REGION_SECTORS          33ULL
#define GPT_REGION_BYTES            (GPT_REGION_SECTORS * SECTOR_SIZE)
#define GPT_PRI_START_BYTE          (1ULL * SECTOR_SIZE)
#define GPT_PRI_END_BYTE            (34ULL * SECTOR_SIZE)
#define GPT_P50_START_LBA           8814592ULL
#define GPT_P50_END_LBA             9428991ULL
#define GPT_P53_START_LBA           9674752ULL
#define GPT_P53_MIN_END_LBA         (GPT_P53_START_LBA + 51363840ULL - 1ULL) /* 61038591ULL */

static const UCHAR kJ6pStockDiskGuid[16] = {
    0x32, 0x1B, 0x10, 0x98, 0xE2, 0xBB, 0xF2, 0x4B,
    0xA0, 0x6E, 0x2B, 0xB3, 0x3D, 0x00, 0x0C, 0x20
};
static const UCHAR kEspTypeGuid[16] = {
    0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
    0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B
};
static const UCHAR kWinTypeGuid[16] = {
    0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44,
    0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7
};

typedef struct _GPT_FILTER_EXT {
    PDEVICE_OBJECT LowerDevice;
    IO_REMOVE_LOCK RemoveLock;
    ULONG          FilterMode;
    volatile LONG  OverlayActive;
    volatile LONG  SeenSystemShutdown;
    ULONGLONG      BakStartByte;
    ULONGLONG      BakEndByte;
    PUCHAR         PatchedPrimary; /* NonPagedPoolNx, 33 * 512 bytes (LBA 1..33) */
    PUCHAR         PatchedBackup;  /* NonPagedPoolNx, 33 * 512 bytes (BakEnt..BakHdr) */
    PUCHAR         FbDiag;         /* NonCached mapping of 0xA9000000 rows 0..63 */
} GPT_FILTER_EXT, *PGPT_FILTER_EXT;

static PDEVICE_OBJECT g_LastChanceDev = NULL;
static PUCHAR         g_LastChanceFb  = NULL;

static inline PUCHAR GetDiagFb(PGPT_FILTER_EXT Ext)
{
    return (Ext && Ext->FbDiag) ? Ext->FbDiag : g_LastChanceFb;
}

static inline VOID J6pDrawDiagStrip(PUCHAR FbBase, ULONG RowStart, ULONG Height, ULONG Quad, ULONG Color)
{
#ifdef J6P_SHUTDOWN_DIAG_BARS
    if (!FbBase || Quad > 3U || Height == 0U || RowStart + Height > 64U)
        return;
    ULONG x0 = Quad * 180U;
    ULONG x1 = x0 + 180U;
    volatile ULONG *fb = (volatile ULONG *)FbBase;
    for (ULONG y = RowStart; y < RowStart + Height; ++y) {
        ULONG row = y * J6P_FB_DIAG_WIDTH;
        for (ULONG x = x0; x < x1; ++x)
            fb[row + x] = Color;
    }
    __asm__ volatile("dsb sy" ::: "memory");
#else
    (void)FbBase;
    (void)RowStart;
    (void)Height;
    (void)Quad;
    (void)Color;
#endif
}

static ULONG ReadLe32(const UCHAR *p)
{
    return (ULONG)p[0] | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | ((ULONG)p[3] << 24);
}

static ULONGLONG ReadLe64(const UCHAR *p)
{
    return (ULONGLONG)ReadLe32(p) | ((ULONGLONG)ReadLe32(p + 4) << 32);
}

static VOID WriteLe32(UCHAR *p, ULONG v)
{
    p[0] = (UCHAR)(v & 0xFFU);
    p[1] = (UCHAR)((v >> 8) & 0xFFU);
    p[2] = (UCHAR)((v >> 16) & 0xFFU);
    p[3] = (UCHAR)((v >> 24) & 0xFFU);
}

static VOID WriteLe64(UCHAR *p, ULONGLONG v)
{
    WriteLe32(p, (ULONG)(v & 0xFFFFFFFFULL));
    WriteLe32(p + 4, (ULONG)(v >> 32));
}

static ULONG Crc32(const UCHAR *Buf, SIZE_T Len)
{
    ULONG crc = 0xFFFFFFFFU;
    for (SIZE_T i = 0; i < Len; ++i) {
        crc ^= Buf[i];
        for (ULONG b = 0; b < 8; ++b)
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
    }
    return ~crc;
}

static VOID CopyOverlap(
    PUCHAR Dst, ULONGLONG ReadStart, ULONGLONG ReadEnd,
    const UCHAR *Src, ULONGLONG SrcStart, ULONGLONG SrcEnd)
{
    ULONGLONG ovStart = (ReadStart > SrcStart) ? ReadStart : SrcStart;
    ULONGLONG ovEnd   = (ReadEnd < SrcEnd) ? ReadEnd : SrcEnd;
    if (ovStart >= ovEnd)
        return;
    RtlCopyMemory(
        Dst + (SIZE_T)(ovStart - ReadStart),
        Src + (SIZE_T)(ovStart - SrcStart),
        (SIZE_T)(ovEnd - ovStart));
}

/* Safe at DISPATCH_LEVEL: uses NonPagedPoolNx caches + Direct I/O MDL only. */
static NTSTATUS NTAPI ReadCompletion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    if (NT_SUCCESS(Irp->IoStatus.Status) &&
        Irp->MdlAddress &&
        Irp->IoStatus.Information > 0 &&
        __atomic_load_n(&ext->OverlayActive, __ATOMIC_ACQUIRE)) {
        PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
        ULONGLONG readStart = (ULONGLONG)sp->Parameters.Read.ByteOffset.QuadPart;
        ULONGLONG readEnd   = readStart + (ULONGLONG)Irp->IoStatus.Information;

        PUCHAR sysBuf = (PUCHAR)MmGetSystemAddressForMdlSafe(
            Irp->MdlAddress, NormalPagePriority | MdlMappingNoExecute);
        if (sysBuf) {
            CopyOverlap(sysBuf, readStart, readEnd,
                        ext->PatchedPrimary, GPT_PRI_START_BYTE, GPT_PRI_END_BYTE);
            CopyOverlap(sysBuf, readStart, readEnd,
                        ext->PatchedBackup, ext->BakStartByte, ext->BakEndByte);
        }
    }

    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

/* Called at PASSIVE_LEVEL during IRP_MN_START_DEVICE. */
static VOID InitOverlayCache(PGPT_FILTER_EXT Ext)
{
    if (__atomic_load_n(&Ext->OverlayActive, __ATOMIC_ACQUIRE))
        return;

    PUCHAR priBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, (SIZE_T)GPT_REGION_BYTES, GPT_FILTER_TAG);
    PUCHAR bakBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, (SIZE_T)GPT_REGION_BYTES, GPT_FILTER_TAG);
    if (!priBuf || !bakBuf)
        goto fail;

    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER offset;
    offset.QuadPart = (LONGLONG)GPT_PRI_START_BYTE;
    RtlZeroMemory(&iosb, sizeof(iosb));
    KeInitializeEvent(&ev, NotificationEvent, FALSE);

    PIRP readIrp = IoBuildSynchronousFsdRequest(
        IRP_MJ_READ, Ext->LowerDevice, priBuf, (ULONG)GPT_REGION_BYTES, &offset, &ev, &iosb);
    if (!readIrp)
        goto fail;

    NTSTATUS st = IoCallDriver(Ext->LowerDevice, readIrp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
        st = iosb.Status;
    }
    if (!NT_SUCCESS(st) || iosb.Information != GPT_REGION_BYTES)
        goto fail;

    UCHAR *priHdr = priBuf;
    UCHAR *priEnt = priBuf + SECTOR_SIZE;
    if (memcmp(priHdr, "EFI PART", 8) != 0)
        goto fail;

    ULONG hdrSize           = ReadLe32(priHdr + 12);
    ULONGLONG bakLba        = ReadLe64(priHdr + 32);
    ULONGLONG lastUsableLba = ReadLe64(priHdr + 48);
    ULONG numEntries        = ReadLe32(priHdr + 80);
    ULONG entrySize         = ReadLe32(priHdr + 84);
    if (hdrSize != 92U || numEntries != 128U || entrySize != 128U || bakLba < 34ULL)
        goto fail;
    if (memcmp(priHdr + 56, kJ6pStockDiskGuid, 16) != 0)
        goto fail;

    ULONGLONG bakEntLba = bakLba - 32ULL;
    UCHAR *p50 = priEnt + (49U * 128U);
    UCHAR *p53 = priEnt + (52U * 128U);
    ULONGLONG p53End = ReadLe64(p53 + 40);
    if (ReadLe64(p50 + 32) != GPT_P50_START_LBA || ReadLe64(p50 + 40) != GPT_P50_END_LBA ||
        ReadLe64(p53 + 32) != GPT_P53_START_LBA ||
        p53End < GPT_P53_MIN_END_LBA || p53End > lastUsableLba || p53End >= bakEntLba)
        goto fail;

    /* Patch Type GUIDs: p50 -> ESP, p53 -> Basic Data (preserves real p53 LastLBA) */
    RtlCopyMemory(p50, kEspTypeGuid, 16);
    RtlCopyMemory(p53, kWinTypeGuid, 16);

    /* Hide stock Basic Data partitions p18 (pad) and p45 (apnhlos) from Windows drive letters (bit 63) */
    UCHAR *p18 = priEnt + (17U * 128U);
    UCHAR *p45 = priEnt + (44U * 128U);
    WriteLe64(p18 + 48, ReadLe64(p18 + 48) | (1ULL << 63));
    WriteLe64(p45 + 48, ReadLe64(p45 + 48) | (1ULL << 63));

    ULONG entCrc = Crc32(priEnt, 128U * 128U);
    WriteLe32(priHdr + 88, entCrc);
    WriteLe32(priHdr + 16, 0);
    WriteLe32(priHdr + 16, Crc32(priHdr, hdrSize));

    /* Mirror into matching Backup GPT */
    RtlCopyMemory(bakBuf, priEnt, 128U * 128U);
    UCHAR *bakHdr = bakBuf + (32U * SECTOR_SIZE);
    RtlCopyMemory(bakHdr, priHdr, (SIZE_T)SECTOR_SIZE);
    WriteLe64(bakHdr + 24, bakLba);
    WriteLe64(bakHdr + 32, 1ULL);
    WriteLe64(bakHdr + 72, bakEntLba);
    WriteLe32(bakHdr + 88, entCrc);
    WriteLe32(bakHdr + 16, 0);
    WriteLe32(bakHdr + 16, Crc32(bakHdr, hdrSize));

    Ext->PatchedPrimary = priBuf;
    Ext->PatchedBackup  = bakBuf;
    Ext->BakStartByte   = bakEntLba * SECTOR_SIZE;
    Ext->BakEndByte     = (bakLba + 1ULL) * SECTOR_SIZE;
#ifdef J6P_SHUTDOWN_DIAG_BARS
    if (!Ext->FbDiag) {
        PHYSICAL_ADDRESS fbAddr;
        fbAddr.QuadPart = J6P_FB_DIAG_PHYS;
        Ext->FbDiag = MmMapIoSpace(fbAddr, J6P_FB_DIAG_SPAN, MmNonCached);
    }
#endif
    __atomic_store_n(&Ext->OverlayActive, 1, __ATOMIC_RELEASE);
    DbgPrint("j6p_gpt_filter: overlay active (p50=ESP, p53=WIN)\n");
    return;

fail:
    if (priBuf) ExFreePoolWithTag(priBuf, GPT_FILTER_TAG);
    if (bakBuf) ExFreePoolWithTag(bakBuf, GPT_FILTER_TAG);
}

static VOID FreeOverlayCache(PGPT_FILTER_EXT Ext)
{
    __atomic_store_n(&Ext->OverlayActive, 0, __ATOMIC_RELEASE);
    if (Ext->PatchedPrimary) { ExFreePoolWithTag(Ext->PatchedPrimary, GPT_FILTER_TAG); Ext->PatchedPrimary = NULL; }
    if (Ext->PatchedBackup)  { ExFreePoolWithTag(Ext->PatchedBackup,  GPT_FILTER_TAG); Ext->PatchedBackup  = NULL; }
    if (Ext->FbDiag)         { MmUnmapIoSpace(Ext->FbDiag, J6P_FB_DIAG_SPAN); Ext->FbDiag = NULL; }
}

static BOOLEAN OverlapsGpt(PGPT_FILTER_EXT Ext, ULONGLONG Start, ULONGLONG Len, BOOLEAN IncludeMbr)
{
    if (Len == 0)
        return FALSE;
    ULONGLONG end = Start + Len;
    if (end < Start)
        return TRUE;
    ULONGLONG priStart = IncludeMbr ? 0ULL : GPT_PRI_START_BYTE;
    if (Start < GPT_PRI_END_BYTE && end > priStart)
        return TRUE;
    if (Start < Ext->BakEndByte && end > Ext->BakStartByte)
        return TRUE;
    return FALSE;
}

static NTSTATUS PassThroughLocked(PGPT_FILTER_EXT Ext, PIRP Irp)
{
    IoSkipCurrentIrpStackLocation(Irp);
    NTSTATUS st = IoCallDriver(Ext->LowerDevice, Irp);
    IoReleaseRemoveLockEx(&Ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS CompleteControlIrp(PIRP Irp, NTSTATUS Status)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static NTSTATUS HandleControlIrp(PIRP Irp)
{
    UCHAR major = IoGetCurrentIrpStackLocation(Irp)->MajorFunction;
    if (major == IRP_MJ_CREATE || major == IRP_MJ_CLOSE || major == IRP_MJ_CLEANUP)
        return CompleteControlIrp(Irp, STATUS_SUCCESS);
    return CompleteControlIrp(Irp, STATUS_INVALID_DEVICE_REQUEST);
}

static NTSTATUS NTAPI DispatchShutdown(PDEVICE_OBJECT Device, PIRP Irp)
{
    if (Device == g_LastChanceDev)
        return CompleteControlIrp(Irp, STATUS_SUCCESS);

    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteControlIrp(Irp, st);

    if (ext->FilterMode == J6P_MODE_DISK)
        J6pDrawDiagBar(GetDiagFb(ext), 0U, 0x0000FFFFU); /* CYAN: entering lower driver */
    return PassThroughLocked(ext, Irp);
}

static NTSTATUS NTAPI DispatchCommon(PDEVICE_OBJECT Device, PIRP Irp)
{
    if (Device == g_LastChanceDev)
        return HandleControlIrp(Irp);
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st)) {
        Irp->IoStatus.Status = st;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return st;
    }
    return PassThroughLocked(ext, Irp);
}

static NTSTATUS NTAPI DispatchRead(PDEVICE_OBJECT Device, PIRP Irp)
{
    if (Device == g_LastChanceDev)
        return HandleControlIrp(Irp);
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st)) {
        Irp->IoStatus.Status = st;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return st;
    }

    if (__atomic_load_n(&ext->OverlayActive, __ATOMIC_ACQUIRE)) {
        PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
        ULONGLONG start = (ULONGLONG)sp->Parameters.Read.ByteOffset.QuadPart;
        ULONGLONG len   = (ULONGLONG)sp->Parameters.Read.Length;
        if (OverlapsGpt(ext, start, len, FALSE)) {
            IoCopyCurrentIrpStackLocationToNext(Irp);
            IoSetCompletionRoutine(Irp, ReadCompletion, ext, TRUE, TRUE, TRUE);
            return IoCallDriver(ext->LowerDevice, Irp);
        }
    }

    return PassThroughLocked(ext, Irp);
}

static NTSTATUS NTAPI DispatchWrite(PDEVICE_OBJECT Device, PIRP Irp)
{
    if (Device == g_LastChanceDev)
        return HandleControlIrp(Irp);
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st)) {
        Irp->IoStatus.Status = st;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return st;
    }

    if (__atomic_load_n(&ext->OverlayActive, __ATOMIC_ACQUIRE)) {
        PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
        ULONGLONG start = (ULONGLONG)sp->Parameters.Write.ByteOffset.QuadPart;
        ULONGLONG len   = (ULONGLONG)sp->Parameters.Write.Length;
        if (OverlapsGpt(ext, start, len, TRUE)) {
            Irp->IoStatus.Status = STATUS_MEDIA_WRITE_PROTECTED;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
            return STATUS_MEDIA_WRITE_PROTECTED;
        }
    }

    return PassThroughLocked(ext, Irp);
}

static NTSTATUS NTAPI PostS5D3Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* LIGHT BLUE row 48..63 quad 3: disk.sys genuinely COMPLETED post-S5 D3 */
    J6pDrawDiagBarRow(GetDiagFb(ext), 48U, 3U, 0x0080C0FFU);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI DiskS5Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* DEEP PURPLE / VIOLET row 16..31 quad 0 (x=0..179): disk.sys GENUINELY COMPLETED S5 */
    J6pDrawDiagBarRow(GetDiagFb(ext), 16U, 0U, 0x00AA00FFU);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI SdstorS5Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* BRIGHT LIME rows 24..31 quad 1 (x=180..359): sdstor.sys COMPLETED S5 */
    J6pDrawDiagStrip(GetDiagFb(ext), 24U, 8U, 1U, 0x0000FF40U);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI SdstorPostS5D3Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* DARK BLUE row 0..15 quad 1 (x=180..359): sdstor.sys COMPLETED post-S5 D3 */
    J6pDrawDiagBarRow(GetDiagFb(ext), 0U, 1U, 0x000040FFU);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI SdbusS5Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* LIGHT MAGENTA rows 0..5 quad 2 (x=360..539): QCOM2466 (sdbus.sys) COMPLETED S5 */
    J6pDrawDiagStrip(GetDiagFb(ext), 0U, 6U, 2U, 0x00FF80FFU);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI SdbusPostS5D3Completion(PDEVICE_OBJECT Device, PIRP Irp, PVOID Context)
{
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Context;
    UNREFERENCED_PARAMETER(Device);

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    /* LIGHT GREEN rows 0..5 quad 3 (x=540..719): QCOM2466 (sdbus.sys) COMPLETED post-S5 D3 */
    J6pDrawDiagStrip(GetDiagFb(ext), 0U, 6U, 3U, 0x0080FF80U);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS NTAPI DispatchPower(PDEVICE_OBJECT Device, PIRP Irp)
{
    if (Device == g_LastChanceDev) {
        PoStartNextPowerIrp(Irp);
        return CompleteControlIrp(Irp, STATUS_INVALID_DEVICE_REQUEST);
    }
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    PoStartNextPowerIrp(Irp);
    if (!NT_SUCCESS(st)) {
        Irp->IoStatus.Status = st;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return st;
    }
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    BOOLEAN isShutdown = (sp->MinorFunction == IRP_MN_SET_POWER &&
        sp->Parameters.Power.Type == SystemPowerState &&
        sp->Parameters.Power.State.SystemState >= PowerSystemShutdown);
    BOOLEAN isPostS5D3 = (sp->MinorFunction == IRP_MN_SET_POWER &&
        sp->Parameters.Power.Type == DevicePowerState &&
        sp->Parameters.Power.State.DeviceState >= PowerDeviceD3 &&
        __atomic_load_n(&ext->SeenSystemShutdown, __ATOMIC_ACQUIRE));

    if (ext->FilterMode == J6P_MODE_DISK) {
        if (isShutdown) {
            __atomic_store_n(&ext->SeenSystemShutdown, 1, __ATOMIC_RELEASE);
            J6pDrawDiagBar(GetDiagFb(ext), 0U, 0x0000FFFFU); /* CYAN: disk entering S5 */
            IoCopyCurrentIrpStackLocationToNext(Irp);
            IoSetCompletionRoutine(Irp, DiskS5Completion, ext, TRUE, TRUE, TRUE);
            st = PoCallDriver(ext->LowerDevice, Irp);
            /* WHITE: PoCallDriver(S5) returned (use g_LastChanceFb safely post-call) */
            J6pDrawDiagBar(g_LastChanceFb, 1U, 0x00FFFFFFU);
            return st;
        }
        if (isPostS5D3) {
            J6pDrawDiagBarRow(GetDiagFb(ext), 48U, 2U, 0x00FF69B4U); /* PINK: disk entering post-S5 D3 */
            IoCopyCurrentIrpStackLocationToNext(Irp);
            IoSetCompletionRoutine(Irp, PostS5D3Completion, ext, TRUE, TRUE, TRUE);
            return PoCallDriver(ext->LowerDevice, Irp);
        }
        IoSkipCurrentIrpStackLocation(Irp);
        st = PoCallDriver(ext->LowerDevice, Irp);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;
    }

    if (ext->FilterMode == J6P_MODE_SDSTOR) {
        if (isShutdown) {
            __atomic_store_n(&ext->SeenSystemShutdown, 1, __ATOMIC_RELEASE);
            J6pDrawDiagBarRow(GetDiagFb(ext), 16U, 1U, 0x0000CC88U); /* TEAL: sdstor received S5 */
            IoCopyCurrentIrpStackLocationToNext(Irp);
            IoSetCompletionRoutine(Irp, SdstorS5Completion, ext, TRUE, TRUE, TRUE);
            return PoCallDriver(ext->LowerDevice, Irp);
        }
        if (isPostS5D3) {
            J6pDrawDiagBarRow(GetDiagFb(ext), 0U, 0U, 0x00FF4500U); /* RED-ORANGE: sdstor received post-S5 D3 */
            IoCopyCurrentIrpStackLocationToNext(Irp);
            IoSetCompletionRoutine(Irp, SdstorPostS5D3Completion, ext, TRUE, TRUE, TRUE);
            return PoCallDriver(ext->LowerDevice, Irp);
        }
        IoSkipCurrentIrpStackLocation(Irp);
        st = PoCallDriver(ext->LowerDevice, Irp);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;
    }

    /* J6P_MODE_SDBUS (SDHost / ACPI\QCOM2466\0 -> sdbus.sys) non-overlapping thin strips */
    if (isShutdown) {
        __atomic_store_n(&ext->SeenSystemShutdown, 1, __ATOMIC_RELEASE);
        J6pDrawDiagStrip(GetDiagFb(ext), 10U, 6U, 2U, 0x00FF00FFU); /* MAGENTA: sdbus received S5 */
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, SdbusS5Completion, ext, TRUE, TRUE, TRUE);
        return PoCallDriver(ext->LowerDevice, Irp);
    }
    if (isPostS5D3) {
        J6pDrawDiagStrip(GetDiagFb(ext), 10U, 6U, 3U, 0x00FFFF00U); /* YELLOW: sdbus received post-S5 D3 */
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, SdbusPostS5D3Completion, ext, TRUE, TRUE, TRUE);
        return PoCallDriver(ext->LowerDevice, Irp);
    }
    IoSkipCurrentIrpStackLocation(Irp);
    st = PoCallDriver(ext->LowerDevice, Irp);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchPnp(PDEVICE_OBJECT Device, PIRP Irp)
{
    if (Device == g_LastChanceDev)
        return HandleControlIrp(Irp);
    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st)) {
        Irp->IoStatus.Status = st;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return st;
    }

    UCHAR minor = IoGetCurrentIrpStackLocation(Irp)->MinorFunction;
    if (minor == IRP_MN_START_DEVICE) {
        if (!IoForwardIrpSynchronously(ext->LowerDevice, Irp)) {
            Irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
            return STATUS_UNSUCCESSFUL;
        }
        st = Irp->IoStatus.Status;
        if (NT_SUCCESS(st)) {
            if (ext->FilterMode == J6P_MODE_DISK) {
                InitOverlayCache(ext);
#ifdef J6P_SHUTDOWN_DIAG_BARS
            } else if (!ext->FbDiag) {
                PHYSICAL_ADDRESS fbAddr;
                fbAddr.QuadPart = J6P_FB_DIAG_PHYS;
                ext->FbDiag = MmMapIoSpace(fbAddr, J6P_FB_DIAG_SPAN, MmNonCached);
            }
#else
            }
#endif
        }
        Irp->IoStatus.Status = st;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;
    }

    if (minor == IRP_MN_REMOVE_DEVICE) {
        FreeOverlayCache(ext);
        IoReleaseRemoveLockAndWaitEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        IoSkipCurrentIrpStackLocation(Irp);
        st = IoCallDriver(ext->LowerDevice, Irp);
        IoDetachDevice(ext->LowerDevice);
        IoDeleteDevice(Device);
        return st;
    }

    if (minor == IRP_MN_DEVICE_USAGE_NOTIFICATION) {
        BOOLEAN setPagable = FALSE;
        if (!(Device->Flags & DO_POWER_PAGABLE)) {
            Device->Flags |= DO_POWER_PAGABLE;
            setPagable = TRUE;
        }
        if (!IoForwardIrpSynchronously(ext->LowerDevice, Irp)) {
            st = STATUS_UNSUCCESSFUL;
            Irp->IoStatus.Status = st;
        } else {
            st = Irp->IoStatus.Status;
        }
        if (NT_SUCCESS(st)) {
            if (ext->LowerDevice->Flags & DO_POWER_PAGABLE)
                Device->Flags |= DO_POWER_PAGABLE;
            else
                Device->Flags &= ~DO_POWER_PAGABLE;
        } else if (setPagable) {
            Device->Flags &= ~DO_POWER_PAGABLE;
        }
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;
    }

    return PassThroughLocked(ext, Irp);
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Driver, PDEVICE_OBJECT Pdo)
{
    PDEVICE_OBJECT dev = NULL;
    NTSTATUS st = IoCreateDevice(
        Driver, sizeof(GPT_FILTER_EXT), NULL, FILE_DEVICE_UNKNOWN,
        FILE_DEVICE_SECURE_OPEN, FALSE, &dev);
    if (!NT_SUCCESS(st))
        return st;

    PGPT_FILTER_EXT ext = (PGPT_FILTER_EXT)dev->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    IoInitializeRemoveLockEx(&ext->RemoveLock, GPT_FILTER_TAG, 0, 0, sizeof(IO_REMOVE_LOCK));

    st = IoAttachDeviceToDeviceStackSafe(dev, Pdo, &ext->LowerDevice);
    if (!NT_SUCCESS(st)) {
        IoDeleteDevice(dev);
        return st;
    }

    if (ext->LowerDevice->DeviceType == FILE_DEVICE_DISK)
        ext->FilterMode = J6P_MODE_DISK;
    else if (ext->LowerDevice->DeviceType == FILE_DEVICE_BUS_EXTENDER)
        ext->FilterMode = J6P_MODE_SDSTOR;
    else
        ext->FilterMode = J6P_MODE_SDBUS;
    dev->DeviceType = ext->LowerDevice->DeviceType;
    dev->Characteristics = ext->LowerDevice->Characteristics;
    dev->Flags |= ext->LowerDevice->Flags & (DO_DIRECT_IO | DO_BUFFERED_IO | DO_POWER_PAGABLE);
    dev->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI Unload(PDRIVER_OBJECT Driver)
{
    UNREFERENCED_PARAMETER(Driver);
    if (g_LastChanceDev) {
        IoUnregisterShutdownNotification(g_LastChanceDev);
        IoDeleteDevice(g_LastChanceDev);
        g_LastChanceDev = NULL;
    }
    if (g_LastChanceFb) {
        MmUnmapIoSpace(g_LastChanceFb, J6P_FB_DIAG_SPAN);
        g_LastChanceFb = NULL;
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath);
static const VOID * volatile g_RelocAnchor = (const VOID *)&DriverEntry;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);
    if (!g_RelocAnchor)
        return STATUS_UNSUCCESSFUL;
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        Driver->MajorFunction[i] = DispatchCommon;
    Driver->MajorFunction[IRP_MJ_READ]     = DispatchRead;
    Driver->MajorFunction[IRP_MJ_WRITE]    = DispatchWrite;
    Driver->MajorFunction[IRP_MJ_SHUTDOWN] = DispatchShutdown;
    Driver->MajorFunction[IRP_MJ_PNP]      = DispatchPnp;
    Driver->MajorFunction[IRP_MJ_POWER]    = DispatchPower;
    Driver->DriverExtension->AddDevice     = AddDevice;
    Driver->DriverUnload                   = Unload;

#ifdef J6P_SHUTDOWN_DIAG_BARS
    PHYSICAL_ADDRESS fbAddr;
    fbAddr.QuadPart = J6P_FB_DIAG_PHYS;
    g_LastChanceFb = MmMapIoSpace(fbAddr, J6P_FB_DIAG_SPAN, MmNonCached);
#endif

    PDEVICE_OBJECT lcDev = NULL;
    NTSTATUS lcSt = IoCreateDevice(Driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &lcDev);
    if (NT_SUCCESS(lcSt) && lcDev) {
        lcDev->Flags &= ~DO_DEVICE_INITIALIZING;
        if (NT_SUCCESS(IoRegisterLastChanceShutdownNotification(lcDev))) {
            g_LastChanceDev = lcDev;
        } else {
            IoDeleteDevice(lcDev);
        }
    }
    return STATUS_SUCCESS;
}
