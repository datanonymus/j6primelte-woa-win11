#ifndef _ARM64_PORTCLS_COMPAT_H_
#define _ARM64_PORTCLS_COMPAT_H_

/*
 * Self-contained pure C11 (CINTERFACE) PortCls / KS / KSMedia ARM64 ABI header.
 * Verified 1-to-1 against WDK ARM64 headers in:
 *   tools/wdk_arm64/Include/{km/portcls.h, shared/ks.h, shared/ksmedia.h, shared/mmreg.h}
 * Target: Windows 11 21H2 (22000.318) ARM64 portcls.sys.
 */

#include "arm64_wdm_compat.h"

#ifndef STDMETHODCALLTYPE
#define STDMETHODCALLTYPE
#endif

typedef const GUID *REFIID;
typedef const GUID *REFCLSID;

/* KS / Audio constants */
#define KSFILTER_NODE               ((ULONG)-1)
#define PCFILTER_NODE               KSFILTER_NODE

#define KSPIN_DATAFLOW_IN           1U
#define KSPIN_DATAFLOW_OUT          2U
typedef ULONG KSPIN_DATAFLOW;

#define KSPIN_COMMUNICATION_NONE    0U
#define KSPIN_COMMUNICATION_SINK    1U
#define KSPIN_COMMUNICATION_SOURCE  2U
#define KSPIN_COMMUNICATION_BOTH    3U
#define KSPIN_COMMUNICATION_BRIDGE  4U
typedef ULONG KSPIN_COMMUNICATION;

typedef enum _KSSTATE {
    KSSTATE_STOP    = 0,
    KSSTATE_ACQUIRE = 1,
    KSSTATE_PAUSE   = 2,
    KSSTATE_RUN     = 3
} KSSTATE, *PKSSTATE;

#define KSPROPERTY_TYPE_GET                 0x00000001UL
#define KSPROPERTY_TYPE_SET                 0x00000002UL
#define KSPROPERTY_TYPE_BASICSUPPORT        0x00000200UL
#define KSPROPERTY_TYPE_ALL                 (KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT)
#define KSPROPERTY_TYPE_TOPOLOGY            0x10000000UL

#define KSPROPERTY_MEMBER_RANGES            0x00000001UL
#define KSPROPERTY_MEMBER_STEPPEDRANGES     0x00000002UL
#define KSPROPERTY_MEMBER_VALUES            0x00000003UL

#define KSPROPERTY_MEMBER_FLAG_DEFAULT                      0x00000001UL
#define KSPROPERTY_MEMBER_FLAG_BASICSUPPORT_MULTICHANNEL    0x00000002UL
#define KSPROPERTY_MEMBER_FLAG_BASICSUPPORT_UNIFORM         0x00000004UL

#define KSPROPERTY_PIN_PROPOSEDATAFORMAT    14UL

#define KSPROPERTY_AUDIO_VOLUMELEVEL        4UL
#define KSPROPERTY_AUDIO_MUTE               13UL
#define KSPROPERTY_AUDIO_CPU_RESOURCES      33UL

#define KSAUDIO_CPU_RESOURCES_NOT_HOST_CPU  0x00000000UL
#define KSAUDIO_CPU_RESOURCES_HOST_CPU      0x7FFFFFFFUL

#define VT_I4                               3UL
#define VT_BOOL                             11UL
#define VT_UI4                              19UL

#define WAVE_FORMAT_PCM                     0x0001U
#define WAVE_FORMAT_EXTENSIBLE              0xFFFEU
#define SPEAKER_FRONT_LEFT                  0x1UL
#define SPEAKER_FRONT_RIGHT                 0x2UL
#define KSAUDIO_SPEAKER_STEREO              (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)

/* GUID initializers verified against WDK portcls.h / ks.h / ksmedia.h */
#define STATIC_IID_IUnknown \
    0x00000000L, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 }
#define STATIC_CLSID_PortWaveRT \
    0xCC9BE57AL, 0xEB9E, 0x42B4, { 0x94, 0xFC, 0x0C, 0xAD, 0x3D, 0xBC, 0xE7, 0xFA }
#define STATIC_CLSID_PortTopology \
    0xB4C90A32L, 0x5791, 0x11D0, { 0x86, 0xF9, 0x00, 0xA0, 0xC9, 0x11, 0xB5, 0x44 }
#define STATIC_IID_IMiniport \
    0xB4C90A24L, 0x5791, 0x11D0, { 0x86, 0xF9, 0x00, 0xA0, 0xC9, 0x11, 0xB5, 0x44 }
#define STATIC_IID_IMiniportWaveRT \
    0x0F9FC4D6L, 0x6061, 0x4F3C, { 0xB1, 0xFC, 0x07, 0x5E, 0x35, 0xF7, 0x96, 0x0A }
#define STATIC_IID_IMiniportWaveRTStream \
    0x000AC9ABL, 0xFAAB, 0x4F3D, { 0x94, 0x55, 0x6F, 0xF8, 0x30, 0x6A, 0x74, 0xA0 }
