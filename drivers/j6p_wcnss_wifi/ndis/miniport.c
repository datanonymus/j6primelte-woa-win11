/* SPDX-License-Identifier: GPL-3.0-only */
#include "J250fWifi.h"
#include <acpiioct.h>

NDIS_HANDLE JwDriverHandle;
static void *volatile g_RelocAnchor = (void *)&DriverEntry;

void JwHeader(NDIS_OBJECT_HEADER *h, UCHAR type, UCHAR revision, USHORT size)
{ h->Type = type; h->Revision = revision; h->Size = size; }
BOOLEAN JwRange(ULONG total, ULONG offset, ULONG length)
{ return offset <= total && length <= total - offset; }
BOOLEAN JwMacEqual(const UCHAR *a, const UCHAR *b)
{ return RtlCompareMemory(a, b, 6) == 6; }
BOOLEAN JwValidMac(const UCHAR *a)
{ static const UCHAR zero[6]; return !(a[0] & 1) && !JwMacEqual(a, zero); }
ULONG JwFrequency(UCHAR channel)
{ return channel == 14 ? 2484000u : (2407u + 5u * channel) * 1000u; }
ULONGLONG JwNowMs(void *context)
{ UNREFERENCED_PARAMETER(context); return KeQueryInterruptTime() / 10000u; }

NDIS_STATUS JwRadioStatus(int s)
{
    switch (s) {
    case RADIO_OK: return NDIS_STATUS_SUCCESS;
    case RADIO_CANCELLED: return NDIS_STATUS_REQUEST_ABORTED;
    case RADIO_NO_SPACE: return NDIS_STATUS_RESOURCES;
    case RADIO_UNSUPPORTED: return NDIS_STATUS_NOT_SUPPORTED;
    case RADIO_BAD: return NDIS_STATUS_INVALID_DATA;
    case RADIO_NOT_READY: return NDIS_STATUS_ADAPTER_NOT_READY;
    case RADIO_TIMEOUT: return NDIS_STATUS_FAILURE;
    default: return NDIS_STATUS_HARD_ERRORS;
    }
}

static int JwCancelled(void *context)
{
    JW_ADAPTER *a = context;
    return !a->Stopping && (a->Halting || a->Shutdown || a->CancelOperation || a->RadioFailed);
}
static int JwDelay(void *context, uint32_t milliseconds)
{
    LARGE_INTEGER interval;
    UNREFERENCED_PARAMETER(context);
    interval.QuadPart = -(LONGLONG)milliseconds * 10000;
    return NT_SUCCESS(KeDelayExecutionThread(KernelMode, FALSE, &interval)) ? 0 : -1;
}
static uint8_t JwSmemRead8(void *context, uint32_t offset)
{ return READ_REGISTER_UCHAR(((JW_ADAPTER *)context)->Smem + offset); }
static uint32_t JwSmemRead32(void *context, uint32_t offset)
{ return READ_REGISTER_ULONG((PULONG)(((JW_ADAPTER *)context)->Smem + offset)); }
static void JwSmemWrite8(void *context, uint32_t offset, uint8_t value)
{ WRITE_REGISTER_UCHAR(((JW_ADAPTER *)context)->Smem + offset, value); }
static void JwSmemWrite32(void *context, uint32_t offset, uint32_t value)
{ WRITE_REGISTER_ULONG((PULONG)(((JW_ADAPTER *)context)->Smem + offset), value); }
static uint32_t JwReadRegister(void *context, uint32_t offset)
{ return READ_REGISTER_ULONG((PULONG)(((JW_ADAPTER *)context)->Wlan + offset)); }
static void JwWriteRegister(void *context, uint32_t offset, uint32_t value)
{
    JW_ADAPTER *a = context;
    if (a->Shutdown && !((offset == 0x202018u && value == 0) ||
        (offset == 0x202014u && value == 0x1bu) ||
        (offset == 0x202000u && !(value & 1u)))) return;
    WRITE_REGISTER_ULONG((PULONG)(a->Wlan + offset), value);
}
static void JwBarrier(void *context)
{
    UNREFERENCED_PARAMETER(context);
#if defined(__clang__)
    /* ARM64 full-system data synchronization barrier before WCNSS DMA/doorbell. */
    __asm__ __volatile__("dsb sy" ::: "memory");
#else
    KeMemoryBarrier();
#endif
}
static void JwDoorbell(void *context)
{ WRITE_REGISTER_ULONG((PULONG)((JW_ADAPTER *)context)->Doorbell, 0x20000u); }

/* Exclusive resources must be assigned to this PDO by PnP. Shared firmware
 * SMEM and its write-one doorbell require the explicit WRSC ACPI contract. */
static BOOLEAN JwOwnsResource(PNDIS_RESOURCE_LIST resources, ULONG start, ULONG size)
{
    ULONG i;
    if (!resources) return FALSE;
    for (i = 0; i < resources->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &resources->PartialDescriptors[i];
        if (r->Type == CmResourceTypeMemory &&
            r->u.Memory.Start.QuadPart == start && r->u.Memory.Length == size)
            return TRUE;
    }
    return FALSE;
}
static BOOLEAN JwFindMemoryResource(PNDIS_RESOURCE_LIST resources, ULONG size, ULONGLONG *outStart)
{
    ULONG i;
    if (!resources || !outStart) return FALSE;
    for (i = 0; i < resources->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &resources->PartialDescriptors[i];
        if (r->Type == CmResourceTypeMemory && r->u.Memory.Length == size &&
            r->u.Memory.Start.QuadPart > 0) {
            *outStart = (ULONGLONG)r->u.Memory.Start.QuadPart;
            return TRUE;
        }
    }
    return FALSE;
}
static PVOID JwMap(ULONG start, ULONG size)
{ PHYSICAL_ADDRESS p; p.QuadPart = start; return MmMapIoSpace(p, size, MmNonCached); }

