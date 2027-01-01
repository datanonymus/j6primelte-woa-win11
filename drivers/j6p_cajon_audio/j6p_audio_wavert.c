/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "arm64_portcls_compat.h"
#include "j6p_audio_render.h"

/* GUID instances */
static const GUID gGuidUnknown      = { STATIC_IID_IUnknown };
static const GUID gClsidWaveRT      = { STATIC_CLSID_PortWaveRT };
static const GUID gClsidTopology    = { STATIC_CLSID_PortTopology };
static const GUID gIidMiniport      = { STATIC_IID_IMiniport };
static const GUID gIidWaveRT        = { STATIC_IID_IMiniportWaveRT };
static const GUID gIidWaveRTStream  = { STATIC_IID_IMiniportWaveRTStream };
static const GUID gIidWaveRTNotify  = { STATIC_IID_IMiniportWaveRTStreamNotification };
static const GUID gIidTopology      = { STATIC_IID_IMiniportTopology };
static const GUID gIidPowerMgmt     = { STATIC_IID_IAdapterPowerManagement };

static const GUID gTypeAudio        = { STATIC_KSDATAFORMAT_TYPE_AUDIO };
static const GUID gSubPcm           = { STATIC_KSDATAFORMAT_SUBTYPE_PCM };
static const GUID gSpecWfx          = { STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX };
static const GUID gNodeSpeaker      = { STATIC_KSNODETYPE_SPEAKER };
static const GUID gPropPin          = { STATIC_KSPROPSETID_Pin };

/* Saved PortCls dispatch handlers for safe shutdown/remove teardown */
static PDRIVER_DISPATCH gOrigShutdown = NULL;
static PDRIVER_DISPATCH gOrigPnp      = NULL;
static PDEVICE_OBJECT   gAdapterDevice = NULL;
static BOOLEAN          gShutdownRegistered = FALSE;

static BOOLEAN SameGuid(const GUID *A, const GUID *B)
{
    return (BOOLEAN)(RtlCompareMemory(A, B, sizeof(GUID)) == sizeof(GUID));
}

/* -------------------------------------------------------------------------
 * WaveRT Pin Property Handler (KSPROPERTY_PIN_PROPOSEDATAFORMAT)
 * ------------------------------------------------------------------------- */
static BOOLEAN ValidFormat(PKSDATAFORMAT Format)
{
    if (!Format ||
        Format->FormatSize < sizeof(KSDATAFORMAT) + FIELD_OFFSET(WAVEFORMATEX, cbSize) ||
        !SameGuid(&Format->MajorFormat, &gTypeAudio) ||
        !SameGuid(&Format->SubFormat, &gSubPcm) ||
        !SameGuid(&Format->Specifier, &gSpecWfx))
        return FALSE;

    WAVEFORMATEX *Wfx = &((PKSDATAFORMAT_WAVEFORMATEX)Format)->WaveFormatEx;
    if (Wfx->nChannels != 2U || Wfx->nSamplesPerSec != 48000U ||
        Wfx->wBitsPerSample != 16U || Wfx->nBlockAlign != 4U ||
        Wfx->nAvgBytesPerSec != 192000U)
        return FALSE;

    if (Wfx->wFormatTag == WAVE_FORMAT_PCM)
        return TRUE;

    if (Format->FormatSize < sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE) ||
        Wfx->wFormatTag != WAVE_FORMAT_EXTENSIBLE || Wfx->cbSize < 22U)
        return FALSE;

    WAVEFORMATEXTENSIBLE *Ext = (WAVEFORMATEXTENSIBLE *)Wfx;
    return (BOOLEAN)(Ext->Samples.wValidBitsPerSample == 16U &&
                     SameGuid(&Ext->SubFormat, &gSubPcm));
}

static NTSTATUS ProposeFormat(PPCPROPERTY_REQUEST Req)
{
    if (Req->InstanceSize < sizeof(ULONG) || *(PULONG)Req->Instance != 0U)
        return STATUS_INVALID_PARAMETER;

    if (Req->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        if (Req->ValueSize < sizeof(ULONG))
            return STATUS_BUFFER_TOO_SMALL;
        *(PULONG)Req->Value = KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT;
        Req->ValueSize = sizeof(ULONG);
        return STATUS_SUCCESS;
    }

    PKSDATAFORMAT Format = (PKSDATAFORMAT)Req->Value;
    if (Req->ValueSize >= sizeof(KSDATAFORMAT)) {
        if (Format->FormatSize == sizeof(KSDATAFORMAT) &&
            SameGuid(&Format->MajorFormat, &gTypeAudio) &&
            SameGuid(&Format->SubFormat, &gSubPcm))
            return STATUS_SUCCESS;
        if (Format->FormatSize <= Req->ValueSize && ValidFormat(Format))
            return STATUS_SUCCESS;
    }
    return STATUS_NO_MATCH;
}

/* -------------------------------------------------------------------------
 * Filter Descriptors (WaveRT + Passthrough Topology, NodeCount = 0)
 * ------------------------------------------------------------------------- */
static const PCPROPERTY_ITEM gWaveProperties[] = {
    { &gPropPin, KSPROPERTY_PIN_PROPOSEDATAFORMAT,
      KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT, ProposeFormat }
};
static const PCAUTOMATION_TABLE gWaveAutomation = {
    sizeof(gWaveProperties[0]), RTL_NUMBER_OF(gWaveProperties), gWaveProperties,
    0, 0, NULL, 0, 0, NULL, 0
};