#define STATIC_IID_IMiniportWaveRTStreamNotification \
    0x23759128L, 0x96F1, 0x423B, { 0xAB, 0x4D, 0x81, 0x63, 0x5B, 0xCF, 0x8C, 0xA1 }
#define STATIC_IID_IMiniportTopology \
    0xB4C90A31L, 0x5791, 0x11D0, { 0x86, 0xF9, 0x00, 0xA0, 0xC9, 0x11, 0xB5, 0x44 }
#define STATIC_IID_IAdapterPowerManagement \
    0x793417D0L, 0x35FE, 0x11D1, { 0xAD, 0x08, 0x00, 0xA0, 0xC9, 0x0A, 0xB1, 0xB0 }

#define STATIC_KSDATAFORMAT_TYPE_AUDIO \
    0x73647561L, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 }
#define STATIC_KSDATAFORMAT_SUBTYPE_PCM \
    0x00000001L, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 }
#define STATIC_KSDATAFORMAT_SUBTYPE_ANALOG \
    0x6DBA3190L, 0x67BD, 0x11CF, { 0xA0, 0xF7, 0x00, 0x20, 0xAF, 0xD1, 0x56, 0xE4 }
#define STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX \
    0x05589F81L, 0xC356, 0x11CE, { 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A }
#define STATIC_KSDATAFORMAT_SPECIFIER_NONE \
    0x0F6417D6L, 0xC318, 0x11D0, { 0xA4, 0x3F, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 }

#define STATIC_KSCATEGORY_AUDIO \
    0x6994AD04L, 0x93EF, 0x11D0, { 0xA3, 0xCC, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 }
#define STATIC_KSCATEGORY_RENDER \
    0x65E8773EL, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 }
#define STATIC_KSCATEGORY_REALTIME \
    0xEB115FFCL, 0x10C8, 0x4964, { 0x83, 0x1D, 0x6D, 0xCB, 0x02, 0xE6, 0xF2, 0x3F }
#define STATIC_KSCATEGORY_TOPOLOGY \
    0xDDA54A40L, 0x1E4C, 0x11D1, { 0xA0, 0x50, 0x40, 0x57, 0x05, 0xC1, 0x00, 0x00 }

#define STATIC_KSNODETYPE_SPEAKER \
    0xDFF21CE1L, 0xF70F, 0x11D0, { 0xB9, 0x17, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 }
#define STATIC_KSNODETYPE_VOLUME \
    0x3A5ACC00L, 0xC557, 0x11D0, { 0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1 }
#define STATIC_KSNODETYPE_MUTE \
    0x02B223C0L, 0xC557, 0x11D0, { 0x8A, 0x2B, 0x00, 0xA0, 0xC9, 0x25, 0x5A, 0xC1 }

#define STATIC_KSPROPSETID_Pin \
    0x8C134960L, 0x51AD, 0x11CF, { 0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00 }
#define STATIC_KSPROPSETID_Audio \
    0x45FFAAA0L, 0x6E1B, 0x11D0, { 0xBC, 0xF2, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 }
#define STATIC_KSPROPTYPESETID_General \
    0x97E99BA0L, 0xBDEA, 0x11CF, { 0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00 }

/* KS data format structs */
#pragma pack(push, 1)
typedef struct _WAVEFORMATEX {
    USHORT wFormatTag;
    USHORT nChannels;
    ULONG  nSamplesPerSec;
    ULONG  nAvgBytesPerSec;
    USHORT nBlockAlign;
    USHORT wBitsPerSample;
    USHORT cbSize;
} WAVEFORMATEX, *PWAVEFORMATEX;

typedef struct _WAVEFORMATEXTENSIBLE {
    WAVEFORMATEX Format;
    union {
        USHORT wValidBitsPerSample;
        USHORT wSamplesPerBlock;
        USHORT wReserved;
    } Samples;
    ULONG dwChannelMask;
    GUID  SubFormat;
} WAVEFORMATEXTENSIBLE, *PWAVEFORMATEXTENSIBLE;
#pragma pack(pop)

_Static_assert(sizeof(WAVEFORMATEX) == 18, "WAVEFORMATEX size");
_Static_assert(sizeof(WAVEFORMATEXTENSIBLE) == 40, "WAVEFORMATEXTENSIBLE size");
_Static_assert(offsetof(WAVEFORMATEXTENSIBLE, dwChannelMask) == 20, "WAVEFORMATEXTENSIBLE.dwChannelMask");
_Static_assert(offsetof(WAVEFORMATEXTENSIBLE, SubFormat) == 24, "WAVEFORMATEXTENSIBLE.SubFormat");

typedef union _KSDATAFORMAT {
    struct {
        ULONG FormatSize;
        ULONG Flags;
        ULONG SampleSize;
        ULONG Reserved;
        GUID  MajorFormat;
        GUID  SubFormat;
        GUID  Specifier;
    };
    LONGLONG Alignment;
} KSDATAFORMAT, *PKSDATAFORMAT, KSDATARANGE, *PKSDATARANGE;