static NTSTATUS JwAcpiComplete(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    UNREFERENCED_PARAMETER(device); UNREFERENCED_PARAMETER(irp);
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    /* The waiter owns this IRP, including the timeout/cancellation race. */
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS JwSharedResources(JW_ADAPTER *a)
{
    ACPI_EVAL_INPUT_BUFFER input;
    DECLSPEC_ALIGN(8) UCHAR output[56];
    const ULONG expected[10] = {0x43535257u,1,40,WCNSS_SMEM_BASE,
        WCNSS_SMEM_SIZE,0x0B011008u,4,0x20000u,6,7};
    ULONG contract[10];
    PACPI_EVAL_OUTPUT_BUFFER result = (PACPI_EVAL_OUTPUT_BUFFER)output;
    KEVENT event;
    PIRP irp;
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    LARGE_INTEGER timeout;
    RtlZeroMemory(&input, sizeof(input));
    RtlZeroMemory(output, sizeof(output));
    input.Signature = ACPI_EVAL_INPUT_BUFFER_SIGNATURE;
    RtlCopyMemory(input.MethodName, "WRSC", 4);
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    irp = IoAllocateIrp(a->Pdo->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(output, &input, sizeof(input));
    irp->AssociatedIrp.SystemBuffer = output;
    irp->RequestorMode = KernelMode;
    irp->Flags = IRP_BUFFERED_IO | IRP_INPUT_OPERATION;
    irp->Tail.Overlay.Thread = PsGetCurrentThread();
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_ACPI_EVAL_METHOD;
    stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(input);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(output);
    IoSetCompletionRoutine(irp, JwAcpiComplete, &event, TRUE, TRUE, TRUE);
    status = IoCallDriver(a->Pdo, irp);
    if (status == STATUS_PENDING) {
        timeout.QuadPart = -50000000; /* Constant-buffer AML, five-second guard. */
        status = KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, &timeout);
        if (status == STATUS_TIMEOUT) {
            /* Do not release stack-backed buffers until ACPI returns the IRP. */
            IoCancelIrp(irp);
            KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
            IoFreeIrp(irp);
            return STATUS_IO_TIMEOUT;
        }
    }
    status = irp->IoStatus.Status;
    ULONG returned = (ULONG)irp->IoStatus.Information;
    IoFreeIrp(irp);
    if (!NT_SUCCESS(status)) return status;
    if (returned != sizeof(output) ||
        result->Signature != ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE ||
        result->Length != sizeof(output) || result->Count != 1 ||
        result->Argument[0].Type != ACPI_METHOD_ARGUMENT_BUFFER ||
        result->Argument[0].DataLength != sizeof(contract))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    RtlCopyMemory(contract, output + FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER,Argument) +
        FIELD_OFFSET(ACPI_METHOD_ARGUMENT,Data), sizeof(contract));
    if (RtlCompareMemory(contract, expected, sizeof(expected)) != sizeof(expected))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    return STATUS_SUCCESS;
}

static NDIS_STATUS JwResources(JW_ADAPTER *a, PNDIS_RESOURCE_LIST resources)
{
    DEVICE_DESCRIPTION d;
    ULONG mapRegisters = 0;
    NTSTATUS status;
    ULONGLONG handoffPhys = 0;
    if (!JwFindMemoryResource(resources, 4096u, &handoffPhys) ||
        handoffPhys == 0 || handoffPhys > 0xFFFFFFFFULL ||
        !JwOwnsResource(resources, 0x0A000000u, 0x280000u))
        return NDIS_STATUS_RESOURCE_CONFLICT;
    NdisMGetDeviceProperty(a->Miniport, &a->Pdo, NULL, NULL, NULL, NULL);
    if (!a->Pdo) return NDIS_STATUS_ADAPTER_NOT_FOUND;
    status = JwSharedResources(a);
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL,
        "J6pWifi: ACPI WRSC status %08lx\n", status);
    if (!NT_SUCCESS(status)) return NDIS_STATUS_RESOURCE_CONFLICT;
    a->Report = JwMap((ULONG)handoffPhys, 4096u);
    a->Smem = JwMap(WCNSS_SMEM_BASE, WCNSS_SMEM_SIZE);
    a->Doorbell = JwMap(0x0B011008u, 4u);
    a->Wlan = JwMap(0x0A000000u, 0x280000u);
    if (!a->Report || !a->Smem || !a->Doorbell || !a->Wlan)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(&d, sizeof(d));
    d.Version = DEVICE_DESCRIPTION_VERSION3;
    d.Master = TRUE;
    d.ScatterGather = TRUE;
    d.Dma32BitAddresses = TRUE;
    d.DmaAddressWidth = 32;
    d.InterfaceType = Internal;
    d.MaximumLength = WCNSS_RADIO_DMA_BYTES;
    a->DmaAdapter = IoGetDmaAdapter(a->Pdo, &d, &mapRegisters);
    if (!a->DmaAdapter || !a->DmaAdapter->DmaOperations ||
        !a->DmaAdapter->DmaOperations->AllocateCommonBuffer ||
        !a->DmaAdapter->DmaOperations->FreeCommonBuffer ||
        !a->DmaAdapter->DmaOperations->PutDmaAdapter)
        return NDIS_STATUS_NOT_SUPPORTED;
    a->DmaCpu = a->DmaAdapter->DmaOperations->AllocateCommonBuffer(
        a->DmaAdapter, WCNSS_RADIO_DMA_BYTES, &a->DmaLogical, FALSE);
    if (!a->DmaCpu) return NDIS_STATUS_RESOURCES;
    if (a->DmaLogical.QuadPart < 0 ||
        (ULONGLONG)a->DmaLogical.QuadPart + WCNSS_RADIO_DMA_BYTES > 0x100000000ULL)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(a->DmaCpu, WCNSS_RADIO_DMA_BYTES);
    return NDIS_STATUS_SUCCESS;
}