static KSDATARANGE_AUDIO gRenderRange = {
    { { sizeof(KSDATARANGE_AUDIO), 0, 4, 0,
        { STATIC_KSDATAFORMAT_TYPE_AUDIO },
        { STATIC_KSDATAFORMAT_SUBTYPE_PCM },
        { STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX } } },
    2, 16, 16, 48000, 48000
};
static KSDATARANGE gAnalogRange = {
    { sizeof(KSDATARANGE), 0, 0, 0,
      { STATIC_KSDATAFORMAT_TYPE_AUDIO },
      { STATIC_KSDATAFORMAT_SUBTYPE_ANALOG },
      { STATIC_KSDATAFORMAT_SPECIFIER_NONE } }
};

static PKSDATARANGE gWaveRanges[]   = { &gRenderRange.DataRange };
static PKSDATARANGE gBridgeRanges[] = { &gAnalogRange };

static const PCPIN_DESCRIPTOR gWavePins[] = {
    { 1, 1, 0, NULL,
      { 0, NULL, 0, NULL, 1, gWaveRanges, KSPIN_DATAFLOW_IN,
        KSPIN_COMMUNICATION_SINK, &gTypeAudio, NULL, { 0 } } },
    { 0, 0, 0, NULL,
      { 0, NULL, 0, NULL, 1, gBridgeRanges, KSPIN_DATAFLOW_OUT,
        KSPIN_COMMUNICATION_NONE, &gTypeAudio, NULL, { 0 } } }
};

static const PCPIN_DESCRIPTOR gTopologyPins[] = {
    { 0, 0, 0, NULL,
      { 0, NULL, 0, NULL, 1, gBridgeRanges, KSPIN_DATAFLOW_IN,
        KSPIN_COMMUNICATION_NONE, &gTypeAudio, NULL, { 0 } } },
    { 0, 0, 0, NULL,
      { 0, NULL, 0, NULL, 1, gBridgeRanges, KSPIN_DATAFLOW_OUT,
        KSPIN_COMMUNICATION_NONE, &gNodeSpeaker, NULL, { 0 } } }
};

static const PCCONNECTION_DESCRIPTOR gDirectConnections[] = {
    { PCFILTER_NODE, 0, PCFILTER_NODE, 1 }
};

static const GUID gWaveCategories[] = {
    { STATIC_KSCATEGORY_AUDIO },
    { STATIC_KSCATEGORY_RENDER },
    { STATIC_KSCATEGORY_REALTIME }
};

static const GUID gTopologyCategories[] = {
    { STATIC_KSCATEGORY_AUDIO },
    { STATIC_KSCATEGORY_TOPOLOGY }
};

static PCFILTER_DESCRIPTOR gWaveFilter = {
    0, &gWaveAutomation,
    sizeof(PCPIN_DESCRIPTOR), RTL_NUMBER_OF(gWavePins), gWavePins,
    sizeof(PCNODE_DESCRIPTOR), 0, NULL,
    RTL_NUMBER_OF(gDirectConnections), gDirectConnections,
    RTL_NUMBER_OF(gWaveCategories), gWaveCategories
};

static PCFILTER_DESCRIPTOR gTopologyFilter = {
    0, NULL,
    sizeof(PCPIN_DESCRIPTOR), RTL_NUMBER_OF(gTopologyPins), gTopologyPins,
    sizeof(PCNODE_DESCRIPTOR), 0, NULL,
    RTL_NUMBER_OF(gDirectConnections), gDirectConnections,
    RTL_NUMBER_OF(gTopologyCategories), gTopologyCategories
};

/* -------------------------------------------------------------------------
 * WaveRT Stream Implementation
 * ------------------------------------------------------------------------- */
#define J6P_MAX_NOTIFY_EVENTS 4U

typedef struct {
    IMiniportWaveRTStreamNotification Interface;
    volatile LONG                     References;
    PPORTWAVERTSTREAM                 Port;
    PMDL                              Mdl;
    HANDLE                            Worker;
    volatile LONG                     WorkerRunning;
    volatile LONG                     WorkerStatus;
    KSPIN_LOCK                        NotificationLock;
    PKEVENT                           NotifyEvents[J6P_MAX_NOTIFY_EVENTS];
    ULONG                             NotificationBytes;
    J6P_RENDER                        Render;
} STREAM;

static volatile LONG gActiveStreamFlag = 0;
static STREAM       *gActiveStream     = NULL;
static KMUTEX        gStreamMutex; /* KMUTEX keeps SetState/StopWorker at PASSIVE_LEVEL */