typedef struct _KSDATARANGE_AUDIO {
    KSDATARANGE DataRange;
    ULONG       MaximumChannels;
    ULONG       MinimumBitsPerSample;
    ULONG       MaximumBitsPerSample;
    ULONG       MinimumSampleFrequency;
    ULONG       MaximumSampleFrequency;
} KSDATARANGE_AUDIO, *PKSDATARANGE_AUDIO;

typedef struct _KSDATAFORMAT_WAVEFORMATEX {
    KSDATAFORMAT DataFormat;
    WAVEFORMATEX WaveFormatEx;
} KSDATAFORMAT_WAVEFORMATEX, *PKSDATAFORMAT_WAVEFORMATEX;

typedef struct _KSAUDIO_POSITION {
    ULONGLONG PlayOffset;
    ULONGLONG WriteOffset;
} KSAUDIO_POSITION, *PKSAUDIO_POSITION;

typedef struct _KSRTAUDIO_HWLATENCY {
    ULONG FifoSize;
    ULONG ChipsetDelay;
    ULONG CodecDelay;
} KSRTAUDIO_HWLATENCY, *PKSRTAUDIO_HWLATENCY;

typedef struct _KSRTAUDIO_HWREGISTER {
    PVOID     Register;
    ULONG     Width;
    ULONGLONG Numerator;
    ULONGLONG Denominator;
    ULONG     Accuracy;
} KSRTAUDIO_HWREGISTER, *PKSRTAUDIO_HWREGISTER;

typedef struct _KSIDENTIFIER {
    union {
        struct {
            GUID  Set;
            ULONG Id;
            ULONG Flags;
        };
        LONGLONG Alignment;
    };
} KSIDENTIFIER, *PKSIDENTIFIER;

typedef struct _KSNODEPROPERTY {
    KSIDENTIFIER Property;
    ULONG        NodeId;
    ULONG        Reserved;
} KSNODEPROPERTY, *PKSNODEPROPERTY;

typedef struct _KSNODEPROPERTY_AUDIO_CHANNEL {
    KSNODEPROPERTY NodeProperty;
    LONG           Channel;
    ULONG          Reserved;
} KSNODEPROPERTY_AUDIO_CHANNEL, *PKSNODEPROPERTY_AUDIO_CHANNEL;

typedef struct _KSPROPERTY_DESCRIPTION {
    ULONG        AccessFlags;
    ULONG        DescriptionSize;
    KSIDENTIFIER PropTypeSet;
    ULONG        MembersListCount;
    ULONG        Reserved;
} KSPROPERTY_DESCRIPTION, *PKSPROPERTY_DESCRIPTION;

typedef struct _KSPROPERTY_MEMBERSHEADER {
    ULONG MembersFlags;
    ULONG MembersSize;
    ULONG MembersCount;
    ULONG Flags;
} KSPROPERTY_MEMBERSHEADER, *PKSPROPERTY_MEMBERSHEADER;

typedef union _KSPROPERTY_BOUNDS_LONG {
    struct {
        LONG SignedMinimum;
        LONG SignedMaximum;
    };
    struct {
        ULONG UnsignedMinimum;
        ULONG UnsignedMaximum;
    };
} KSPROPERTY_BOUNDS_LONG, *PKSPROPERTY_BOUNDS_LONG;

typedef struct _KSPROPERTY_STEPPING_LONG {
    ULONG                  SteppingDelta;
    ULONG                  Reserved;
    KSPROPERTY_BOUNDS_LONG Bounds;
} KSPROPERTY_STEPPING_LONG, *PKSPROPERTY_STEPPING_LONG;

typedef struct _KSPIN_DESCRIPTOR {
    ULONG               InterfacesCount;
    const VOID         *Interfaces;
    ULONG               MediumsCount;
    const VOID         *Mediums;
    ULONG               DataRangesCount;
    const PKSDATARANGE *DataRanges;
    KSPIN_DATAFLOW      DataFlow;
    KSPIN_COMMUNICATION Communication;
    const GUID         *Category;
    const GUID         *Name;
    union {
        LONGLONG Reserved;
        struct {
            ULONG         ConstrainedDataRangesCount;
            PKSDATARANGE *ConstrainedDataRanges;
        };
    };
} KSPIN_DESCRIPTOR, *PKSPIN_DESCRIPTOR;