static void JwReadSettings(JW_ADAPTER *a)
{
    UNICODE_STRING keyPath, valueName;
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    ULONG resultLen = 0;
    a->Enable11n = TRUE;
    a->EnableAmpdu = TRUE;
    RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\j6p_wcnss_wifi\\Parameters");
    InitializeObjectAttributes(&oa, &keyPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&hKey, KEY_READ, &oa))) {
        RtlInitUnicodeString(&valueName, L"Enable11n");
        if (NT_SUCCESS(ZwQueryValueKey(hKey, &valueName, KeyValuePartialInformation, buf, sizeof(buf), &resultLen))) {
            PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
            if (info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
                ULONG val = 0;
                RtlCopyMemory(&val, info->Data, sizeof(ULONG));
                a->Enable11n = (val != 0);
            }
        }
        RtlInitUnicodeString(&valueName, L"EnableAmpdu");
        if (NT_SUCCESS(ZwQueryValueKey(hKey, &valueName, KeyValuePartialInformation, buf, sizeof(buf), &resultLen))) {
            PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
            if (info->Type == REG_DWORD && info->DataLength >= sizeof(ULONG)) {
                ULONG val = 0;
                RtlCopyMemory(&val, info->Data, sizeof(ULONG));
                a->EnableAmpdu = (val != 0);
            }
        }
        ZwClose(hKey);
    }
    JwLogf("INIT cfg Enable11n=%u EnableAmpdu=%u", (ULONG)a->Enable11n, (ULONG)a->EnableAmpdu);
}

static NDIS_STATUS JwReadMac(JW_ADAPTER *a)
{
    static const UCHAR placeholderMac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
    static const UCHAR tlvStaHdr[8]      = { 0x00, 0x00, 0x06, 0x00, 0x02, 0x00, 0x00, 0x00 };
    NDIS_CONFIGURATION_OBJECT object;
    NDIS_HANDLE configuration;
    NDIS_STATUS status;
    PVOID address = NULL;
    UINT length = 0;
    const char *src = "fallback";
    BOOLEAN gotMac = FALSE;

    /* Priority 1: Valid non-placeholder NetworkAddress from Registry */
    RtlZeroMemory(&object, sizeof(object));
    JwHeader(&object.Header, NDIS_OBJECT_TYPE_CONFIGURATION_OBJECT,
        NDIS_CONFIGURATION_OBJECT_REVISION_1, sizeof(object));
    object.NdisHandle = a->Miniport;
    status = NdisOpenConfigurationEx(&object, &configuration);
    if (status != NDIS_STATUS_SUCCESS) return status;
    NdisReadNetworkAddress(&status, &address, &length, configuration);
    if (status == NDIS_STATUS_SUCCESS && length == 6 &&
        JwValidMac((const UCHAR *)address) &&
        !JwMacEqual((const UCHAR *)address, placeholderMac)) {
        RtlCopyMemory(a->Mac, address, 6);
        src = "reg";
        gotMac = TRUE;
    }
    NdisCloseConfiguration(configuration);

    /* Priority 2: Valid device MAC from UEFI Rev-7 handoff TLV (report+258, offset 8..13) */
    if (!gotMac && a->Report && a->Report[257] == 2108u) {
        volatile const UCHAR *cfg = (volatile const UCHAR *)(a->Report + 258);
        UCHAR hdr[8], hMac[6];
        for (ULONG i = 0; i < 8u; ++i) hdr[i] = cfg[i];
        for (ULONG i = 0; i < 6u; ++i) hMac[i] = cfg[8u + i];
        if (RtlCompareMemory(hdr, tlvStaHdr, 8u) == 8u &&
            JwValidMac(hMac) && !JwMacEqual(hMac, placeholderMac)) {
            RtlCopyMemory(a->Mac, hMac, 6);
            src = "handoff";
            gotMac = TRUE;
        }
    }

    /* Priority 3: Locally-administered fallback */
    if (!gotMac) {
        RtlCopyMemory(a->Mac, placeholderMac, 6);
    }

    JwLogf("INIT mac=%02X:%02X:%02X:%02X:%02X:%02X src=%s",
        a->Mac[0], a->Mac[1], a->Mac[2], a->Mac[3], a->Mac[4], a->Mac[5], src);
    return NDIS_STATUS_SUCCESS;
}

static void JwCleanup(JW_ADAPTER *a)
{
    if (a->RxEntries) {
        for (ULONG i = 0; i < JW_RX_NBL_COUNT; ++i) {
            if (a->RxEntries[i].Nbl) NdisFreeNetBufferList(a->RxEntries[i].Nbl);
            if (a->RxEntries[i].Mdl) NdisFreeMdl(a->RxEntries[i].Mdl);
        }
        ExFreePoolWithTag(a->RxEntries, JW_TAG);
        a->RxEntries = NULL;
        a->RxFreeHead = NULL;
    }
    if (a->ReceiveNbl) NdisFreeNetBufferList(a->ReceiveNbl);
    if (a->ReceiveMdl) NdisFreeMdl(a->ReceiveMdl);
    if (a->ReceivePool) NdisFreeNetBufferListPool(a->ReceivePool);
    a->ReceiveNbl = NULL; a->ReceiveMdl = NULL; a->ReceivePool = NULL;
    if (a->RetainDma) {
        /* No interrupts are registered. Preserve the DMA target, its adapter
         * and MMIO mappings until reboot if device ownership is uncertain. */
        DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_ERROR_LEVEL,
            "J6pWifi: DXE did not quiesce; retaining DMA memory until cold boot\n");
        return;
    }
    if (a->DmaCpu) a->DmaAdapter->DmaOperations->FreeCommonBuffer(a->DmaAdapter,
        WCNSS_RADIO_DMA_BYTES, a->DmaLogical, a->DmaCpu, FALSE);
    if (a->DmaAdapter && a->DmaAdapter->DmaOperations &&
        a->DmaAdapter->DmaOperations->PutDmaAdapter)
        a->DmaAdapter->DmaOperations->PutDmaAdapter(a->DmaAdapter);
    if (a->Report) MmUnmapIoSpace((PVOID)a->Report, 4096u);
    if (a->Smem) MmUnmapIoSpace(a->Smem, WCNSS_SMEM_SIZE);
    if (a->Doorbell) MmUnmapIoSpace(a->Doorbell, 4u);
    if (a->Wlan) MmUnmapIoSpace(a->Wlan, 0x280000u);
    if (a->Radio) { RtlSecureZeroMemory(a->Radio, wcnss_radio_size()); ExFreePoolWithTag(a->Radio, JW_TAG); }
    NdisFreeSpinLock(&a->Lock);
    RtlSecureZeroMemory(a, sizeof(*a));
    ExFreePoolWithTag(a, JW_TAG);
}