static VOID StopWorkerInternal(STREAM *Stream)
{
    if (!Stream || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;

    HANDLE Worker = NULL;
    KeWaitForSingleObject(&gStreamMutex, Executive, KernelMode, FALSE, NULL);
    Worker = Stream->Worker;
    Stream->Worker = NULL;
    KeReleaseMutex(&gStreamMutex, FALSE);

    if (Worker) {
        KeSetEvent(&Stream->Render.Stop, IO_NO_INCREMENT, FALSE);
        ZwWaitForSingleObject(Worker, FALSE, NULL);
        ZwClose(Worker);
    }
}

VOID J6pAudioStopActiveStream(VOID)
{
    STREAM *Stream = __atomic_load_n(&gActiveStream, __ATOMIC_ACQUIRE);
    if (!Stream)
        return;
    KeSetEvent(&Stream->Render.Stop, IO_NO_INCREMENT, FALSE);
    if (KeGetCurrentIrql() == PASSIVE_LEVEL)
        StopWorkerInternal(Stream);
}

static ULONG STDMETHODCALLTYPE StreamAddRef(IMiniportWaveRTStreamNotification *Self)
{
    STREAM *Stream = (STREAM *)Self;
    return (ULONG)__atomic_add_fetch(&Stream->References, 1L, __ATOMIC_ACQ_REL);
}

static VOID STDMETHODCALLTYPE FreeBuffer(IMiniportWaveRTStreamNotification *Self, PMDL Mdl, ULONG Bytes)
{
    UNREFERENCED_PARAMETER(Bytes);
    STREAM *Stream = (STREAM *)Self;
    if (!Mdl || Mdl != Stream->Mdl)
        return;
    StopWorkerInternal(Stream);
    {
        KIRQL Irql;
        KeAcquireSpinLock(&Stream->NotificationLock, &Irql);
        for (ULONG I = 0; I < J6P_MAX_NOTIFY_EVENTS; ++I)
            Stream->NotifyEvents[I] = NULL;
        KeReleaseSpinLock(&Stream->NotificationLock, Irql);
    }
    Stream->Port->lpVtbl->UnmapAllocatedPages(Stream->Port, (PVOID)Stream->Render.Ring, Mdl);
    Stream->Port->lpVtbl->FreePagesFromMdl(Stream->Port, Mdl);
    Stream->Render.Ring = NULL;
    Stream->Render.Size = 0U;
    Stream->NotificationBytes = 0U;
    Stream->Mdl = NULL;
}

static ULONG STDMETHODCALLTYPE StreamRelease(IMiniportWaveRTStreamNotification *Self)
{
    STREAM *Stream = (STREAM *)Self;
    LONG Refs = __atomic_sub_fetch(&Stream->References, 1L, __ATOMIC_ACQ_REL);
    if (Refs == 0) {
        FreeBuffer(Self, Stream->Mdl, Stream->Render.Size);
        {
            KIRQL Irql;
            KeAcquireSpinLock(&Stream->NotificationLock, &Irql);
            for (ULONG I = 0; I < J6P_MAX_NOTIFY_EVENTS; ++I)
                Stream->NotifyEvents[I] = NULL;
            KeReleaseSpinLock(&Stream->NotificationLock, Irql);
        }
        __atomic_store_n(&gActiveStream, NULL, __ATOMIC_RELEASE);
        J6pAudioNoteStreamClose();
        Stream->Port->lpVtbl->Release(Stream->Port);
        ExFreePoolWithTag(Stream, 'StrJ');
        __atomic_store_n(&gActiveStreamFlag, 0L, __ATOMIC_RELEASE);
    }
    return (ULONG)Refs;
}

static NTSTATUS STDMETHODCALLTYPE StreamQuery(IMiniportWaveRTStreamNotification *Self, REFIID Iid, PVOID *Result)
{
    *Result = NULL;
    if (!SameGuid(Iid, &gGuidUnknown) &&
        !SameGuid(Iid, &gIidWaveRTStream) &&
        !SameGuid(Iid, &gIidWaveRTNotify))
        return STATUS_NOINTERFACE;
    *Result = Self;
    StreamAddRef(Self);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE SetFormat(IMiniportWaveRTStreamNotification *Self, PKSDATAFORMAT Format)
{
    UNREFERENCED_PARAMETER(Self);
    return ValidFormat(Format) ? STATUS_SUCCESS : STATUS_NO_MATCH;
}

static VOID NTAPI RenderWorker(PVOID Context)
{
    STREAM *Stream = (STREAM *)Context;
    /* Raise above normal UI/Wi-Fi threads to avoid starving the 60 ms DSP pipeline */
    (VOID)KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
    NTSTATUS Status = J6pAudioRenderPcm(&Stream->Render);
    __atomic_store_n(&Stream->WorkerStatus, Status, __ATOMIC_RELEASE);
    __atomic_store_n(&Stream->WorkerRunning, 0L, __ATOMIC_RELEASE);
    PsTerminateSystemThread(Status);
}

static NTSTATUS STDMETHODCALLTYPE SetState(IMiniportWaveRTStreamNotification *Self, KSSTATE State)
{
    STREAM *Stream = (STREAM *)Self;
    if (State != KSSTATE_RUN) {
        StopWorkerInternal(Stream);
        if (State == KSSTATE_STOP) {
            if (Stream->Render.Ring && Stream->Render.Size)
                RtlZeroMemory(Stream->Render.Ring, Stream->Render.Size);
            KIRQL Irql;
            KeAcquireSpinLock(&Stream->Render.PosLock, &Irql);
            Stream->Render.Position = 0U;
            Stream->Render.WritePosition = 0U;
            Stream->Render.PeriodStartHns = 0ULL;
            Stream->Render.Streaming = FALSE;
            KeReleaseSpinLock(&Stream->Render.PosLock, Irql);
            __atomic_store_n(&Stream->WorkerStatus, STATUS_SUCCESS, __ATOMIC_RELEASE);
        }
        return STATUS_SUCCESS;
    }

    if (!Stream->Mdl)
        return STATUS_INVALID_DEVICE_STATE;

    KeWaitForSingleObject(&gStreamMutex, Executive, KernelMode, FALSE, NULL);
    if (Stream->Worker) {
        if (__atomic_load_n(&Stream->WorkerRunning, __ATOMIC_ACQUIRE) != 0L) {
            KeReleaseMutex(&gStreamMutex, FALSE);
            return STATUS_SUCCESS;
        }
        /* Reap exited worker handle so same-stream RUN always restarts cleanly */
        HANDLE DeadWorker = Stream->Worker;
        Stream->Worker = NULL;
        KeReleaseMutex(&gStreamMutex, FALSE);
        ZwWaitForSingleObject(DeadWorker, FALSE, NULL);
        ZwClose(DeadWorker);
        KeWaitForSingleObject(&gStreamMutex, Executive, KernelMode, FALSE, NULL);
    }
    OBJECT_ATTRIBUTES Oa;
    InitializeObjectAttributes(&Oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    KeClearEvent(&Stream->Render.Stop);
    __atomic_store_n(&Stream->WorkerStatus, STATUS_SUCCESS, __ATOMIC_RELEASE);
    __atomic_store_n(&Stream->WorkerRunning, 1L, __ATOMIC_RELEASE);
    HANDLE Worker = NULL;
    NTSTATUS Status = PsCreateSystemThread(&Worker, SYNCHRONIZE, &Oa, NULL, NULL, RenderWorker, Stream);
    if (NT_SUCCESS(Status))
        Stream->Worker = Worker;
    else
        __atomic_store_n(&Stream->WorkerRunning, 0L, __ATOMIC_RELEASE);
    KeReleaseMutex(&gStreamMutex, FALSE);

    if (!NT_SUCCESS(Status))
        J6pAudioDiagLog("THREAD_FAIL", Status, "PsCreateSystemThread");
    return Status;
}

static NTSTATUS STDMETHODCALLTYPE GetPosition(IMiniportWaveRTStreamNotification *Self, PKSAUDIO_POSITION Pos)
{
    STREAM *Stream = (STREAM *)Self;
    ULONGLONG Counter = 0ULL;
    ULONG PlayOff, WriteOff, RingSize;
    ULONGLONG StartHns, NowHns = 0ULL;
    BOOLEAN Streaming;
    KIRQL Irql;

    KeAcquireSpinLock(&Stream->Render.PosLock, &Irql);
    PlayOff   = Stream->Render.Position;
    WriteOff  = Stream->Render.WritePosition;
    RingSize  = Stream->Render.Size;
    StartHns  = Stream->Render.PeriodStartHns;
    Streaming = Stream->Render.Streaming;
    if (Streaming && RingSize >= J6P_AUDIO_PERIOD_BYTES && StartHns != 0ULL)
        NowHns = KeQueryInterruptTimePrecise(&Counter);
    KeReleaseSpinLock(&Stream->Render.PosLock, Irql);

    if (Streaming && RingSize >= J6P_AUDIO_PERIOD_BYTES && StartHns != 0ULL && NowHns > StartHns) {
        ULONGLONG ElapsedHns = NowHns - StartHns;
        ULONGLONG Delta = (ElapsedHns * 12ULL) / 625ULL;
        const ULONGLONG MaxDelta = (ULONGLONG)(J6P_AUDIO_PERIOD_BYTES - 4U);
        if (Delta > MaxDelta)
            Delta = MaxDelta;
        Delta &= ~3ULL;
        PlayOff += (ULONG)Delta;
        if (PlayOff >= RingSize)
            PlayOff -= RingSize;
    }

    Pos->PlayOffset  = PlayOff;
    Pos->WriteOffset = WriteOff;
    J6pAudioNoteGetPosition(PlayOff, WriteOff);
    return (NTSTATUS)__atomic_load_n(&Stream->WorkerStatus, __ATOMIC_ACQUIRE);
}

static NTSTATUS AllocateRing(STREAM *Stream, ULONG Requested, ULONG Periods, ULONG AllocMode,
                             PMDL *Mdl, ULONG *Actual, ULONG *Offset, MEMORY_CACHING_TYPE *Cache)
{
    if (Stream->Mdl || Requested > 192000U) {
        J6pAudioDiagLogFmt("ALLOC_RING", STATUS_INVALID_PARAMETER,
            "mdl=%p req=%u per=%u mode=%u", Stream->Mdl, Requested, Periods, AllocMode);
        return STATUS_INVALID_PARAMETER;
    }
    ULONG RawRequested = Requested;
    ULONG Blocks = (Requested + J6P_AUDIO_PERIOD_BYTES - 1U) / J6P_AUDIO_PERIOD_BYTES;
    const ULONG MinBlocks = (AllocMode == 1U)
        ? (J6P_AUDIO_QUEUED_PERIODS * 2U)
        : (2U * (J6P_AUDIO_QUEUED_PERIODS + 2U));
    if (Blocks < MinBlocks)
        Blocks = MinBlocks;
    if (Periods == 2U)
        Blocks = (Blocks + 1U) & ~1U;

    ULONG Bytes = Blocks * J6P_AUDIO_PERIOD_BYTES;
    PHYSICAL_ADDRESS High;
    High.QuadPart = MAXULONG;
    PMDL Pages = Stream->Port->lpVtbl->AllocatePagesForMdl(Stream->Port, High, Bytes);
    if (!Pages) {
        J6pAudioDiagLogFmt("ALLOC_RING", STATUS_INSUFFICIENT_RESOURCES,
            "AllocatePagesForMdl bytes=%u req=%u mode=%u", Bytes, RawRequested, AllocMode);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    PVOID Ring = Stream->Port->lpVtbl->MapAllocatedPages(Stream->Port, Pages, MmCached);
    if (!Ring) {
        J6pAudioDiagLogFmt("ALLOC_RING", STATUS_INSUFFICIENT_RESOURCES,
            "MapAllocatedPages bytes=%u req=%u mode=%u", Bytes, RawRequested, AllocMode);
        Stream->Port->lpVtbl->FreePagesFromMdl(Stream->Port, Pages);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(Ring, Bytes);
    Stream->Mdl = Pages;
    Stream->Render.Ring = (PUCHAR)Ring;
    Stream->Render.Size = Bytes;
    {
        KIRQL Irql;
        KeAcquireSpinLock(&Stream->Render.PosLock, &Irql);
        Stream->Render.Position = 0U;
        Stream->Render.WritePosition = 0U;
        Stream->Render.PeriodStartHns = 0ULL;
        Stream->Render.Streaming = FALSE;
        KeReleaseSpinLock(&Stream->Render.PosLock, Irql);
    }
    *Mdl = Pages;
    *Actual = Bytes;
    *Offset = 0U;
    *Cache = MmCached;
    J6pAudioNoteAlloc(RawRequested, Bytes, Periods, AllocMode);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE AllocateBuffer(IMiniportWaveRTStreamNotification *Self, ULONG Requested,
    PMDL *Mdl, ULONG *Actual, ULONG *Offset, MEMORY_CACHING_TYPE *Cache)
{
    return AllocateRing((STREAM *)Self, Requested, 0U, 1U, Mdl, Actual, Offset, Cache);
}

static NTSTATUS STDMETHODCALLTYPE AllocateWithNotification(IMiniportWaveRTStreamNotification *Self,
    ULONG Count, ULONG Requested, PMDL *Mdl, ULONG *Actual, ULONG *Offset, MEMORY_CACHING_TYPE *Cache)
{
    if (Count != 1U && Count != 2U)
        return STATUS_INVALID_PARAMETER;
    STREAM *Stream = (STREAM *)Self;
    NTSTATUS Status = AllocateRing(Stream, Requested, Count, 2U, Mdl, Actual, Offset, Cache);
    if (NT_SUCCESS(Status))
        Stream->NotificationBytes = (Count == 2U) ? (*Actual / 2U) : *Actual;
    return Status;
}

static NTSTATUS STDMETHODCALLTYPE RegisterNotification(IMiniportWaveRTStreamNotification *Self, PKEVENT Event)
{
    STREAM *Stream = (STREAM *)Self;
    if (!Event)
        return STATUS_INVALID_PARAMETER;
    KIRQL Irql;
    NTSTATUS Status = STATUS_DEVICE_BUSY;
    KeAcquireSpinLock(&Stream->NotificationLock, &Irql);
    for (ULONG I = 0; I < J6P_MAX_NOTIFY_EVENTS; ++I) {
        if (Stream->NotifyEvents[I] == Event) {
            Status = STATUS_SUCCESS;
            break;
        }
    }
    if (Status != STATUS_SUCCESS) {
        for (ULONG I = 0; I < J6P_MAX_NOTIFY_EVENTS; ++I) {
            if (!Stream->NotifyEvents[I]) {
                Stream->NotifyEvents[I] = Event;
                Status = STATUS_SUCCESS;
                break;
            }
        }
    }
    KeReleaseSpinLock(&Stream->NotificationLock, Irql);
    if (!NT_SUCCESS(Status))
        J6pAudioNoteRegNotifBusy();
    return Status;
}

static NTSTATUS STDMETHODCALLTYPE UnregisterNotification(IMiniportWaveRTStreamNotification *Self, PKEVENT Event)
{
    STREAM *Stream = (STREAM *)Self;
    KIRQL Irql;
    NTSTATUS Status = STATUS_NOT_FOUND;
    KeAcquireSpinLock(&Stream->NotificationLock, &Irql);
    for (ULONG I = 0; I < J6P_MAX_NOTIFY_EVENTS; ++I) {
        if (Stream->NotifyEvents[I] == Event) {
            Stream->NotifyEvents[I] = NULL;
            Status = STATUS_SUCCESS;
            break;
        }
    }
    KeReleaseSpinLock(&Stream->NotificationLock, Irql);
    return Status;
}

static VOID PeriodComplete(PVOID Context, ULONG Position)
{
    STREAM *Stream = (STREAM *)Context;
    if (!Stream->NotificationBytes || (Position && Position != Stream->NotificationBytes))
        return;
    KIRQL Irql;
    KeAcquireSpinLock(&Stream->NotificationLock, &Irql);
    for (ULONG I = 0; I < J6P_MAX_NOTIFY_EVENTS; ++I) {
        if (Stream->NotifyEvents[I]) {
            KeSetEvent(Stream->NotifyEvents[I], IO_NO_INCREMENT, FALSE);
            J6pAudioNoteNotify();
        }
    }
    KeReleaseSpinLock(&Stream->NotificationLock, Irql);
}

static VOID STDMETHODCALLTYPE GetLatency(IMiniportWaveRTStreamNotification *Self, PKSRTAUDIO_HWLATENCY Latency)
{
    UNREFERENCED_PARAMETER(Self);
    Latency->FifoSize     = J6P_AUDIO_QUEUED_PERIODS * J6P_AUDIO_PERIOD_BYTES;
    Latency->ChipsetDelay = 0U;
    Latency->CodecDelay   = 0U;
}

static NTSTATUS STDMETHODCALLTYPE NoRegister(IMiniportWaveRTStreamNotification *Self, PKSRTAUDIO_HWREGISTER Reg)
{
    UNREFERENCED_PARAMETER(Self);
    UNREFERENCED_PARAMETER(Reg);
    return STATUS_NOT_SUPPORTED;
}

static const IMiniportWaveRTStreamNotificationVtbl gStreamVtbl = {
    StreamQuery, StreamAddRef, StreamRelease, SetFormat, SetState, GetPosition,
    AllocateBuffer, FreeBuffer, GetLatency, NoRegister, NoRegister,
    AllocateWithNotification, FreeBuffer, RegisterNotification, UnregisterNotification
};

/* -------------------------------------------------------------------------
 * WaveRT & Topology Miniports
 * ------------------------------------------------------------------------- */
static NTSTATUS STDMETHODCALLTYPE NewStream(IMiniportWaveRT *Self, PMINIPORTWAVERTSTREAM *Result,
    PPORTWAVERTSTREAM Port, ULONG Pin, BOOLEAN Capture, PKSDATAFORMAT Format)
{
    UNREFERENCED_PARAMETER(Self);
    *Result = NULL;
    if (Pin != 0U || Capture || !ValidFormat(Format))
        return STATUS_NO_MATCH;

    LONG Expected = 0L;
    if (!__atomic_compare_exchange_n(&gActiveStreamFlag, &Expected, 1L, FALSE,
                                      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return STATUS_DEVICE_BUSY;

    STREAM *Stream = (STREAM *)ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*Stream), 'StrJ');
    if (!Stream) {
        __atomic_store_n(&gActiveStreamFlag, 0L, __ATOMIC_RELEASE);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(Stream, sizeof(*Stream));
    Stream->Interface.lpVtbl = &gStreamVtbl;
    Stream->References = 1L;
    Stream->Port = Port;
    Port->lpVtbl->AddRef(Port);
    KeInitializeEvent(&Stream->Render.Stop, NotificationEvent, FALSE);
    KeInitializeSpinLock(&Stream->NotificationLock);
    KeInitializeSpinLock(&Stream->Render.PosLock);
    Stream->Render.PeriodComplete = PeriodComplete;
    Stream->Render.Context = Stream;

    __atomic_store_n(&gActiveStream, Stream, __ATOMIC_RELEASE);
    J6pAudioNoteStreamOpen();
    *Result = (PMINIPORTWAVERTSTREAM)&Stream->Interface;
    return STATUS_SUCCESS;
}

static ULONG STDMETHODCALLTYPE StaticAddRef(PVOID Self)
{
    UNREFERENCED_PARAMETER(Self);
    return 1U;
}

static NTSTATUS STDMETHODCALLTYPE WaveQuery(IMiniportWaveRT *Self, REFIID Iid, PVOID *Result)
{
    *Result = NULL;
    if (!SameGuid(Iid, &gGuidUnknown) && !SameGuid(Iid, &gIidMiniport) && !SameGuid(Iid, &gIidWaveRT))
        return STATUS_NOINTERFACE;
    *Result = Self;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopologyQuery(IMiniportTopology *Self, REFIID Iid, PVOID *Result)
{
    *Result = NULL;
    if (!SameGuid(Iid, &gGuidUnknown) && !SameGuid(Iid, &gIidMiniport) && !SameGuid(Iid, &gIidTopology))
        return STATUS_NOINTERFACE;
    *Result = Self;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE WaveDesc(IMiniportWaveRT *Self, PPCFILTER_DESCRIPTOR *Result)
{
    UNREFERENCED_PARAMETER(Self);
    *Result = &gWaveFilter;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopologyDesc(IMiniportTopology *Self, PPCFILTER_DESCRIPTOR *Result)
{
    UNREFERENCED_PARAMETER(Self);
    *Result = &gTopologyFilter;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE WaveIntersect(IMiniportWaveRT *Self, ULONG Pin, PKSDATARANGE Input,
    PKSDATARANGE Matching, ULONG OutputSize, PVOID Output, PULONG Required)
{
    UNREFERENCED_PARAMETER(Self);
    UNREFERENCED_PARAMETER(Matching);
    if (Pin != 0U || !SameGuid(&Input->Specifier, &gSpecWfx))
        return STATUS_NOT_IMPLEMENTED;
    if (Input->FormatSize < sizeof(KSDATARANGE_AUDIO))
        return STATUS_NO_MATCH;
    const KSDATARANGE_AUDIO *Range = (const KSDATARANGE_AUDIO *)Input;
    if (Range->MaximumChannels < 2U || Range->MinimumBitsPerSample > 16U ||
        Range->MaximumBitsPerSample < 16U || Range->MinimumSampleFrequency > 48000U ||
        Range->MaximumSampleFrequency < 48000U)
        return STATUS_NO_MATCH;
    *Required = sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE);
    if (!OutputSize)
        return STATUS_BUFFER_OVERFLOW;
    if (OutputSize < *Required)
        return STATUS_BUFFER_TOO_SMALL;

    PKSDATAFORMAT Header = (PKSDATAFORMAT)Output;
    WAVEFORMATEXTENSIBLE *Format = (WAVEFORMATEXTENSIBLE *)(Header + 1);
    RtlZeroMemory(Output, *Required);
    *Header = gRenderRange.DataRange;
    Header->FormatSize = *Required;
    Format->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    Format->Format.nChannels = 2U;
    Format->Format.nSamplesPerSec = 48000U;
    Format->Format.nAvgBytesPerSec = 192000U;
    Format->Format.nBlockAlign = 4U;
    Format->Format.wBitsPerSample = 16U;
    Format->Format.cbSize = 22U;
    Format->Samples.wValidBitsPerSample = 16U;
    Format->dwChannelMask = KSAUDIO_SPEAKER_STEREO;
    Format->SubFormat = gSubPcm;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopoIntersect(IMiniportTopology *Self, ULONG Pin,
    PKSDATARANGE Input, PKSDATARANGE Matching, ULONG Size, PVOID Output, PULONG Required)
{
    UNREFERENCED_PARAMETER(Self); UNREFERENCED_PARAMETER(Pin); UNREFERENCED_PARAMETER(Input);
    UNREFERENCED_PARAMETER(Matching); UNREFERENCED_PARAMETER(Size);
    UNREFERENCED_PARAMETER(Output); UNREFERENCED_PARAMETER(Required);
    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS STDMETHODCALLTYPE WaveInit(IMiniportWaveRT *Self, PUNKNOWN Adapter,
    PRESOURCELIST Resources, PPORTWAVERT Port)
{
    UNREFERENCED_PARAMETER(Self); UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(Resources); UNREFERENCED_PARAMETER(Port);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopoInit(IMiniportTopology *Self, PUNKNOWN Adapter,
    PRESOURCELIST Resources, PPORTTOPOLOGY Port)
{
    UNREFERENCED_PARAMETER(Self); UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(Resources); UNREFERENCED_PARAMETER(Port);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE DescribeDma(IMiniportWaveRT *Self, PDEVICE_DESCRIPTION Desc)
{
    UNREFERENCED_PARAMETER(Self);
    RtlZeroMemory(Desc, sizeof(*Desc));
    Desc->Version = DEVICE_DESCRIPTION_VERSION;
    Desc->Master = TRUE;
    Desc->ScatterGather = TRUE;
    Desc->Dma32BitAddresses = TRUE;
    Desc->InterfaceType = Internal;
    Desc->MaximumLength = 192000U;
    return STATUS_SUCCESS;
}

static const IMiniportWaveRTVtbl gWaveVtbl = {
    WaveQuery,
    (ULONG (*)(IMiniportWaveRT *))StaticAddRef,
    (ULONG (*)(IMiniportWaveRT *))StaticAddRef,
    WaveDesc, WaveIntersect, WaveInit, NewStream, DescribeDma
};
static const IMiniportTopologyVtbl gTopoVtbl = {
    TopologyQuery,
    (ULONG (*)(IMiniportTopology *))StaticAddRef,
    (ULONG (*)(IMiniportTopology *))StaticAddRef,
    TopologyDesc, TopoIntersect, TopoInit
};

static IMiniportWaveRT   gWaveMiniport = { &gWaveVtbl };
static IMiniportTopology gTopoMiniport = { &gTopoVtbl };

/* -------------------------------------------------------------------------
 * IAdapterPowerManagement (Safe D3 / Sleep / Shutdown Teardown)
 * ------------------------------------------------------------------------- */
static NTSTATUS STDMETHODCALLTYPE PowerQuery(IAdapterPowerManagement *Self, REFIID Iid, PVOID *Result)
{
    *Result = NULL;
    if (!SameGuid(Iid, &gGuidUnknown) && !SameGuid(Iid, &gIidPowerMgmt))
        return STATUS_NOINTERFACE;
    *Result = Self;
    return STATUS_SUCCESS;
}

static VOID STDMETHODCALLTYPE PowerChangeState(IAdapterPowerManagement *Self, POWER_STATE NewState)
{
    UNREFERENCED_PARAMETER(Self);
    if (NewState.DeviceState >= PowerDeviceD3) {
        J6pAudioNotePowerD3();
        J6pAudioDiagLogFmt("POWER_D3", STATUS_SUCCESS, "state=%u", NewState.DeviceState);
        J6pAudioStopActiveStream();
        J6pAudioCloseTransport();
    } else if (NewState.DeviceState == PowerDeviceD0) {
        J6pAudioDiagLog("POWER_D0", STATUS_SUCCESS, "active");
    }
}

static NTSTATUS STDMETHODCALLTYPE QueryPowerChangeState(IAdapterPowerManagement *Self, POWER_STATE NewState)
{
    UNREFERENCED_PARAMETER(Self);
    UNREFERENCED_PARAMETER(NewState);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE QueryDeviceCaps(IAdapterPowerManagement *Self, PDEVICE_CAPABILITIES Caps)
{
    UNREFERENCED_PARAMETER(Self);
    UNREFERENCED_PARAMETER(Caps);
    return STATUS_NOT_SUPPORTED;
}

static const IAdapterPowerManagementVtbl gPowerVtbl = {
    PowerQuery,
    (ULONG (*)(IAdapterPowerManagement *))StaticAddRef,
    (ULONG (*)(IAdapterPowerManagement *))StaticAddRef,
    PowerChangeState, QueryPowerChangeState, QueryDeviceCaps
};
static IAdapterPowerManagement gPowerMgmt = { &gPowerVtbl };

/* -------------------------------------------------------------------------
 * Driver Dispatch Hooks (IRP_MJ_SHUTDOWN + IRP_MJ_PNP Stop/Remove)
 * ------------------------------------------------------------------------- */
static NTSTATUS NTAPI DispatchShutdown(PDEVICE_OBJECT Device, PIRP Irp)
{
    J6pAudioDiagLog("IRP_SHUTDOWN", STATUS_SUCCESS, "stopping stream & closing SMD");
    J6pAudioStopActiveStream();
    J6pAudioCloseTransport();
    if (gOrigShutdown)
        return gOrigShutdown(Device, Irp);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI DispatchPnp(PDEVICE_OBJECT Device, PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    if (Stack->MinorFunction == IRP_MN_STOP_DEVICE ||
        Stack->MinorFunction == IRP_MN_REMOVE_DEVICE ||
        Stack->MinorFunction == IRP_MN_SURPRISE_REMOVAL) {
        J6pAudioDiagLogFmt("IRP_PNP_STOP", STATUS_SUCCESS, "minor=0x%x", Stack->MinorFunction);
        J6pAudioStopActiveStream();
        J6pAudioCloseTransport();
        if (Stack->MinorFunction == IRP_MN_REMOVE_DEVICE) {
            if (gShutdownRegistered && gAdapterDevice) {
                IoUnregisterShutdownNotification(gAdapterDevice);
                gShutdownRegistered = FALSE;
            }
            gAdapterDevice = NULL;
            J6pAudioCleanupHandoff();
        }
    }
    if (gOrigPnp)
        return gOrigPnp(Device, Irp);
    return PcDispatchIrp(Device, Irp);
}

/* -------------------------------------------------------------------------
 * PortCls Registration & Entry Point
 * ------------------------------------------------------------------------- */
static NTSTATUS RegisterPort(PDEVICE_OBJECT Device, PIRP Irp, PRESOURCELIST Resources,
                             const GUID *ClassId, PUNKNOWN Miniport, PCWSTR Name, PPORT *Port)
{
    NTSTATUS Status = PcNewPort(Port, ClassId);
    if (!NT_SUCCESS(Status))
        return Status;
    Status = (*Port)->lpVtbl->Init(*Port, Device, Irp, Miniport, NULL, Resources);
    if (NT_SUCCESS(Status))
        Status = PcRegisterSubdevice(Device, (PWSTR)Name, (PUNKNOWN)*Port);
    return Status;
}

static NTSTATUS NTAPI StartDevice(PDEVICE_OBJECT Device, PIRP Irp, PRESOURCELIST Resources)
{
    NTSTATUS Status = J6pAudioInitHandoff();
    if (!NT_SUCCESS(Status))
        return Status;

    PPORT Wave = NULL, Topology = NULL;
    Status = RegisterPort(Device, Irp, Resources, &gClsidTopology,
                          (PUNKNOWN)&gTopoMiniport, (PCWSTR)L"Topology", &Topology);
    if (NT_SUCCESS(Status))
        Status = RegisterPort(Device, Irp, Resources, &gClsidWaveRT,
                              (PUNKNOWN)&gWaveMiniport, (PCWSTR)L"Wave", &Wave);
    if (NT_SUCCESS(Status))
        Status = PcRegisterPhysicalConnection(Device, (PUNKNOWN)Wave, 1U, (PUNKNOWN)Topology, 0U);
    if (NT_SUCCESS(Status))
        (VOID)PcRegisterAdapterPowerManagement((PUNKNOWN)&gPowerMgmt, Device);
    if (NT_SUCCESS(Status) && !gShutdownRegistered) {
        if (NT_SUCCESS(IoRegisterShutdownNotification(Device))) {
            gShutdownRegistered = TRUE;
            gAdapterDevice = Device;
        }
    }
    if (Wave)     Wave->lpVtbl->Release(Wave);
    if (Topology) Topology->lpVtbl->Release(Topology);

    J6pAudioDiagLog("START_DEVICE", Status, NT_SUCCESS(Status) ? "Wave+Topology ready" : "register failed");
    return Status;
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Driver, PDEVICE_OBJECT Pdo)
{
    return PcAddAdapterDevice(Driver, Pdo, StartDevice, 2U, 0U);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING Registry)
{
    KeInitializeMutex(&gStreamMutex, 0U);
    J6pAudioInitGlobals();
    NTSTATUS Status = PcInitializeAdapterDriver(Driver, Registry, AddDevice);
    if (NT_SUCCESS(Status)) {
        gOrigShutdown = Driver->MajorFunction[IRP_MJ_SHUTDOWN];
        gOrigPnp      = Driver->MajorFunction[IRP_MJ_PNP];
        Driver->MajorFunction[IRP_MJ_SHUTDOWN] = DispatchShutdown;
        Driver->MajorFunction[IRP_MJ_PNP]      = DispatchPnp;
    }
    return Status;
}