_Static_assert(sizeof(KSDATAFORMAT) == 0x40, "KSDATAFORMAT size");
_Static_assert(sizeof(KSDATARANGE_AUDIO) == 0x58, "KSDATARANGE_AUDIO size");
_Static_assert(offsetof(KSDATAFORMAT_WAVEFORMATEX, WaveFormatEx) == 0x40, "KSDATAFORMAT_WAVEFORMATEX.WaveFormatEx");
_Static_assert(sizeof(KSAUDIO_POSITION) == 0x10, "KSAUDIO_POSITION size");
_Static_assert(sizeof(KSRTAUDIO_HWLATENCY) == 0x0C, "KSRTAUDIO_HWLATENCY size");
_Static_assert(sizeof(KSRTAUDIO_HWREGISTER) == 0x28, "KSRTAUDIO_HWREGISTER size");
_Static_assert(offsetof(KSRTAUDIO_HWREGISTER, Numerator) == 0x10, "KSRTAUDIO_HWREGISTER.Numerator");
_Static_assert(sizeof(KSIDENTIFIER) == 0x18, "KSIDENTIFIER size");
_Static_assert(sizeof(KSNODEPROPERTY) == 0x20, "KSNODEPROPERTY size");
_Static_assert(sizeof(KSNODEPROPERTY_AUDIO_CHANNEL) == 0x28, "KSNODEPROPERTY_AUDIO_CHANNEL size");
_Static_assert(offsetof(KSNODEPROPERTY_AUDIO_CHANNEL, Channel) == 0x20, "KSNODEPROPERTY_AUDIO_CHANNEL.Channel");
_Static_assert(sizeof(KSPROPERTY_DESCRIPTION) == 0x28, "KSPROPERTY_DESCRIPTION size");
_Static_assert(offsetof(KSPROPERTY_DESCRIPTION, DescriptionSize) == 0x04, "KSPROPERTY_DESCRIPTION.DescriptionSize");
_Static_assert(offsetof(KSPROPERTY_DESCRIPTION, PropTypeSet) == 0x08, "KSPROPERTY_DESCRIPTION.PropTypeSet");
_Static_assert(offsetof(KSPROPERTY_DESCRIPTION, MembersListCount) == 0x20, "KSPROPERTY_DESCRIPTION.MembersListCount");
_Static_assert(sizeof(KSPROPERTY_MEMBERSHEADER) == 0x10, "KSPROPERTY_MEMBERSHEADER size");
_Static_assert(sizeof(KSPROPERTY_STEPPING_LONG) == 0x10, "KSPROPERTY_STEPPING_LONG size");
_Static_assert(offsetof(KSPROPERTY_STEPPING_LONG, Bounds) == 0x08, "KSPROPERTY_STEPPING_LONG.Bounds");
_Static_assert(sizeof(KSPIN_DESCRIPTOR) == 0x58, "ARM64 KSPIN_DESCRIPTOR size");
_Static_assert(offsetof(KSPIN_DESCRIPTOR, DataFlow) == 0x30, "KSPIN_DESCRIPTOR.DataFlow");
_Static_assert(offsetof(KSPIN_DESCRIPTOR, Category) == 0x38, "KSPIN_DESCRIPTOR.Category");

/* Forward declarations for COM interfaces */
typedef struct IUnknown                             IUnknown, *PUNKNOWN;
typedef struct IPort                                IPort, *PPORT;
typedef struct IPortWaveRT                          IPortWaveRT, *PPORTWAVERT;
typedef struct IPortWaveRTStream                    IPortWaveRTStream, *PPORTWAVERTSTREAM;
typedef struct IPortTopology                        IPortTopology, *PPORTTOPOLOGY;
typedef struct IMiniportWaveRT                      IMiniportWaveRT, *PMINIPORTWAVERT;
typedef struct IMiniportWaveRTStream                IMiniportWaveRTStream, *PMINIPORTWAVERTSTREAM;
typedef struct IMiniportWaveRTStreamNotification    IMiniportWaveRTStreamNotification, *PMINIPORTWAVERTSTREAMNOTIFICATION;
typedef struct IMiniportTopology                    IMiniportTopology, *PMINIPORTTOPOLOGY;
typedef struct IAdapterPowerManagement              IAdapterPowerManagement, *PADAPTERPOWERMANAGEMENT;
typedef PVOID                                       PRESOURCELIST;

/* PortCls descriptor structs */
typedef struct _PCPROPERTY_REQUEST PCPROPERTY_REQUEST, *PPCPROPERTY_REQUEST;
typedef NTSTATUS (*PCPFNPROPERTY_HANDLER)(IN PPCPROPERTY_REQUEST PropertyRequest);

typedef struct _PCPROPERTY_ITEM {
    const GUID           *Set;
    ULONG                 Id;
    ULONG                 Flags;
    PCPFNPROPERTY_HANDLER Handler;
} PCPROPERTY_ITEM, *PPCPROPERTY_ITEM;

struct _PCPROPERTY_REQUEST {
    PUNKNOWN              MajorTarget;
    PUNKNOWN              MinorTarget;
    ULONG                 Node;
    const PCPROPERTY_ITEM *PropertyItem;
    ULONG                 Verb;
    ULONG                 InstanceSize;
    PVOID                 Instance;
    ULONG                 ValueSize;
    PVOID                 Value;
    PIRP                  Irp;
};