void JwUnknownInd(void *context, uint16_t msgId, uint32_t bytes, const uint32_t dw[6])
{
    UNREFERENCED_PARAMETER(context);
    JwLogf("WARN UNK_IND id=%u len=%u d=[0x%08x,0x%08x,0x%08x,0x%08x,0x%08x,0x%08x]",
        (ULONG)msgId, bytes, dw[0], dw[1], dw[2], dw[3], dw[4], dw[5]);
}

void JwBaEvent(void *context, int ok, uint8_t tid, uint16_t ssn, uint8_t win, uint8_t sess, int rc, uint32_t fw)
{
    UNREFERENCED_PARAMETER(context);
    JwLogf("BA_RX %s tid=%u ssn=%u win=%u sess=%u rc=%d fw=%u",
        ok ? "OK" : "FAIL", (ULONG)tid, (ULONG)ssn, (ULONG)win, (ULONG)sess, rc, fw);
}

void JwFatalRadio(JW_ADAPTER *a, NDIS_STATUS status)
{
    struct wcnss_radio_diag d;
    int rrc = RADIO_NOT_READY;
    if (a->Radio) {
        wcnss_radio_get_diag(a->Radio, &d);
        JwLogf("FATAL st=0x%08lx err=%d req=%u rep=%u fw=%u unkInd=%u/%u dxeErr=0x%x ch=%u cst=0x%x",
            (ULONG)status, d.last_error, d.last_req, d.last_reply, d.fw_status,
            d.unknown_ind_id, d.unknown_ind_len, d.dxe_err_mask, d.dxe_err_ch, d.dxe_err_st);
    }
    JwDisassociate(a, DOT11_ASSOC_STATUS_SYSTEM_ERROR);
    JwCompleteAllSends(a, status);
    if (!a->Halting && !a->Shutdown && a->RadioInitialized && a->Radio) {
        rrc = wcnss_radio_soft_recover(a->Radio);
        if (rrc == RADIO_OK) {
            InterlockedExchange(&a->RadioFailed, 0);
            a->RadioStarted = TRUE;
            a->RetainDma = FALSE;
            JwLogf("RECOVER immediate soft_recover OK");
            return;
        }
        JwLogf("RECOVER immediate soft_recover FAIL rc=%d", rrc);
    }
    InterlockedExchange(&a->RadioFailed, 1);
    if (a->RadioStarted) {
        a->Stopping = TRUE;
        int rc = wcnss_radio_stop(a->Radio);
        a->RetainDma = rc != RADIO_OK || !wcnss_radio_dma_quiescent(a->Radio);
        a->Stopping = FALSE; a->RadioStarted = FALSE;
    }
}