typedef struct _PCAUTOMATION_TABLE {
    ULONG                  PropertyItemSize;
    ULONG                  PropertyCount;
    const PCPROPERTY_ITEM *Properties;
    ULONG                  MethodItemSize;
    ULONG                  MethodCount;
    const VOID            *Methods;
    ULONG                  EventItemSize;
    ULONG                  EventCount;
    const VOID            *Events;
    ULONG                  Reserved;
} PCAUTOMATION_TABLE, *PPCAUTOMATION_TABLE;

typedef struct _PCPIN_DESCRIPTOR {
    ULONG                     MaxGlobalInstanceCount;
    ULONG                     MaxFilterInstanceCount;
    ULONG                     MinFilterInstanceCount;
    const PCAUTOMATION_TABLE *AutomationTable;
    KSPIN_DESCRIPTOR          KsPinDescriptor;
} PCPIN_DESCRIPTOR, *PPCPIN_DESCRIPTOR;

typedef struct _PCNODE_DESCRIPTOR {
    ULONG                     Flags;
    const PCAUTOMATION_TABLE *AutomationTable;
    const GUID               *Type;
    const GUID               *Name;
} PCNODE_DESCRIPTOR, *PPCNODE_DESCRIPTOR;

typedef struct _PCCONNECTION_DESCRIPTOR {
    ULONG FromNode;
    ULONG FromPin;
    ULONG ToNode;
    ULONG ToPin;
} PCCONNECTION_DESCRIPTOR, *PPCCONNECTION_DESCRIPTOR;

typedef struct _PCFILTER_DESCRIPTOR {
    ULONG                          Version;
    const PCAUTOMATION_TABLE      *AutomationTable;
    ULONG                          PinSize;
    ULONG                          PinCount;
    const PCPIN_DESCRIPTOR        *Pins;
    ULONG                          NodeSize;
    ULONG                          NodeCount;
    const PCNODE_DESCRIPTOR       *Nodes;
    ULONG                          ConnectionCount;
    const PCCONNECTION_DESCRIPTOR *Connections;
    ULONG                          CategoryCount;
    const GUID                    *Categories;
} PCFILTER_DESCRIPTOR, *PPCFILTER_DESCRIPTOR;

_Static_assert(sizeof(PCPROPERTY_ITEM) == 0x18, "ARM64 PCPROPERTY_ITEM size");
_Static_assert(sizeof(PCPROPERTY_REQUEST) == 0x48, "ARM64 PCPROPERTY_REQUEST size");
_Static_assert(offsetof(PCPROPERTY_REQUEST, PropertyItem) == 0x18, "PCPROPERTY_REQUEST.PropertyItem");
_Static_assert(offsetof(PCPROPERTY_REQUEST, Value) == 0x38, "PCPROPERTY_REQUEST.Value");
_Static_assert(offsetof(PCPROPERTY_REQUEST, Irp) == 0x40, "PCPROPERTY_REQUEST.Irp");
_Static_assert(sizeof(PCAUTOMATION_TABLE) == 0x38, "ARM64 PCAUTOMATION_TABLE size");
_Static_assert(sizeof(PCPIN_DESCRIPTOR) == 0x70, "ARM64 PCPIN_DESCRIPTOR size");
_Static_assert(offsetof(PCPIN_DESCRIPTOR, KsPinDescriptor) == 0x18, "PCPIN_DESCRIPTOR.KsPinDescriptor");
_Static_assert(sizeof(PCNODE_DESCRIPTOR) == 0x20, "ARM64 PCNODE_DESCRIPTOR size");
_Static_assert(sizeof(PCCONNECTION_DESCRIPTOR) == 0x10, "ARM64 PCCONNECTION_DESCRIPTOR size");
_Static_assert(sizeof(PCFILTER_DESCRIPTOR) == 0x50, "ARM64 PCFILTER_DESCRIPTOR size");
_Static_assert(offsetof(PCFILTER_DESCRIPTOR, Pins) == 0x18, "PCFILTER_DESCRIPTOR.Pins");
_Static_assert(offsetof(PCFILTER_DESCRIPTOR, Nodes) == 0x28, "PCFILTER_DESCRIPTOR.Nodes");
_Static_assert(offsetof(PCFILTER_DESCRIPTOR, Connections) == 0x38, "PCFILTER_DESCRIPTOR.Connections");
_Static_assert(offsetof(PCFILTER_DESCRIPTOR, Categories) == 0x48, "PCFILTER_DESCRIPTOR.Categories");

/* COM Vtables (64-bit ARM64, exact slot order from WDK portcls.h) */
typedef struct IUnknownVtbl {
    NTSTATUS (STDMETHODCALLTYPE *QueryInterface)(IUnknown *This, REFIID InterfaceId, PVOID *Object);
    ULONG    (STDMETHODCALLTYPE *AddRef)(IUnknown *This);
    ULONG    (STDMETHODCALLTYPE *Release)(IUnknown *This);
} IUnknownVtbl;
struct IUnknown {
    const IUnknownVtbl *lpVtbl;
};

typedef struct IPortVtbl {
    NTSTATUS (STDMETHODCALLTYPE *QueryInterface)(IPort *This, REFIID InterfaceId, PVOID *Object);
    ULONG    (STDMETHODCALLTYPE *AddRef)(IPort *This);
    ULONG    (STDMETHODCALLTYPE *Release)(IPort *This);
    NTSTATUS (STDMETHODCALLTYPE *Init)(IPort *This, PDEVICE_OBJECT DeviceObject, PIRP Irp, PUNKNOWN UnknownMiniport, PUNKNOWN UnknownAdapter, PRESOURCELIST ResourceList);
    NTSTATUS (STDMETHODCALLTYPE *GetDeviceProperty)(IPort *This, ULONG DeviceProperty, ULONG BufferLength, PVOID PropertyBuffer, PULONG ResultLength);
    NTSTATUS (STDMETHODCALLTYPE *NewRegistryKey)(IPort *This, PVOID *OutRegistryKey, PUNKNOWN OuterUnknown, ULONG RegistryKeyType, ACCESS_MASK DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes, ULONG CreateOptions, PULONG Disposition);
} IPortVtbl;
struct IPort {
    const IPortVtbl *lpVtbl;
};

typedef struct IPortWaveRTStreamVtbl {
    NTSTATUS         (STDMETHODCALLTYPE *QueryInterface)(IPortWaveRTStream *This, REFIID InterfaceId, PVOID *Object);
    ULONG            (STDMETHODCALLTYPE *AddRef)(IPortWaveRTStream *This);
    ULONG            (STDMETHODCALLTYPE *Release)(IPortWaveRTStream *This);
    PMDL             (STDMETHODCALLTYPE *AllocatePagesForMdl)(IPortWaveRTStream *This, PHYSICAL_ADDRESS HighAddress, SIZE_T TotalBytes);
    PMDL             (STDMETHODCALLTYPE *AllocateContiguousPagesForMdl)(IPortWaveRTStream *This, PHYSICAL_ADDRESS LowAddress, PHYSICAL_ADDRESS HighAddress, SIZE_T TotalBytes);
    PVOID            (STDMETHODCALLTYPE *MapAllocatedPages)(IPortWaveRTStream *This, PMDL MemoryDescriptorList, MEMORY_CACHING_TYPE CacheType);
    VOID             (STDMETHODCALLTYPE *UnmapAllocatedPages)(IPortWaveRTStream *This, PVOID BaseAddress, PMDL MemoryDescriptorList);
    VOID             (STDMETHODCALLTYPE *FreePagesFromMdl)(IPortWaveRTStream *This, PMDL MemoryDescriptorList);
    ULONG            (STDMETHODCALLTYPE *GetPhysicalPagesCount)(IPortWaveRTStream *This, PMDL MemoryDescriptorList);
    PHYSICAL_ADDRESS (STDMETHODCALLTYPE *GetPhysicalPageAddress)(IPortWaveRTStream *This, PMDL MemoryDescriptorList, ULONG Index);
} IPortWaveRTStreamVtbl;
struct IPortWaveRTStream {
    const IPortWaveRTStreamVtbl *lpVtbl;
};

typedef struct IMiniportWaveRTVtbl {
    NTSTATUS (STDMETHODCALLTYPE *QueryInterface)(IMiniportWaveRT *This, REFIID InterfaceId, PVOID *Object);
    ULONG    (STDMETHODCALLTYPE *AddRef)(IMiniportWaveRT *This);
    ULONG    (STDMETHODCALLTYPE *Release)(IMiniportWaveRT *This);
    NTSTATUS (STDMETHODCALLTYPE *GetDescription)(IMiniportWaveRT *This, PPCFILTER_DESCRIPTOR *Description);
    NTSTATUS (STDMETHODCALLTYPE *DataRangeIntersection)(IMiniportWaveRT *This, ULONG PinId, PKSDATARANGE DataRange, PKSDATARANGE MatchingDataRange, ULONG OutputBufferLength, PVOID ResultantFormat, PULONG ResultantFormatLength);
    NTSTATUS (STDMETHODCALLTYPE *Init)(IMiniportWaveRT *This, PUNKNOWN UnknownAdapter, PRESOURCELIST ResourceList, PPORTWAVERT Port);
    NTSTATUS (STDMETHODCALLTYPE *NewStream)(IMiniportWaveRT *This, PMINIPORTWAVERTSTREAM *Stream, PPORTWAVERTSTREAM PortStream, ULONG Pin, BOOLEAN Capture, PKSDATAFORMAT DataFormat);
    NTSTATUS (STDMETHODCALLTYPE *GetDeviceDescription)(IMiniportWaveRT *This, PDEVICE_DESCRIPTION DeviceDescription);
} IMiniportWaveRTVtbl;
struct IMiniportWaveRT {
    const IMiniportWaveRTVtbl *lpVtbl;
};