static void JwPeriodicLog(JW_ADAPTER *a)
{
    ULONGLONG now = JwNowMs(a);
    ULONGLONG txOk, rxOk, txErr, rxErr, txB[3], rxB[3];
    ULONGLONG stOid, stDir, qosRx, lkOid;
    ULONG stLen, pwrNum;
    NDIS_STATUS stLast;
    struct wcnss_radio_diag d;
    BOOLEAN changed;

    if (!a->Radio || a->Halting || a->Shutdown) return;
    if (now - a->LastLogTime < 30000) return;
    if (a->Connected && (now - a->LastTrafficMs < 1500) && (now - a->LastLogTime < 60000)) return;

    NdisAcquireSpinLock(&a->Lock);
    txOk = a->TxOk; rxOk = a->RxOk; txErr = a->TxErrors; rxErr = a->RxErrors;
    RtlCopyMemory(txB, a->TxClassBytes, sizeof(txB));
    RtlCopyMemory(rxB, a->RxClassBytes, sizeof(rxB));
    stOid = a->StatsOidCalls; stDir = a->StatsDirectCalls;
    qosRx = a->QosRxPackets; lkOid = a->LinkStateOidCalls;
    stLen = a->StatsLastBufLen; stLast = a->StatsLastStatus;
    NdisReleaseSpinLock(&a->Lock);

    changed = (a->Connected != a->LastLogConnected) ||
              (txOk != a->LastLogTxOk) || (rxOk != a->LastLogRxOk) ||
              (a->LastRssi != a->LastLogRssi) || (a->LastReportedQuality != a->LastLogQuality);
    if (!a->Connected && !changed) return;

    a->LastLogTime = now;
    a->LastLogConnected = a->Connected;
    a->LastLogTxOk = txOk; a->LastLogRxOk = rxOk;
    a->LastLogRssi = a->LastRssi; a->LastLogQuality = a->LastReportedQuality;
    pwrNum = (a->PowerState >= NdisDeviceStateD0) ? (ULONG)(a->PowerState - NdisDeviceStateD0) : 99u;

    struct wcnss_radio_tx_stats txs;
    int txsRc = RADIO_NOT_READY;
    if (a->Connected && !a->RadioFailed && a->RadioStarted)
        txsRc = wcnss_radio_get_tx_stats(a->Radio, &txs);
    wcnss_radio_get_diag(a->Radio, &d);
    wcnss_radio_reset_rate_peak(a->Radio);
    /* Do NOT write logger status into a->Report[256..258]; those hold WLAN_CTRL offset & cfg.dat! */
    JwLogf("STAT conn=%u nic=%u pwr=D%u phy=%s tx=%llu rx=%llu err=%llu/%llu txB=[%llu,%llu,%llu] rxB=[%llu,%llu,%llu] qosRx=%llu rxRate=%u/%u addba=%u(%u/%u,m=0x%02x) drop=%u(%u,%u,%u,%u|%u,%u,%u) stOid=%llu(d=%llu,l=%u,s=0x%x) lkOid=%llu rssi=%ld q=%u rxF=[%u,%u] txP=[%u,%u] phyB=0x%08x phyD=0x%08x pois=%d unk=%u/%u",
        (ULONG)a->Connected, (ULONG)a->NicPower, pwrNum,
        a->HtEnabled ? "11n" : "11g",
        txOk, rxOk, txErr, rxErr,
        txB[0], txB[1], txB[2], rxB[0], rxB[1], rxB[2],
        qosRx, d.last_rx_rate, d.max_rx_rate, d.addba_rx, d.addba_ok, d.addba_fail, d.rx_ba_mask,
        d.dropped, d.drop_meta, d.drop_dpu, d.drop_filter, d.drop_sec,
        d.drop_probe, d.drop_short, d.drop_beacon,
        stOid, stDir, stLen, (ULONG)stLast, lkOid,
        (LONG)a->LastRssi, (ULONG)a->LastReportedQuality,
        d.rx_free_ch1, d.rx_free_ch3, d.tx_pend0, d.tx_pend1,
        d.raw_phy_stat0_beacon, d.raw_phy_stat0_data, d.poisoned,
        d.unknown_ind_id, d.unknown_ind_len);
    if (txsRc == RADIO_OK) {
        JwLogf("STAT2 txHw=r%u/m%u/f0x%x/p%u w=%llu/%llu tRes=%u rxBM=%u rxBts=%llu",
            txs.tx_rate, txs.mcs_index, txs.tx_rate_flags, txs.max_pwr,
            a->PollWakes, a->PollActiveWakes, a->TimerResActual, a->RxBatchMax, a->RxBatches);
    } else {
        JwLogf("STAT2 txHw=na(%d) w=%llu/%llu tRes=%u rxBM=%u rxBts=%llu",
            txsRc, a->PollWakes, a->PollActiveWakes, a->TimerResActual, a->RxBatchMax, a->RxBatches);
    }
    a->RxBatchMax = 0;
    if (d.drop_meta > 0) {
        JwLogf("STAT dropW=0x%08x/0x%08x/0x%08x",
            d.drop_last_flags, d.drop_last_len, d.drop_last_reorder);
    }
    if (d.drop_sec > 0) {
        JwLogf("STAT secDrop=[%u,%u,%u,%u,%u] fc=0x%04x fl=0x%08x m=0x%06x pn=%llu",
            d.sec_bad, d.sec_dec, d.sec_nokey, d.sec_replay, d.sec_unenc,
            d.sec_last_fc, d.sec_last_flags, d.sec_last_meta, d.sec_last_pn);
    }
}