typedef struct IMiniportTopologyVtbl {
    NTSTATUS (STDMETHODCALLTYPE *QueryInterface)(IMiniportTopology *This, REFIID InterfaceId, PVOID *Object);
    ULONG    (STDMETHODCALLTYPE *AddRef)(IMiniportTopology *This);
    ULONG    (STDMETHODCALLTYPE *Release)(IMiniportTopology *This);
    NTSTATUS (STDMETHODCALLTYPE *GetDescription)(IMiniportTopology *This, PPCFILTER_DESCRIPTOR *Description);
    NTSTATUS (STDMETHODCALLTYPE *DataRangeIntersection)(IMiniportTopology *This, ULONG PinId, PKSDATARANGE DataRange, PKSDATARANGE MatchingDataRange, ULONG OutputBufferLength, PVOID ResultantFormat, PULONG ResultantFormatLength);
    NTSTATUS (STDMETHODCALLTYPE *Init)(IMiniportTopology *This, PUNKNOWN UnknownAdapter, PRESOURCELIST ResourceList, PPORTTOPOLOGY Port);
} IMiniportTopologyVtbl;
struct IMiniportTopology {
    const IMiniportTopologyVtbl *lpVtbl;
};

typedef struct IMiniportWaveRTStreamNotificationVtbl {
    NTSTATUS (STDMETHODCALLTYPE *QueryInterface)(IMiniportWaveRTStreamNotification *This, REFIID InterfaceId, PVOID *Object);
    ULONG    (STDMETHODCALLTYPE *AddRef)(IMiniportWaveRTStreamNotification *This);
    ULONG    (STDMETHODCALLTYPE *Release)(IMiniportWaveRTStreamNotification *This);
    NTSTATUS (STDMETHODCALLTYPE *SetFormat)(IMiniportWaveRTStreamNotification *This, PKSDATAFORMAT DataFormat);
    NTSTATUS (STDMETHODCALLTYPE *SetState)(IMiniportWaveRTStreamNotification *This, KSSTATE State);
    NTSTATUS (STDMETHODCALLTYPE *GetPosition)(IMiniportWaveRTStreamNotification *This, PKSAUDIO_POSITION Position);
    NTSTATUS (STDMETHODCALLTYPE *AllocateAudioBuffer)(IMiniportWaveRTStreamNotification *This, ULONG RequestedSize, PMDL *AudioBufferMdl, ULONG *ActualSize, ULONG *OffsetFromFirstPage, MEMORY_CACHING_TYPE *CacheType);
    VOID     (STDMETHODCALLTYPE *FreeAudioBuffer)(IMiniportWaveRTStreamNotification *This, PMDL AudioBufferMdl, ULONG BufferSize);
    VOID     (STDMETHODCALLTYPE *GetHWLatency)(IMiniportWaveRTStreamNotification *This, PKSRTAUDIO_HWLATENCY hwLatency);
    NTSTATUS (STDMETHODCALLTYPE *GetPositionRegister)(IMiniportWaveRTStreamNotification *This, PKSRTAUDIO_HWREGISTER Register);
    NTSTATUS (STDMETHODCALLTYPE *GetClockRegister)(IMiniportWaveRTStreamNotification *This, PKSRTAUDIO_HWREGISTER Register);
    NTSTATUS (STDMETHODCALLTYPE *AllocateBufferWithNotification)(IMiniportWaveRTStreamNotification *This, ULONG NotificationCount, ULONG RequestedSize, PMDL *AudioBufferMdl, ULONG *ActualSize, ULONG *OffsetFromFirstPage, MEMORY_CACHING_TYPE *CacheType);
    VOID     (STDMETHODCALLTYPE *FreeBufferWithNotification)(IMiniportWaveRTStreamNotification *This, PMDL AudioBufferMdl, ULONG BufferSize);
    NTSTATUS (STDMETHODCALLTYPE *RegisterNotificationEvent)(IMiniportWaveRTStreamNotification *This, PKEVENT NotifyEvent);
    NTSTATUS (STDMETHODCALLTYPE *UnregisterNotificationEvent)(IMiniportWaveRTStreamNotification *This, PKEVENT NotifyEvent);
} IMiniportWaveRTStreamNotificationVtbl;
struct IMiniportWaveRTStreamNotification {
    const IMiniportWaveRTStreamNotificationVtbl *lpVtbl;
};

typedef struct IAdapterPowerManagementVtbl {
    NTSTATUS (STDMETHODCALLTYPE *QueryInterface)(IAdapterPowerManagement *This, REFIID InterfaceId, PVOID *Object);
    ULONG    (STDMETHODCALLTYPE *AddRef)(IAdapterPowerManagement *This);
    ULONG    (STDMETHODCALLTYPE *Release)(IAdapterPowerManagement *This);
    VOID     (STDMETHODCALLTYPE *PowerChangeState)(IAdapterPowerManagement *This, POWER_STATE NewState);
    NTSTATUS (STDMETHODCALLTYPE *QueryPowerChangeState)(IAdapterPowerManagement *This, POWER_STATE NewStateQuery);
    NTSTATUS (STDMETHODCALLTYPE *QueryDeviceCapabilities)(IAdapterPowerManagement *This, PDEVICE_CAPABILITIES PowerDeviceCaps);
} IAdapterPowerManagementVtbl;
struct IAdapterPowerManagement {
    const IAdapterPowerManagementVtbl *lpVtbl;
};