static void JwWorker(PVOID context)
{
    JW_ADAPTER *a = context;
    LARGE_INTEGER idleTimeout, fastTimeout, *waitTimeout;
    BOOLEAN highResActive = FALSE;
    idleTimeout.QuadPart = -100000; /* 10 ms when idle */
    fastTimeout.QuadPart = -10000;   /* 1 ms when traffic is active */
    for (;;) {
        ++a->PollWakes;
        PNDIS_OID_REQUEST request;
        BOOLEAN cancel;
        NdisAcquireSpinLock(&a->Lock);
        request = a->PendingOid;
        a->PendingOid = NULL;
        a->ActiveOid = request;
        cancel = a->PendingCancelled;
        a->PendingCancelled = FALSE;
        if (cancel) InterlockedExchange(&a->CancelOperation, 1);
        NdisReleaseSpinLock(&a->Lock);
        if (request) {
            NDIS_STATUS status = (cancel || a->Halting || a->Shutdown) ? NDIS_STATUS_REQUEST_ABORTED : JwProcessOid(a, request);
            NdisAcquireSpinLock(&a->Lock);
            if (a->CancelOperation && status == NDIS_STATUS_SUCCESS) {
                status = NDIS_STATUS_REQUEST_ABORTED;
                if (a->ScanPending && a->ScanRequestId == request->RequestId) {
                    a->ScanPending = FALSE; a->ScanRequestId = NULL;
                }
                if (a->ConnectPending && a->ConnectRequestId == request->RequestId) {
                    a->ConnectPending = FALSE; a->ConnectRequestId = NULL;
                }
            }
            a->ActiveOid = NULL;
            NdisReleaseSpinLock(&a->Lock);
            /* Keep only request identifiers and status across later scans. */
            if (request->RequestType == NdisRequestSetInformation) {
                ULONG oid = request->DATA.SET_INFORMATION.Oid;
                a->Report[233] = oid;
                if (status != NDIS_STATUS_SUCCESS) {
                    a->Report[234] = oid;
                    a->Report[235] = status;
                }
                if (oid == OID_DOT11_CONNECT_REQUEST) {
                    a->Report[236]++;
                    a->Report[237] = status;
                }
            }
            NdisMOidRequestComplete(a->Miniport, request, status);
        }
        if (a->Halting || a->Shutdown) break;
        if (a->ScanPending) JwRunScan(a);
        if (a->ConnectPending) JwRunConnect(a);
        /* Synchronous scan/join/key errors may poison the backend without
         * passing through poll. Every such failure must stop DMA once. */
        if (a->RadioStarted && a->RadioFailed)
            JwFatalRadio(a, NDIS_STATUS_HARD_ERRORS);
        if (a->RadioStarted && !a->RadioFailed && !a->Shutdown) {
            BOOLEAN hadTraffic = FALSE;
            for (ULONG burst = 0; burst < 32; ++burst) {
                ULONG sent = JwRunSends(a);
                int rc = wcnss_radio_poll(a->Radio);
                JwFlushRxBatch(a);
                if (rc < 0 && rc != RADIO_CANCELLED) {
                    JwFatalRadio(a, NDIS_STATUS_HARD_ERRORS);
                    break;
                }
                unsigned act = wcnss_radio_last_activity(a->Radio);
                if (act) sent += JwRunSends(a);
                if (sent || act) {
                    hadTraffic = TRUE;
                    a->LastTrafficMs = JwNowMs(a);
                } else {
                    break;
                }
                if (a->Halting || a->Shutdown || a->PendingOid || a->ScanPending || a->ConnectPending)
                    break;
            }
            if (hadTraffic) ++a->PollActiveWakes;
        } else {
            (void)JwRunSends(a);
        }
        if (a->PauseRequested && a->OutstandingSends &&
            JwNowMs(a) - a->PauseStartedMs > 2000)
            JwFatalRadio(a, NDIS_STATUS_REQUEST_ABORTED);
        if (a->PauseRequested && !a->OutstandingSends && !a->InFlightRxNbls && !a->ScanActive && !a->ConnectActive) {
            InterlockedExchange(&a->PauseRequested, 0);
            NdisMPauseComplete(a->Miniport);
        }
        if (!a->PauseRequested && !a->Halting)
            InterlockedExchange(&a->CancelOperation, 0);
        JwQuality(a);
        JwPeriodicLog(a);
        {
            ULONGLONG ageMs = JwNowMs(a) - a->LastTrafficMs;
            BOOLEAN wantFast = a->Connected && !a->Paused && (ageMs < 250);
            if (wantFast && !highResActive) {
                a->TimerResActual = ExSetTimerResolution(10000, TRUE);
                highResActive = TRUE;
            } else if (!wantFast && highResActive) {
                ExSetTimerResolution(10000, FALSE);
                highResActive = FALSE;
                a->TimerResActual = 0;
            }
            waitTimeout = wantFast ? &fastTimeout : &idleTimeout;
        }
        KeWaitForSingleObject(&a->WorkEvent, Executive, KernelMode, FALSE, waitTimeout);
    }
    if (highResActive) {
        ExSetTimerResolution(10000, FALSE);
        highResActive = FALSE;
        a->TimerResActual = 0;
    }
    if (a->ScanPending) JwRunScan(a); /* Exactly one confirm for accepted scan. */
    if (a->ConnectPending) JwRunConnect(a);
    InterlockedExchange(&a->CancelOperation, 0); /* Stop must finish its cleanup. */
    if (a->RadioInitialized) {
        a->Stopping = TRUE;
        int rc = wcnss_radio_stop(a->Radio);
        a->RetainDma = rc != RADIO_OK || !wcnss_radio_dma_quiescent(a->Radio);
    }
    JwFlushRxBatch(a);
    JwCompleteAllSends(a, NDIS_STATUS_CLOSING);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NDIS_STATUS JwInitialize(NDIS_HANDLE handle, NDIS_HANDLE driverContext,
    PNDIS_MINIPORT_INIT_PARAMETERS parameters)
{
    JW_ADAPTER *a;
    NDIS_STATUS status;
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES registration;
    NET_BUFFER_LIST_POOL_PARAMETERS pool;
    struct wcnss_radio_memory memory;
    OBJECT_ATTRIBUTES threadAttributes;
    NTSTATUS ntstatus;
    const char *stage = "allocate";
    ULONGLONG tInitStart = JwNowMs(NULL);
    UNREFERENCED_PARAMETER(driverContext);
    JwLogSetEnabled(TRUE);
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL, "J6pWifi: initialize 256\n");
    JwLogf("INIT start v1.0.0.256");
    a = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*a), JW_TAG);
    if (!a) return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(a, sizeof(*a));
    a->Miniport = handle; a->Paused = 1;
    NdisAllocateSpinLock(&a->Lock);
    KeInitializeEvent(&a->WorkEvent, SynchronizationEvent, FALSE);
    RtlZeroMemory(&registration, sizeof(registration));
    JwHeader(&registration.Header, NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES,
        NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2,
        NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2);
    registration.MiniportAdapterContext = a;
    registration.AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_HARDWARE_DEVICE |
                                  NDIS_MINIPORT_ATTRIBUTES_BUS_MASTER |
                                  NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK |
                                  NDIS_MINIPORT_ATTRIBUTES_NO_HALT_ON_SUSPEND;
    registration.InterfaceType = NdisInterfaceInternal;
    status = NdisMSetMiniportAttributes(handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&registration);
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "ACPI resources/common DMA buffer";
    status = JwResources(a, parameters->AllocatedResources); if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "unique NetworkAddress";
    status = JwReadMac(a); if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "backend allocation";
    a->Radio = ExAllocatePoolWithTag(NonPagedPoolNx, wcnss_radio_size(), JW_TAG);
    if (!a->Radio) { status = NDIS_STATUS_RESOURCES; goto fail; }
    RtlZeroMemory(a->Radio, wcnss_radio_size());
    a->Services.context = a;
    a->Services.smem.ctx = a;
    a->Services.smem.r8 = JwSmemRead8; a->Services.smem.r32 = JwSmemRead32;
    a->Services.smem.w8 = JwSmemWrite8; a->Services.smem.w32 = JwSmemWrite32;
    a->Services.smem.fence = JwBarrier; a->Services.smem.notify = JwDoorbell;
    a->Services.smem.physical_base = WCNSS_SMEM_BASE; a->Services.smem.size = WCNSS_SMEM_SIZE;
    a->Services.read_register = JwReadRegister; a->Services.write_register = JwWriteRegister;
    a->Services.barrier = JwBarrier; a->Services.now_ms = JwNowMs;
    a->Services.delay_ms = JwDelay; a->Services.cancelled = JwCancelled;
    a->Services.receive = JwReceive; a->Services.transmit_complete = JwTransmitComplete;
    a->Services.disconnected = JwPeerDisconnected;
    a->Services.beacon_rssi = JwBeaconRssi;
    a->Services.unknown_ind = JwUnknownInd;
    a->Services.ba_event = JwBaEvent;
    memory.cpu = a->DmaCpu; memory.bytes = WCNSS_RADIO_DMA_BYTES;
    memory.device_address = a->DmaLogical.QuadPart;
    stage = "revision-7 firmware handoff";
    JwLogf("INIT pre report[208]=0x%08x r128=%u r137=%u r144=%u r257=%u",
        a->Report[208], a->Report[128], a->Report[137], a->Report[144], a->Report[257]);
    {
        int irc = wcnss_radio_initialize(a->Radio, wcnss_radio_size(),
            &a->Services, &memory, (volatile uint32_t *)a->Report, 4096, a->Mac);
        struct wcnss_radio_diag d;
        wcnss_radio_get_diag(a->Radio, &d);
        JwLogf("INIT radio_init rc=%d failStep=%u slot=0x%08x ctrlRc=%d chRc=%d reopen=%d ctrl=[%u/%u %u/%u %u/%u] ch=[%u/%u %u/%u %u/%u]",
            irc, d.init_fail_step, d.init_slot, d.init_ctrl_rc, d.init_ch_rc, d.init_need_reopen,
            d.ctrl_loc_st, d.ctrl_rem_st, d.ctrl_loc_h, d.ctrl_loc_t, d.ctrl_rem_h, d.ctrl_rem_t,
            d.ch_loc_st, d.ch_rem_st, d.ch_loc_h, d.ch_loc_t, d.ch_rem_h, d.ch_rem_t);
        status = JwRadioStatus(irc);
    }
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    a->RadioInitialized = TRUE;
    stage = "NDIS receive buffers";
    JwReadSettings(a);
    JwResetMib(a);
    RtlZeroMemory(&pool, sizeof(pool));
    JwHeader(&pool.Header, NDIS_OBJECT_TYPE_DEFAULT, NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1, sizeof(pool));
    pool.ProtocolId = NDIS_PROTOCOL_ID_DEFAULT; pool.fAllocateNetBuffer = TRUE; pool.PoolTag = JW_TAG;
    a->ReceivePool = NdisAllocateNetBufferListPool(handle, &pool);
    if (!a->ReceivePool) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->ReceiveMdl = NdisAllocateMdl(handle, a->ReceiveBuffer, sizeof(a->ReceiveBuffer));
    if (!a->ReceiveMdl) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->ReceiveNbl = NdisAllocateNetBufferAndNetBufferList(a->ReceivePool, 0, 0, a->ReceiveMdl, 0, 0);
    if (!a->ReceiveNbl) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->ReceiveNbl->SourceHandle = handle;
    a->RxEntries = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(JW_RX_ENTRY) * JW_RX_NBL_COUNT, JW_TAG);
    if (!a->RxEntries) { status = NDIS_STATUS_RESOURCES; goto fail; }
    RtlZeroMemory(a->RxEntries, sizeof(JW_RX_ENTRY) * JW_RX_NBL_COUNT);
    for (ULONG i = 0; i < JW_RX_NBL_COUNT; ++i) {
        JW_RX_ENTRY *e = &a->RxEntries[i];
        e->Mdl = NdisAllocateMdl(handle, e->Buffer, sizeof(e->Buffer));
        if (!e->Mdl) { status = NDIS_STATUS_RESOURCES; goto fail; }
        e->Nbl = NdisAllocateNetBufferAndNetBufferList(a->ReceivePool, 0, 0, e->Mdl, 0, 0);
        if (!e->Nbl) { status = NDIS_STATUS_RESOURCES; goto fail; }
        e->Nbl->SourceHandle = handle;
        e->Nbl->MiniportReserved[0] = e;
        e->NextFree = a->RxFreeHead;
        a->RxFreeHead = e;
    }
    stage = "firmware MAC start";
    {
        int src = wcnss_radio_start(a->Radio);
        struct wcnss_radio_diag d;
        wcnss_radio_get_diag(a->Radio, &d);
        JwLogf("INIT radio_start rc=%d lastErr=%d req=%u rep=%u fw=%u dxe=0x%x/0x%x",
            src, d.last_error, d.last_req, d.last_reply, d.fw_status, d.dxe_ch_en, d.dxe_csr);
        status = JwRadioStatus(src);
    }
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    a->RadioStarted = TRUE;
    stage = "native Wi-Fi attributes";
    status = JwSetAttributes(a); if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "PASSIVE worker";
    InitializeObjectAttributes(&threadAttributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    ntstatus = PsCreateSystemThread(&a->WorkerHandle, THREAD_ALL_ACCESS, &threadAttributes,
        NULL, NULL, JwWorker, a);
    if (!NT_SUCCESS(ntstatus)) { status = NDIS_STATUS_RESOURCES; goto fail; }
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL, "J6pWifi: initialization complete\n");
    JwLogf("INIT OK elapsed=%llums", JwNowMs(NULL) - tInitStart);
    return NDIS_STATUS_SUCCESS;