/* Compile-time ARM64 COM vtable slot verification */
_Static_assert(sizeof(IUnknownVtbl) == 0x18, "IUnknownVtbl size");
_Static_assert(sizeof(IPortVtbl) == 0x30, "IPortVtbl size");
_Static_assert(offsetof(IPortVtbl, Init) == 0x18, "IPortVtbl.Init");
_Static_assert(sizeof(IPortWaveRTStreamVtbl) == 0x50, "IPortWaveRTStreamVtbl size");
_Static_assert(offsetof(IPortWaveRTStreamVtbl, AllocatePagesForMdl) == 0x18, "IPortWaveRTStreamVtbl.AllocatePagesForMdl");
_Static_assert(offsetof(IPortWaveRTStreamVtbl, MapAllocatedPages) == 0x28, "IPortWaveRTStreamVtbl.MapAllocatedPages");
_Static_assert(offsetof(IPortWaveRTStreamVtbl, FreePagesFromMdl) == 0x38, "IPortWaveRTStreamVtbl.FreePagesFromMdl");
_Static_assert(sizeof(IMiniportWaveRTVtbl) == 0x40, "IMiniportWaveRTVtbl size");
_Static_assert(offsetof(IMiniportWaveRTVtbl, NewStream) == 0x30, "IMiniportWaveRTVtbl.NewStream");
_Static_assert(offsetof(IMiniportWaveRTVtbl, GetDeviceDescription) == 0x38, "IMiniportWaveRTVtbl.GetDeviceDescription");
_Static_assert(sizeof(IMiniportTopologyVtbl) == 0x30, "IMiniportTopologyVtbl size");
_Static_assert(offsetof(IMiniportTopologyVtbl, Init) == 0x28, "IMiniportTopologyVtbl.Init");
_Static_assert(sizeof(IMiniportWaveRTStreamNotificationVtbl) == 0x78, "IMiniportWaveRTStreamNotificationVtbl size");
_Static_assert(offsetof(IMiniportWaveRTStreamNotificationVtbl, SetFormat) == 0x18, "Stream.SetFormat");
_Static_assert(offsetof(IMiniportWaveRTStreamNotificationVtbl, GetPosition) == 0x28, "Stream.GetPosition");
_Static_assert(offsetof(IMiniportWaveRTStreamNotificationVtbl, GetHWLatency) == 0x40, "Stream.GetHWLatency");
_Static_assert(offsetof(IMiniportWaveRTStreamNotificationVtbl, AllocateBufferWithNotification) == 0x58, "Stream.AllocateBufferWithNotification");
_Static_assert(offsetof(IMiniportWaveRTStreamNotificationVtbl, UnregisterNotificationEvent) == 0x70, "Stream.UnregisterNotificationEvent");
_Static_assert(sizeof(IAdapterPowerManagementVtbl) == 0x30, "IAdapterPowerManagementVtbl size");
_Static_assert(offsetof(IAdapterPowerManagementVtbl, PowerChangeState) == 0x18, "PowerMgmt.PowerChangeState");

/* Imported portcls.sys APIs (verified in Win11 22000.318 ARM64) */
typedef NTSTATUS (NTAPI *PCPFNSTARTDEVICE)(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PRESOURCELIST ResourceList);

NTSTATUS NTAPI PcAddAdapterDevice(
    IN PDRIVER_OBJECT DriverObject,
    IN PDEVICE_OBJECT PhysicalDeviceObject,
    IN PCPFNSTARTDEVICE StartDevice,
    IN ULONG MaxObjects,
    IN ULONG DeviceExtensionSize);
NTSTATUS NTAPI PcDispatchIrp(IN PDEVICE_OBJECT DeviceObject, IN PIRP Irp);
NTSTATUS NTAPI PcInitializeAdapterDriver(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPathName,
    IN PDRIVER_ADD_DEVICE AddDevice);
NTSTATUS NTAPI PcNewPort(OUT PPORT *OutPort, IN REFCLSID ClassID);
NTSTATUS NTAPI PcRegisterAdapterPowerManagement(IN PUNKNOWN Unknown, IN PVOID pvContext1);
NTSTATUS NTAPI PcRegisterPhysicalConnection(
    IN PDEVICE_OBJECT DeviceObject,
    IN PUNKNOWN FromUnknown,
    IN ULONG FromPin,
    IN PUNKNOWN ToUnknown,
    IN ULONG ToPin);
NTSTATUS NTAPI PcRegisterSubdevice(
    IN PDEVICE_OBJECT DeviceObject,
    IN PWSTR Name,
    IN PUNKNOWN Unknown);

#endif /* _ARM64_PORTCLS_COMPAT_H_ */