fail:
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_ERROR_LEVEL,
        "J6pWifi: initialization failed at %s: %08lx\n", stage, status);
    JwLogf("INIT FAIL stage=%s st=0x%08lx elapsed=%llums", stage, (ULONG)status, JwNowMs(NULL) - tInitStart);
    if (a->RadioInitialized) {
        a->Stopping = TRUE;
        int rc = wcnss_radio_stop(a->Radio);
        a->RetainDma = rc != RADIO_OK || !wcnss_radio_dma_quiescent(a->Radio);
    }
    JwCleanup(a);
    return status;
}

void JwHalt(NDIS_HANDLE context, NDIS_HALT_ACTION action)
{
    JW_ADAPTER *a = context;
    ULONGLONG tHalt = JwNowMs(NULL);
    if (!a->Shutdown) {
        JwLogf("HALT start action=%u failed=%ld conn=%u retain=%u",
            (ULONG)action, a->RadioFailed, (ULONG)a->Connected, (ULONG)a->RetainDma);
    }
    InterlockedExchange(&a->Halting, 1);
    InterlockedExchange(&a->CancelOperation, 1);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    if (a->WorkerHandle) {
        ZwWaitForSingleObject(a->WorkerHandle, FALSE, NULL);
        ZwClose(a->WorkerHandle); a->WorkerHandle = NULL;
    }
    if (a->Radio && !a->Shutdown) {
        struct wcnss_radio_diag d;
        wcnss_radio_get_diag(a->Radio, &d);
        JwLogf("HALT stop disc=%d(%ums) delself=%d dma=%d(%ums,rst=%u) hal=%d(%ums) drain=%d kept=%d slot=0x%08x stopMs=%u",
            d.stop_disc_rc, d.stop_disc_ms, d.stop_delself_rc,
            d.stop_dma_rc, d.stop_dma_ms, d.dxe_stop_forced,
            d.stop_hal_rc, d.stop_hal_ms, d.stop_drain_rc,
            d.stop_kept_open, d.stop_final_slot, d.stop_elapsed_ms);
        JwLogf("HALT rings pre=0x%x/0x%x post=0x%x/0x%x ctrl=[%u/%u %u/%u %u/%u] ch=[%u/%u %u/%u %u/%u] totalMs=%llu",
            d.dxe_pre_ch_en, d.dxe_pre_csr, d.dxe_post_ch_en, d.dxe_post_csr,
            d.ctrl_loc_st, d.ctrl_rem_st, d.ctrl_loc_h, d.ctrl_loc_t, d.ctrl_rem_h, d.ctrl_rem_t,
            d.ch_loc_st, d.ch_rem_st, d.ch_loc_h, d.ch_loc_t, d.ch_rem_h, d.ch_rem_t,
            JwNowMs(NULL) - tHalt);
    }
    JwCleanup(a);
}
NDIS_STATUS JwPause(NDIS_HANDLE context, PNDIS_MINIPORT_PAUSE_PARAMETERS parameters)
{
    JW_ADAPTER *a = context;
    UNREFERENCED_PARAMETER(parameters);
    InterlockedExchange(&a->Paused, 1);
    a->PauseStartedMs = JwNowMs(a);
    InterlockedExchange(&a->CancelOperation, 1);
    InterlockedExchange(&a->PauseRequested, 1);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    return NDIS_STATUS_PENDING;
}
NDIS_STATUS JwRestart(NDIS_HANDLE context, PNDIS_MINIPORT_RESTART_PARAMETERS parameters)
{
    JW_ADAPTER *a = context;
    UNREFERENCED_PARAMETER(parameters);
    if (a->Shutdown || a->Halting || a->RadioFailed) return NDIS_STATUS_HARD_ERRORS;
    InterlockedExchange(&a->CancelOperation, 0);
    InterlockedExchange(&a->Paused, 0);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    return NDIS_STATUS_SUCCESS;
}
void JwPnpEvent(NDIS_HANDLE context, PNET_DEVICE_PNP_EVENT event)
{
    JW_ADAPTER *a = context;
    if (event->DevicePnPEvent == NdisDevicePnPEventSurpriseRemoved) {
        InterlockedExchange(&a->RadioFailed, 1);
        InterlockedExchange(&a->CancelOperation, 1);
        KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    }
}
void JwShutdown(NDIS_HANDLE context, NDIS_SHUTDOWN_ACTION action)
{
    JW_ADAPTER *a = context;
    UNREFERENCED_PARAMETER(action);
    JwLogSetEnabled(FALSE);
    InterlockedExchange(&a->Shutdown, 1);
    if (a->RadioInitialized) wcnss_radio_emergency_stop(a->Radio);
}
void JwUnload(PDRIVER_OBJECT object)
{ UNREFERENCED_PARAMETER(object); NdisMDeregisterMiniportDriver(JwDriverHandle); JwDriverHandle = NULL; }

NTSTATUS DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING registryPath)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS c;
    RtlZeroMemory(&c, sizeof(c));
    JwHeader(&c.Header, NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS,
        NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2,
        NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2);
    c.MajorNdisVersion = 6; c.MinorNdisVersion = 40;
    c.MajorDriverVersion = 0; c.MinorDriverVersion = 254;
    c.InitializeHandlerEx = JwInitialize; c.HaltHandlerEx = JwHalt;
    c.UnloadHandler = JwUnload; c.PauseHandler = JwPause; c.RestartHandler = JwRestart;
    c.OidRequestHandler = JwOidRequest; c.CancelOidRequestHandler = JwCancelOid;
    c.DirectOidRequestHandler = JwDirectOid; c.CancelDirectOidRequestHandler = JwCancelDirectOid;
    c.SendNetBufferListsHandler = JwSendNetBufferLists; c.CancelSendHandler = JwCancelSend;
    c.ReturnNetBufferListsHandler = JwReturnNetBufferLists;
    c.DevicePnPEventNotifyHandler = JwPnpEvent; c.ShutdownHandlerEx = JwShutdown;
    (void)g_RelocAnchor;
    return NdisMRegisterMiniportDriver(object, registryPath, NULL, &c, &JwDriverHandle);
}
