#ifndef _ARM64_WDM_COMPAT_H_
#define _ARM64_WDM_COMPAT_H_

/*
 * Self-contained Windows 11 21H2 (22000.318) ARM64 WDM ABI header.
 *
 * Replaces mingw-w64's ddk/wdm.h, which lacks _ARM64_/_M_ARM64 support and
 * incorrectly packs IO_STACK_LOCATION to 0x44 bytes instead of 0x48 bytes.
 * Key offsets below were verified directly via llvm-objdump against real
 * Win11 22000.318 ARM64 ntoskrnl.exe and hidclass.sys.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* SAL / WDM qualifiers (ARM64 uses a single unified calling convention) */
#ifndef IN
#define IN
#endif
#ifndef OUT
#define OUT
#endif
#ifndef OPTIONAL
#define OPTIONAL
#endif
#ifndef CONST
#define CONST const
#endif
#ifndef NTAPI
#define NTAPI
#endif
#ifndef TRUE
#define TRUE  ((BOOLEAN)1)
#endif
#ifndef FALSE
#define FALSE ((BOOLEAN)0)
#endif
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(P) ((void)(P))
#endif
#ifndef CONTAINING_RECORD
#define CONTAINING_RECORD(address, type, field) \
    ((type *)((char *)(address) - offsetof(type, field)))
#endif
#ifndef RTL_NUMBER_OF
#define RTL_NUMBER_OF(A) (sizeof(A) / sizeof((A)[0]))
#endif
#ifndef FIELD_OFFSET
#define FIELD_OFFSET(type, field) ((LONG)offsetof(type, field))
#endif
#ifndef MAXULONG
#define MAXULONG 0xFFFFFFFFUL
#endif

/* Fundamental Windows scalar types (LLP64 on Windows ARM64) */
typedef void                  VOID, *PVOID;
typedef char                  CHAR, CCHAR;
typedef unsigned char         UCHAR, *PUCHAR;
typedef unsigned char         BOOLEAN, *PBOOLEAN;
typedef unsigned char         KIRQL, *PKIRQL;
typedef short                 SHORT, CSHORT;
typedef unsigned short        USHORT, *PUSHORT;
typedef uint16_t              WCHAR, *PWCHAR, *PWSTR;
typedef const uint16_t       *PCWSTR;
typedef int32_t               LONG, *PLONG;
typedef uint32_t              ULONG, *PULONG;
typedef int64_t               LONGLONG;
typedef uint64_t              ULONGLONG;
typedef intptr_t              LONG_PTR;
typedef uintptr_t             ULONG_PTR;
typedef size_t                SIZE_T;
typedef int32_t               NTSTATUS;
typedef ULONG                 ACCESS_MASK;
typedef PVOID                 HANDLE, *PHANDLE;
typedef ULONG_PTR             KSPIN_LOCK, *PKSPIN_LOCK;
typedef CCHAR                 KPROCESSOR_MODE;
typedef ULONG                 KWAIT_REASON;
typedef ULONG                 EVENT_TYPE;
typedef ULONG                 MEMORY_CACHING_TYPE;

#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)

/* NTSTATUS codes */
#define STATUS_SUCCESS                ((NTSTATUS)0x00000000L)
#define STATUS_CONTINUE_COMPLETION    ((NTSTATUS)0x00000000L)
#define STATUS_TIMEOUT                ((NTSTATUS)0x00000102L)
#define STATUS_PENDING                ((NTSTATUS)0x00000103L)
#define STATUS_BUFFER_OVERFLOW        ((NTSTATUS)0x80000005L)
#define STATUS_DEVICE_BUSY            ((NTSTATUS)0x80000011L)
#define STATUS_UNSUCCESSFUL           ((NTSTATUS)0xC0000001L)
#define STATUS_NOT_IMPLEMENTED        ((NTSTATUS)0xC0000002L)
#define STATUS_INVALID_PARAMETER      ((NTSTATUS)0xC000000DL)
#define STATUS_NO_SUCH_DEVICE         ((NTSTATUS)0xC000000EL)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010L)
#define STATUS_BUFFER_TOO_SMALL       ((NTSTATUS)0xC0000023L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_MEDIA_WRITE_PROTECTED  ((NTSTATUS)0xC00000A2L)
#define STATUS_DEVICE_NOT_READY       ((NTSTATUS)0xC00000A3L)
#define STATUS_IO_TIMEOUT             ((NTSTATUS)0xC00000B5L)
#define STATUS_NOT_SUPPORTED          ((NTSTATUS)0xC00000BBL)
#define STATUS_CANCELLED              ((NTSTATUS)0xC0000120L)
#define STATUS_DEVICE_CONFIGURATION_ERROR ((NTSTATUS)0xC0000182L)
#define STATUS_INVALID_DEVICE_STATE   ((NTSTATUS)0xC0000184L)
#define STATUS_IO_DEVICE_ERROR        ((NTSTATUS)0xC0000185L)
#define STATUS_DEVICE_PROTOCOL_ERROR  ((NTSTATUS)0xC0000186L)
#define STATUS_NOT_FOUND              ((NTSTATUS)0xC0000225L)
#define STATUS_NO_MATCH               ((NTSTATUS)0xC0000272L)
#define STATUS_NOINTERFACE            ((NTSTATUS)0xC00002B9L)

/* Constants */
#define IO_NO_INCREMENT      0
#define PASSIVE_LEVEL        ((KIRQL)0)
#define APC_LEVEL            ((KIRQL)1)
#define LOW_REALTIME_PRIORITY 16L
#define OBJ_CASE_INSENSITIVE 0x00000040UL
#define OBJ_KERNEL_HANDLE    0x00000200UL
#define KEY_SET_VALUE        0x0002UL
#define KEY_WRITE            0x00020006UL
#define REG_OPTION_NON_VOLATILE 0x00000000UL
#define REG_SZ               1UL
#define REG_DWORD            4UL
#define SYNCHRONIZE          0x00100000UL
#define KernelMode           ((KPROCESSOR_MODE)0)
#define Executive            ((KWAIT_REASON)0)
#define NotificationEvent    ((EVENT_TYPE)0)
#define SynchronizationEvent ((EVENT_TYPE)1)
#define MmNonCached          ((MEMORY_CACHING_TYPE)0)
#define MmCached             ((MEMORY_CACHING_TYPE)1)
#define NonPagedPoolNx       512U
#define FILE_DEVICE_DISK     0x00000007UL
#define FILE_DEVICE_UNKNOWN  0x00000022UL
#define FILE_DEVICE_BATTERY  0x00000029UL
#define FILE_DEVICE_SECURE_OPEN 0x00000100UL
#define DO_BUFFERED_IO       0x00000004UL
#define DO_DIRECT_IO         0x00000010UL
#define DO_DEVICE_INITIALIZING 0x00000080UL
#define DO_POWER_PAGABLE     0x00002000UL
#define MDL_MAPPED_TO_SYSTEM_VA     0x0001U
#define MDL_SOURCE_IS_NONPAGED_POOL 0x0004U
#define NormalPagePriority          16U
#define MdlMappingNoExecute         0x40000000U
#define SL_PENDING_RETURNED         0x01U
#define SL_INVOKE_ON_CANCEL         0x20U
#define SL_INVOKE_ON_SUCCESS        0x40U
#define SL_INVOKE_ON_ERROR          0x80U

/* Device / IOCTL encoding */
#define FILE_DEVICE_KEYBOARD 0x0000000BUL
#define METHOD_BUFFERED      0U
#define METHOD_IN_DIRECT     1U
#define METHOD_OUT_DIRECT    2U
#define METHOD_NEITHER       3U
#define FILE_ANY_ACCESS      0U
#define FILE_READ_ACCESS     0x0001U
#define FILE_WRITE_ACCESS    0x0002U
#define CTL_CODE(DeviceType, Function, Method, Access) \
    (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))

/* IRP major / minor codes */
#define IRP_MJ_CREATE                  0x00U
#define IRP_MJ_CLOSE                   0x02U
#define IRP_MJ_READ                    0x03U
#define IRP_MJ_WRITE                   0x04U
#define IRP_MJ_DEVICE_CONTROL          0x0EU
#define IRP_MJ_INTERNAL_DEVICE_CONTROL 0x0FU
#define IRP_MJ_SHUTDOWN                0x10U
#define IRP_MJ_CLEANUP                 0x12U
#define IRP_MJ_POWER                   0x16U
#define IRP_MJ_SYSTEM_CONTROL          0x17U
#define IRP_MJ_PNP                     0x1BU
#define IRP_MJ_MAXIMUM_FUNCTION        0x1BU

#define IRP_MN_START_DEVICE            0x00U
#define IRP_MN_QUERY_REMOVE_DEVICE     0x01U
#define IRP_MN_REMOVE_DEVICE           0x02U
#define IRP_MN_SET_POWER               0x02U
#define IRP_MN_CANCEL_REMOVE_DEVICE    0x03U
#define IRP_MN_STOP_DEVICE             0x04U
#define IRP_MN_QUERY_STOP_DEVICE       0x05U
#define IRP_MN_CANCEL_STOP_DEVICE      0x06U
#define IRP_MN_DEVICE_USAGE_NOTIFICATION 0x16U
#define IRP_MN_SURPRISE_REMOVAL        0x17U

#define SystemPowerState               0U
#define DevicePowerState               1U
#define PowerSystemShutdown            6U
#define PowerDeviceD0                  1U
#define PowerDeviceD3                  4U

#define DEVICE_DESCRIPTION_VERSION     0U
#define Internal                       0U

typedef union _POWER_STATE {
    ULONG SystemState;
    ULONG DeviceState;
} POWER_STATE, *PPOWER_STATE;
_Static_assert(sizeof(POWER_STATE) == 4, "POWER_STATE size");

typedef struct _DEVICE_CAPABILITIES *PDEVICE_CAPABILITIES;

/* Core kernel structs */
typedef union _LARGE_INTEGER {
    struct {
        ULONG LowPart;
        LONG  HighPart;
    };
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef LARGE_INTEGER PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;

typedef struct _DEVICE_DESCRIPTION {
    ULONG            Version;
    BOOLEAN          Master;
    BOOLEAN          ScatterGather;
    BOOLEAN          DemandMode;
    BOOLEAN          AutoInitialize;
    BOOLEAN          Dma32BitAddresses;
    BOOLEAN          IgnoreCount;
    BOOLEAN          Reserved1;
    BOOLEAN          Dma64BitAddresses;
    ULONG            BusNumber;
    ULONG            DmaChannel;
    ULONG            InterfaceType;
    ULONG            DmaWidth;
    ULONG            DmaSpeed;
    ULONG            MaximumLength;
    ULONG            DmaPort;
    ULONG            DmaAddressWidth;
    ULONG            DmaControllerInstance;
    ULONG            DmaRequestLine;
    PHYSICAL_ADDRESS DeviceAddress;
} DEVICE_DESCRIPTION, *PDEVICE_DESCRIPTION;
_Static_assert(sizeof(DEVICE_DESCRIPTION) == 0x40, "ARM64 DEVICE_DESCRIPTION size");

typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink;
    struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;

typedef struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PWCHAR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef struct _OBJECT_ATTRIBUTES {
    ULONG           Length;
    HANDLE          RootDirectory;
    PUNICODE_STRING ObjectName;
    ULONG           Attributes;
    PVOID           SecurityDescriptor;
    PVOID           SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

static inline VOID InitializeObjectAttributes(
    OUT POBJECT_ATTRIBUTES p,
    IN PUNICODE_STRING n,
    IN ULONG a,
    IN HANDLE r,
    IN PVOID s)
{
    p->Length = (ULONG)sizeof(OBJECT_ATTRIBUTES);
    p->RootDirectory = r;
    p->Attributes = a;
    p->ObjectName = n;
    p->SecurityDescriptor = s;
    p->SecurityQualityOfService = NULL;
}

typedef struct _KEVENT {
    _Alignas(8) UCHAR Opaque[0x18];
} KEVENT, *PKEVENT;

typedef struct _KMUTEX {
    _Alignas(8) UCHAR Opaque[0x38];
} KMUTEX, *PKMUTEX;

typedef struct _FAST_MUTEX {
    LONG   Count;       /* 0x00 */
    ULONG  _Pad04;      /* 0x04 */
    PVOID  Owner;       /* 0x08 */
    ULONG  Contention;  /* 0x10 */
    ULONG  _Pad14;      /* 0x14 */
    KEVENT Event;       /* 0x18..0x2F */
    ULONG  OldIrql;     /* 0x30 */
    ULONG  _Pad34;      /* 0x34 */
} FAST_MUTEX, *PFAST_MUTEX;

_Static_assert(sizeof(FAST_MUTEX) == 0x38, "ARM64 FAST_MUTEX size");

typedef struct _IO_CSQ {
    _Alignas(8) UCHAR Opaque[0x40];
} IO_CSQ, *PIO_CSQ;

typedef struct _IO_CSQ_IRP_CONTEXT {
    ULONG  Type;
    PVOID  Irp;
    PIO_CSQ Csq;
} IO_CSQ_IRP_CONTEXT, *PIO_CSQ_IRP_CONTEXT;

typedef struct _IO_REMOVE_LOCK {
    _Alignas(8) UCHAR Opaque[0x20];
} IO_REMOVE_LOCK, *PIO_REMOVE_LOCK;

typedef struct _MDL {
    struct _MDL *Next;           /* 0x00 */
    CSHORT       Size;           /* 0x08 */
    CSHORT       MdlFlags;       /* 0x0A */
    ULONG        _Pad0C;         /* 0x0C */
    PVOID        Process;        /* 0x10 */
    PVOID        MappedSystemVa; /* 0x18 */
    PVOID        StartVa;        /* 0x20 */
    ULONG        ByteCount;      /* 0x28 */
    ULONG        ByteOffset;     /* 0x2C */
} MDL, *PMDL;

typedef struct _IO_STATUS_BLOCK {
    union {
        NTSTATUS Status;
        PVOID    Pointer;
    };
    ULONG_PTR Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

/* Forward declarations */
struct _DRIVER_OBJECT;
struct _DEVICE_OBJECT;
struct _IRP;
struct _IO_STACK_LOCATION;

typedef struct _DRIVER_OBJECT *PDRIVER_OBJECT;
typedef struct _DEVICE_OBJECT *PDEVICE_OBJECT;
typedef struct _IRP *PIRP;
typedef struct _IO_STACK_LOCATION *PIO_STACK_LOCATION;
typedef NTSTATUS (NTAPI *PIO_COMPLETION_ROUTINE)(IN PDEVICE_OBJECT DeviceObject, IN PIRP Irp, IN PVOID Context);

typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction;      /* 0x00 */
    UCHAR MinorFunction;      /* 0x01 */
    UCHAR Flags;              /* 0x02 */
    UCHAR Control;            /* 0x03 */
    ULONG _Pad04;             /* 0x04 */
    union {
        struct {
            ULONG         Length;     /* 0x08 */
            ULONG         _Pad0C;     /* 0x0C */
            ULONG         Key;        /* 0x10 */
            ULONG         _Pad14;     /* 0x14 */
            LARGE_INTEGER ByteOffset; /* 0x18 */
        } Read;
        struct {
            ULONG         Length;     /* 0x08 */
            ULONG         _Pad0C;     /* 0x0C */
            ULONG         Key;        /* 0x10 */
            ULONG         _Pad14;     /* 0x14 */
            LARGE_INTEGER ByteOffset; /* 0x18 */
        } Write;
        struct {
            ULONG OutputBufferLength;   /* 0x08 */
            ULONG _Pad0C;               /* 0x0C */
            ULONG InputBufferLength;    /* 0x10 */
            ULONG _Pad14;               /* 0x14 */
            ULONG IoControlCode;        /* 0x18 */
            ULONG _Pad1C;               /* 0x1C */
            PVOID Type3InputBuffer;     /* 0x20 */
        } DeviceIoControl;
        struct {
            ULONG SystemContext;        /* 0x08 */
            ULONG _Pad0C;               /* 0x0C */
            ULONG Type;                 /* 0x10 */
            ULONG _Pad14;               /* 0x14 */
            union {
                ULONG SystemState;
                ULONG DeviceState;
            } State;                    /* 0x18 */
            ULONG _Pad1C;               /* 0x1C */
            ULONG ShutdownType;         /* 0x20 */
            ULONG _Pad24;               /* 0x24 */
        } Power;
        struct {
            PVOID Argument1;
            PVOID Argument2;
            PVOID Argument3;
            PVOID Argument4;
        } Others;
    } Parameters;             /* 0x08..0x27 */
    PDEVICE_OBJECT          DeviceObject;      /* 0x28 */
    PVOID                   FileObject;        /* 0x30 */
    PIO_COMPLETION_ROUTINE  CompletionRoutine; /* 0x38 */
    PVOID                   Context;           /* 0x40 */
} IO_STACK_LOCATION;

typedef struct _IRP {
    UCHAR           _Pad00[0x08];
    PMDL            MdlAddress;       /* 0x08..0x0F */
    ULONG           Flags;            /* 0x10..0x13 */
    ULONG           _Pad14;           /* 0x14..0x17 */
    union {
        struct _IRP *MasterIrp;
        LONG         IrpCount;
        PVOID        SystemBuffer;
    } AssociatedIrp;                  /* 0x18..0x1F */
    LIST_ENTRY      ThreadListEntry;  /* 0x20..0x2F */
    IO_STATUS_BLOCK IoStatus;         /* 0x30..0x3F */
    CCHAR           RequestorMode;    /* 0x40 */
    BOOLEAN         PendingReturned;  /* 0x41 */
    CCHAR           StackCount;       /* 0x42 */
    CCHAR           CurrentLocation;  /* 0x43 */
    UCHAR           _Pad44[0x2C];     /* 0x44..0x6F */
    PVOID           UserBuffer;       /* 0x70..0x77 */
    struct {
        struct {
            UCHAR              _Pad78[0x30];        /* 0x78..0xA7 */
            LIST_ENTRY         ListEntry;           /* 0xA8..0xB7 */
            PIO_STACK_LOCATION CurrentStackLocation;/* 0xB8..0xBF */
        } Overlay;
    } Tail;
} IRP;

typedef struct _DEVICE_OBJECT {
    UCHAR          _Pad00[0x08];
    PDRIVER_OBJECT DriverObject;      /* 0x08 */
    UCHAR          _Pad10[0x08];
    PDEVICE_OBJECT AttachedDevice;    /* 0x18 */
    UCHAR          _Pad20[0x10];
    ULONG          Flags;             /* 0x30 */
    ULONG          Characteristics;   /* 0x34 */
    UCHAR          _Pad38[0x08];
    PVOID          DeviceExtension;   /* 0x40 */
    ULONG          DeviceType;        /* 0x48 */
    CCHAR          StackSize;         /* 0x4C */
} DEVICE_OBJECT;

typedef NTSTATUS (NTAPI *PDRIVER_DISPATCH)(IN PDEVICE_OBJECT DeviceObject, IN OUT PIRP Irp);
typedef NTSTATUS (NTAPI *PDRIVER_ADD_DEVICE)(IN PDRIVER_OBJECT DriverObject, IN PDEVICE_OBJECT PhysicalDeviceObject);
typedef VOID (NTAPI *PDRIVER_UNLOAD)(IN PDRIVER_OBJECT DriverObject);
typedef VOID (NTAPI *PKSTART_ROUTINE)(IN PVOID StartContext);

typedef struct _DRIVER_EXTENSION {
    PDRIVER_OBJECT     DriverObject;  /* 0x00 */
    PDRIVER_ADD_DEVICE AddDevice;     /* 0x08 */
} DRIVER_EXTENSION, *PDRIVER_EXTENSION;

typedef struct _DRIVER_OBJECT {
    UCHAR             _Pad00[0x30];
    PDRIVER_EXTENSION DriverExtension; /* 0x30 */
    UCHAR             _Pad38[0x30];
    PDRIVER_UNLOAD    DriverUnload;    /* 0x68 */
    PDRIVER_DISPATCH  MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1]; /* 0x70 */
} DRIVER_OBJECT;

/* Callback signatures for IO_CSQ */
typedef NTSTATUS (NTAPI *PIO_CSQ_INSERT_IRP_EX)(IN PIO_CSQ Csq, IN PIRP Irp, IN PVOID InsertContext);
typedef VOID (NTAPI *PIO_CSQ_REMOVE_IRP)(IN PIO_CSQ Csq, IN PIRP Irp);
typedef PIRP (NTAPI *PIO_CSQ_PEEK_NEXT_IRP)(IN PIO_CSQ Csq, IN PIRP Irp, IN PVOID PeekContext);
typedef VOID (NTAPI *PIO_CSQ_ACQUIRE_LOCK)(IN PIO_CSQ Csq, OUT PKIRQL Irql);
typedef VOID (NTAPI *PIO_CSQ_RELEASE_LOCK)(IN PIO_CSQ Csq, IN KIRQL Irql);
typedef VOID (NTAPI *PIO_CSQ_COMPLETE_CANCELED_IRP)(IN PIO_CSQ Csq, IN PIRP Irp);

/* Compile-time ARM64 ABI verification against Win11 22000.318 ntoskrnl.exe */
_Static_assert(sizeof(void *) == 8, "ARM64 pointer size must be 8 bytes");
_Static_assert(sizeof(LARGE_INTEGER) == 8, "LARGE_INTEGER size");
_Static_assert(sizeof(LIST_ENTRY) == 0x10, "LIST_ENTRY size");
_Static_assert(sizeof(UNICODE_STRING) == 0x10, "UNICODE_STRING size");
_Static_assert(sizeof(OBJECT_ATTRIBUTES) == 0x30, "OBJECT_ATTRIBUTES size");
_Static_assert(sizeof(KEVENT) == 0x18, "KEVENT size");
_Static_assert(sizeof(KMUTEX) == 0x38, "KMUTEX size");
_Static_assert(sizeof(IO_CSQ) == 0x40, "IO_CSQ size");
_Static_assert(sizeof(IO_REMOVE_LOCK) == 0x20, "IO_REMOVE_LOCK size");
_Static_assert(sizeof(MDL) == 0x30, "MDL size");
_Static_assert(offsetof(MDL, MdlFlags) == 0x0A, "MDL.MdlFlags offset");
_Static_assert(offsetof(MDL, MappedSystemVa) == 0x18, "MDL.MappedSystemVa offset");
_Static_assert(offsetof(MDL, ByteCount) == 0x28, "MDL.ByteCount offset");
_Static_assert(offsetof(MDL, ByteOffset) == 0x2C, "MDL.ByteOffset offset");
_Static_assert(sizeof(IO_STATUS_BLOCK) == 0x10, "IO_STATUS_BLOCK size");
_Static_assert(sizeof(IO_STACK_LOCATION) == 0x48, "ARM64 IO_STACK_LOCATION must be 0x48 bytes");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.Power.Type) == 0x10, "Power.Type offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.Power.State) == 0x18, "Power.State offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.Read.Length) == 0x08, "Read.Length offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.Read.ByteOffset) == 0x18, "Read.ByteOffset offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.OutputBufferLength) == 0x08, "IOCTL OutputBufferLength offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.InputBufferLength) == 0x10, "IOCTL InputBufferLength offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.IoControlCode) == 0x18, "IOCTL IoControlCode offset");
_Static_assert(offsetof(IO_STACK_LOCATION, Parameters.DeviceIoControl.Type3InputBuffer) == 0x20, "IOCTL Type3InputBuffer offset");
_Static_assert(offsetof(IO_STACK_LOCATION, DeviceObject) == 0x28, "IO_STACK_LOCATION.DeviceObject offset");
_Static_assert(offsetof(IO_STACK_LOCATION, CompletionRoutine) == 0x38, "IO_STACK_LOCATION.CompletionRoutine offset");
_Static_assert(offsetof(IRP, MdlAddress) == 0x08, "IRP.MdlAddress offset");
_Static_assert(offsetof(IRP, AssociatedIrp.SystemBuffer) == 0x18, "IRP.AssociatedIrp.SystemBuffer offset");
_Static_assert(offsetof(IRP, IoStatus) == 0x30, "IRP.IoStatus offset");
_Static_assert(offsetof(IRP, PendingReturned) == 0x41, "IRP.PendingReturned offset");
_Static_assert(offsetof(IRP, StackCount) == 0x42, "IRP.StackCount offset");
_Static_assert(offsetof(IRP, CurrentLocation) == 0x43, "IRP.CurrentLocation offset");
_Static_assert(offsetof(IRP, UserBuffer) == 0x70, "IRP.UserBuffer offset");
_Static_assert(offsetof(IRP, Tail.Overlay.ListEntry) == 0xA8, "IRP.Tail.Overlay.ListEntry offset");
_Static_assert(offsetof(IRP, Tail.Overlay.CurrentStackLocation) == 0xB8, "IRP.Tail.Overlay.CurrentStackLocation offset");
_Static_assert(offsetof(DEVICE_OBJECT, DriverObject) == 0x08, "DEVICE_OBJECT.DriverObject offset");
_Static_assert(offsetof(DEVICE_OBJECT, AttachedDevice) == 0x18, "DEVICE_OBJECT.AttachedDevice offset");
_Static_assert(offsetof(DEVICE_OBJECT, Flags) == 0x30, "DEVICE_OBJECT.Flags offset");
_Static_assert(offsetof(DEVICE_OBJECT, DeviceExtension) == 0x40, "DEVICE_OBJECT.DeviceExtension offset");
_Static_assert(offsetof(DEVICE_OBJECT, DeviceType) == 0x48, "DEVICE_OBJECT.DeviceType offset");
_Static_assert(offsetof(DEVICE_OBJECT, StackSize) == 0x4C, "DEVICE_OBJECT.StackSize offset");
_Static_assert(offsetof(DRIVER_EXTENSION, AddDevice) == 0x08, "DRIVER_EXTENSION.AddDevice offset");
_Static_assert(offsetof(DRIVER_OBJECT, DriverExtension) == 0x30, "DRIVER_OBJECT.DriverExtension offset");
_Static_assert(offsetof(DRIVER_OBJECT, DriverUnload) == 0x68, "DRIVER_OBJECT.DriverUnload offset");
_Static_assert(offsetof(DRIVER_OBJECT, MajorFunction) == 0x70, "DRIVER_OBJECT.MajorFunction offset");

/* HID definitions */
#ifndef HID_REVISION
#define HID_REVISION 0x00000001U
#endif
#ifndef HID_HID_DESCRIPTOR_TYPE
#define HID_HID_DESCRIPTOR_TYPE 0x21U
#endif
#ifndef HID_REPORT_DESCRIPTOR_TYPE
#define HID_REPORT_DESCRIPTOR_TYPE 0x22U
#endif
#ifndef IOCTL_HID_GET_DEVICE_DESCRIPTOR
#define IOCTL_HID_GET_DEVICE_DESCRIPTOR   CTL_CODE(FILE_DEVICE_KEYBOARD, 0, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_GET_REPORT_DESCRIPTOR   CTL_CODE(FILE_DEVICE_KEYBOARD, 1, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_READ_REPORT             CTL_CODE(FILE_DEVICE_KEYBOARD, 2, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_WRITE_REPORT            CTL_CODE(FILE_DEVICE_KEYBOARD, 3, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_GET_STRING              CTL_CODE(FILE_DEVICE_KEYBOARD, 4, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_ACTIVATE_DEVICE         CTL_CODE(FILE_DEVICE_KEYBOARD, 7, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_DEACTIVATE_DEVICE       CTL_CODE(FILE_DEVICE_KEYBOARD, 8, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_GET_DEVICE_ATTRIBUTES   CTL_CODE(FILE_DEVICE_KEYBOARD, 9, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_HID_GET_FEATURE             CTL_CODE(FILE_DEVICE_KEYBOARD, 100, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#define IOCTL_HID_SET_FEATURE             CTL_CODE(FILE_DEVICE_KEYBOARD, 100, METHOD_IN_DIRECT, FILE_ANY_ACCESS)
#define IOCTL_HID_SET_OUTPUT_REPORT       CTL_CODE(FILE_DEVICE_KEYBOARD, 101, METHOD_IN_DIRECT, FILE_ANY_ACCESS)
#define IOCTL_HID_GET_INPUT_REPORT        CTL_CODE(FILE_DEVICE_KEYBOARD, 104, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#endif

#pragma pack(push, 1)
typedef struct _J6P_HID_DESCRIPTOR {
    UCHAR  bLength;
    UCHAR  bDescriptorType;
    USHORT bcdHID;
    UCHAR  bCountry;
    UCHAR  bNumDescriptors;
    struct {
        UCHAR  bReportType;
        USHORT wReportLength;
    } DescriptorList[1];
} J6P_HID_DESCRIPTOR, *PJ6P_HID_DESCRIPTOR;
#pragma pack(pop)

typedef struct _J6P_HID_DEVICE_ATTRIBUTES {
    ULONG  Size;
    USHORT VendorID;
    USHORT ProductID;
    USHORT VersionNumber;
    USHORT Reserved[11];
} J6P_HID_DEVICE_ATTRIBUTES, *PJ6P_HID_DEVICE_ATTRIBUTES;

typedef struct _J6P_HID_DEVICE_EXTENSION {
    PDEVICE_OBJECT PhysicalDeviceObject;
    PDEVICE_OBJECT NextDeviceObject;
    PVOID          MiniDeviceExtension;
} J6P_HID_DEVICE_EXTENSION, *PJ6P_HID_DEVICE_EXTENSION;

typedef struct _J6P_HID_MINIDRIVER_REGISTRATION {
    ULONG           Revision;
    PDRIVER_OBJECT  DriverObject;
    PUNICODE_STRING RegistryPath;
    ULONG           DeviceExtensionSize;
    BOOLEAN         DevicesArePolled;
    UCHAR           Reserved[3];
} J6P_HID_MINIDRIVER_REGISTRATION, *PJ6P_HID_MINIDRIVER_REGISTRATION;

typedef struct _J6P_HID_XFER_PACKET {
    PUCHAR reportBuffer;
    ULONG  reportBufferLen;
    UCHAR  reportId;
} J6P_HID_XFER_PACKET, *PJ6P_HID_XFER_PACKET;

_Static_assert(sizeof(J6P_HID_DEVICE_EXTENSION) == 0x18, "ARM64 HID_DEVICE_EXTENSION size");
_Static_assert(sizeof(J6P_HID_MINIDRIVER_REGISTRATION) == 0x20, "ARM64 HID_MINIDRIVER_REGISTRATION size");
_Static_assert(sizeof(J6P_HID_XFER_PACKET) == 0x10, "ARM64 HID_XFER_PACKET size");

/* Inline list / IRP helpers */
static inline VOID InitializeListHead(OUT PLIST_ENTRY ListHead)
{
    ListHead->Flink = ListHead;
    ListHead->Blink = ListHead;
}

static inline VOID InsertTailList(IN OUT PLIST_ENTRY ListHead, IN OUT PLIST_ENTRY Entry)
{
    PLIST_ENTRY blink = ListHead->Blink;
    Entry->Flink = ListHead;
    Entry->Blink = blink;
    blink->Flink = Entry;
    ListHead->Blink = Entry;
}

static inline BOOLEAN RemoveEntryList(IN PLIST_ENTRY Entry)
{
    PLIST_ENTRY blink = Entry->Blink;
    PLIST_ENTRY flink = Entry->Flink;
    blink->Flink = flink;
    flink->Blink = blink;
    return (BOOLEAN)(flink == blink);
}

static inline PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(IN PIRP Irp)
{
    return Irp->Tail.Overlay.CurrentStackLocation;
}

static inline PIO_STACK_LOCATION IoGetNextIrpStackLocation(IN PIRP Irp)
{
    return Irp->Tail.Overlay.CurrentStackLocation - 1;
}

static inline VOID IoSkipCurrentIrpStackLocation(IN OUT PIRP Irp)
{
    Irp->CurrentLocation++;
    Irp->Tail.Overlay.CurrentStackLocation++;
}

static inline VOID IoMarkIrpPending(IN OUT PIRP Irp)
{
    IoGetCurrentIrpStackLocation(Irp)->Control |= SL_PENDING_RETURNED;
}

static inline VOID IoSetCompletionRoutine(
    IN PIRP Irp,
    IN PIO_COMPLETION_ROUTINE CompletionRoutine,
    IN PVOID Context,
    IN BOOLEAN InvokeOnSuccess,
    IN BOOLEAN InvokeOnError,
    IN BOOLEAN InvokeOnCancel)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(Irp);
    next->CompletionRoutine = CompletionRoutine;
    next->Context = Context;
    next->Control = 0;
    if (InvokeOnSuccess) next->Control |= SL_INVOKE_ON_SUCCESS;
    if (InvokeOnError)   next->Control |= SL_INVOKE_ON_ERROR;
    if (InvokeOnCancel)  next->Control |= SL_INVOKE_ON_CANCEL;
}

/* Imported CRT helpers from ntoskrnl.exe */
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
#define RtlZeroMemory(Destination, Length)         memset((Destination), 0, (Length))
#define RtlCopyMemory(Destination, Source, Length) memcpy((Destination), (Source), (Length))

static inline VOID IoCopyCurrentIrpStackLocationToNext(IN OUT PIRP Irp)
{
    PIO_STACK_LOCATION cur  = IoGetCurrentIrpStackLocation(Irp);
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(Irp);
    RtlCopyMemory(next, cur, offsetof(IO_STACK_LOCATION, CompletionRoutine));
    next->Control = 0;
}

/* Imported ntoskrnl.exe routines */
int      _vsnprintf(CHAR *Buffer, SIZE_T Count, CONST CHAR *Format, va_list ArgPtr);
ULONG    DbgPrint(CONST CHAR *Format, ...);
VOID     NTAPI ExAcquireFastMutex(IN OUT PFAST_MUTEX FastMutex);
VOID     NTAPI ExReleaseFastMutex(IN OUT PFAST_MUTEX FastMutex);
PVOID    NTAPI ExAllocatePoolWithTag(IN ULONG PoolType, IN SIZE_T NumberOfBytes, IN ULONG Tag);
VOID     NTAPI ExFreePoolWithTag(IN PVOID P, IN ULONG Tag);
ULONG    NTAPI ExSetTimerResolution(IN ULONG DesiredTime, IN BOOLEAN SetResolution);
NTSTATUS NTAPI IoAcquireRemoveLockEx(IN PIO_REMOVE_LOCK RemoveLock, IN PVOID Tag, IN CONST CHAR *File, IN ULONG Line, IN ULONG RemlockSize);
NTSTATUS NTAPI IoAttachDeviceToDeviceStackSafe(IN PDEVICE_OBJECT SourceDevice, IN PDEVICE_OBJECT TargetDevice, OUT PDEVICE_OBJECT *AttachedToDeviceObject);
PIRP     NTAPI IoBuildSynchronousFsdRequest(
    IN ULONG MajorFunction,
    IN PDEVICE_OBJECT DeviceObject,
    IN PVOID Buffer,
    IN ULONG Length,
    IN PLARGE_INTEGER StartingOffset,
    IN PKEVENT Event,
    OUT PIO_STATUS_BLOCK IoStatusBlock);
NTSTATUS NTAPI IoCallDriver(IN PDEVICE_OBJECT DeviceObject, IN OUT PIRP Irp);
VOID     NTAPI IoCompleteRequest(IN PIRP Irp, IN CCHAR PriorityBoost);
NTSTATUS NTAPI IoCreateDevice(
    IN PDRIVER_OBJECT DriverObject,
    IN ULONG DeviceExtensionSize,
    IN PUNICODE_STRING DeviceName OPTIONAL,
    IN ULONG DeviceType,
    IN ULONG DeviceCharacteristics,
    IN BOOLEAN Exclusive,
    OUT PDEVICE_OBJECT *DeviceObject);
NTSTATUS NTAPI IoCreateSymbolicLink(
    IN PUNICODE_STRING SymbolicLinkName,
    IN PUNICODE_STRING DeviceName);
VOID     NTAPI IoDeleteDevice(IN PDEVICE_OBJECT DeviceObject);
NTSTATUS NTAPI IoDeleteSymbolicLink(IN PUNICODE_STRING SymbolicLinkName);
VOID     NTAPI IoDetachDevice(IN OUT PDEVICE_OBJECT TargetDevice);
VOID     NTAPI IoInitializeRemoveLockEx(OUT PIO_REMOVE_LOCK Lock, IN ULONG AllocateTag, IN ULONG MaxLockedMinutes, IN ULONG HighWatermark, IN ULONG RemlockSize);
NTSTATUS NTAPI IoRegisterLastChanceShutdownNotification(IN PDEVICE_OBJECT DeviceObject);
NTSTATUS NTAPI IoRegisterShutdownNotification(IN PDEVICE_OBJECT DeviceObject);
VOID     NTAPI IoReleaseRemoveLockAndWaitEx(IN PIO_REMOVE_LOCK RemoveLock, IN PVOID Tag, IN ULONG RemlockSize);
VOID     NTAPI IoReleaseRemoveLockEx(IN PIO_REMOVE_LOCK RemoveLock, IN PVOID Tag, IN ULONG RemlockSize);
VOID     NTAPI IoUnregisterShutdownNotification(IN PDEVICE_OBJECT DeviceObject);
NTSTATUS NTAPI IoCsqInitializeEx(
    OUT PIO_CSQ Csq,
    IN PIO_CSQ_INSERT_IRP_EX CsqInsertIrp,
    IN PIO_CSQ_REMOVE_IRP CsqRemoveIrp,
    IN PIO_CSQ_PEEK_NEXT_IRP CsqPeekNextIrp,
    IN PIO_CSQ_ACQUIRE_LOCK CsqAcquireLock,
    IN PIO_CSQ_RELEASE_LOCK CsqReleaseLock,
    IN PIO_CSQ_COMPLETE_CANCELED_IRP CsqCompleteCanceledIrp);
NTSTATUS NTAPI IoCsqInsertIrpEx(
    IN OUT PIO_CSQ Csq,
    IN OUT PIRP Irp,
    OUT PIO_CSQ_IRP_CONTEXT Context,
    IN PVOID InsertContext);
PIRP     NTAPI IoCsqRemoveNextIrp(IN OUT PIO_CSQ Csq, IN PVOID PeekContext);
BOOLEAN  NTAPI IoForwardIrpSynchronously(IN PDEVICE_OBJECT DeviceObject, IN PIRP Irp);
KIRQL    NTAPI KeAcquireSpinLockRaiseToDpc(IN OUT PKSPIN_LOCK SpinLock);
VOID     NTAPI KeClearEvent(IN OUT PKEVENT Event);
KIRQL    NTAPI KeGetCurrentIrql(VOID);
NTSTATUS NTAPI KeDelayExecutionThread(IN KPROCESSOR_MODE WaitMode, IN BOOLEAN Alertable, IN PLARGE_INTEGER Interval);
VOID     NTAPI KeInitializeEvent(OUT PKEVENT Event, IN EVENT_TYPE Type, IN BOOLEAN State);
VOID     NTAPI KeInitializeMutex(OUT PKMUTEX Mutex, IN ULONG Level);
VOID     NTAPI KeInitializeSpinLock(OUT PKSPIN_LOCK SpinLock);
ULONGLONG NTAPI KeQueryInterruptTimePrecise(OUT ULONGLONG *QpcTimeStamp);
ULONGLONG NTAPI KeQueryUnbiasedInterruptTime(VOID);
LONG     NTAPI KeReadStateEvent(IN PKEVENT Event);
LONG     NTAPI KeReleaseMutex(IN OUT PKMUTEX Mutex, IN BOOLEAN Wait);
VOID     NTAPI KeReleaseSpinLock(IN OUT PKSPIN_LOCK SpinLock, IN KIRQL NewIrql);
SIZE_T   NTAPI RtlCompareMemory(IN CONST VOID *Source1, IN CONST VOID *Source2, IN SIZE_T Length);
VOID     NTAPI RtlInitUnicodeString(OUT PUNICODE_STRING DestinationString, IN PCWSTR SourceString OPTIONAL);
LONG     NTAPI KeSetEvent(IN OUT PKEVENT Event, IN LONG Increment, IN BOOLEAN Wait);
PVOID    NTAPI KeGetCurrentThread(VOID);
LONG     NTAPI KeSetPriorityThread(IN PVOID Thread, IN LONG Priority);
VOID     NTAPI KeStallExecutionProcessor(IN ULONG MicroSeconds);
NTSTATUS NTAPI KeWaitForSingleObject(
    IN PVOID Object,
    IN KWAIT_REASON WaitReason,
    IN KPROCESSOR_MODE WaitMode,
    IN BOOLEAN Alertable,
    IN PLARGE_INTEGER Timeout OPTIONAL);
PVOID    NTAPI MmAllocateContiguousMemorySpecifyCache(
    IN SIZE_T NumberOfBytes,
    IN PHYSICAL_ADDRESS LowestAcceptableAddress,
    IN PHYSICAL_ADDRESS HighestAcceptableAddress,
    IN PHYSICAL_ADDRESS BoundaryAddressMultiple OPTIONAL,
    IN MEMORY_CACHING_TYPE CacheType);
VOID     NTAPI MmFreeContiguousMemory(IN PVOID BaseAddress);
PHYSICAL_ADDRESS NTAPI MmGetPhysicalAddress(IN PVOID BaseAddress);
PVOID    NTAPI MmMapIoSpace(IN PHYSICAL_ADDRESS PhysicalAddress, IN SIZE_T NumberOfBytes, IN MEMORY_CACHING_TYPE CacheType);
PVOID    NTAPI MmMapLockedPagesSpecifyCache(
    IN PMDL MemoryDescriptorList,
    IN KPROCESSOR_MODE AccessMode,
    IN MEMORY_CACHING_TYPE CacheType,
    IN PVOID RequestedAddress OPTIONAL,
    IN ULONG BugCheckOnFailure,
    IN ULONG Priority);
VOID     NTAPI MmUnmapIoSpace(IN PVOID BaseAddress, IN SIZE_T NumberOfBytes);

static inline PVOID MmGetSystemAddressForMdlSafe(IN PMDL Mdl, IN ULONG Priority)
{
    if (!Mdl)
        return NULL;
    if (Mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL))
        return Mdl->MappedSystemVa;
    return MmMapLockedPagesSpecifyCache(Mdl, KernelMode, MmCached, NULL, FALSE, Priority);
}
typedef struct _GUID {
    ULONG  Data1;
    USHORT Data2;
    USHORT Data3;
    UCHAR  Data4[8];
} GUID, *PGUID, *LPGUID;
typedef const GUID *LPCGUID;
_Static_assert(sizeof(GUID) == 16, "GUID size");

typedef ULONG EXECUTION_STATE;
#define ES_SYSTEM_REQUIRED  ((EXECUTION_STATE)0x00000001UL)
#define ES_DISPLAY_REQUIRED ((EXECUTION_STATE)0x00000002UL)
#define ES_USER_PRESENT     ((EXECUTION_STATE)0x00000004UL)
#define ES_CONTINUOUS       ((EXECUTION_STATE)0x80000000UL)

typedef NTSTATUS (NTAPI *PPOWER_SETTING_CALLBACK)(
    IN LPCGUID SettingGuid,
    IN PVOID   Value,
    IN ULONG   ValueLength,
    IN PVOID   Context OPTIONAL);

NTSTATUS NTAPI PoCallDriver(IN PDEVICE_OBJECT DeviceObject, IN OUT PIRP Irp);
NTSTATUS NTAPI PoRegisterPowerSettingCallback(
    IN PDEVICE_OBJECT           DeviceObject OPTIONAL,
    IN LPCGUID                  SettingGuid,
    IN PPOWER_SETTING_CALLBACK  Callback,
    IN PVOID                    Context OPTIONAL,
    OUT PVOID                  *Handle OPTIONAL);
VOID     NTAPI PoSetSystemState(IN EXECUTION_STATE Flags);
VOID     NTAPI PoStartNextPowerIrp(IN OUT PIRP Irp);
NTSTATUS NTAPI PoUnregisterPowerSettingCallback(IN PVOID Handle);
NTSTATUS NTAPI PsCreateSystemThread(
    OUT PHANDLE ThreadHandle,
    IN ACCESS_MASK DesiredAccess,
    IN POBJECT_ATTRIBUTES ObjectAttributes OPTIONAL,
    IN HANDLE ProcessHandle OPTIONAL,
    OUT PVOID ClientId OPTIONAL,
    IN PKSTART_ROUTINE StartRoutine,
    IN PVOID StartContext);
NTSTATUS NTAPI PsTerminateSystemThread(IN NTSTATUS ExitStatus);
NTSTATUS NTAPI ZwClose(IN HANDLE Handle);
NTSTATUS NTAPI ZwCreateKey(
    OUT PHANDLE KeyHandle,
    IN ACCESS_MASK DesiredAccess,
    IN POBJECT_ATTRIBUTES ObjectAttributes,
    IN ULONG TitleIndex,
    IN PUNICODE_STRING Class OPTIONAL,
    IN ULONG CreateOptions,
    OUT PULONG Disposition OPTIONAL);
NTSTATUS NTAPI ZwSetValueKey(
    IN HANDLE KeyHandle,
    IN PUNICODE_STRING ValueName,
    IN ULONG TitleIndex OPTIONAL,
    IN ULONG Type,
    IN PVOID Data OPTIONAL,
    IN ULONG DataSize);
NTSTATUS NTAPI ZwWaitForSingleObject(IN HANDLE Handle, IN BOOLEAN Alertable, IN PLARGE_INTEGER Timeout OPTIONAL);

static inline VOID ExInitializeFastMutex(OUT PFAST_MUTEX FastMutex)
{
    FastMutex->Count = 1;
    FastMutex->Owner = NULL;
    FastMutex->Contention = 0;
    FastMutex->OldIrql = 0;
    KeInitializeEvent(&FastMutex->Event, SynchronizationEvent, FALSE);
}

/* Imported HIDCLASS.SYS routine */
NTSTATUS NTAPI HidRegisterMinidriver(IN PJ6P_HID_MINIDRIVER_REGISTRATION MinidriverRegistration);

/* Battery Class Driver (battc.sys) definitions verified against WDK batclass.h & poclass.h */
#define BATTERY_CLASS_MAJOR_VERSION      0x0001U
#define BATTERY_CLASS_MINOR_VERSION      0x0000U
#define BATTERY_CLASS_MINOR_VERSION_1    0x0001U

#define BATTERY_SYSTEM_BATTERY           0x80000000UL
#define BATTERY_CAPACITY_RELATIVE        0x40000000UL
#define BATTERY_SEALED                   0x10000000UL

#define BATTERY_UNKNOWN_CAPACITY         0xFFFFFFFFUL
#define BATTERY_UNKNOWN_TIME             0xFFFFFFFFUL
#define BATTERY_UNKNOWN_VOLTAGE          0xFFFFFFFFUL
#define BATTERY_UNKNOWN_RATE             ((LONG)0x80000000L)

#define BATTERY_POWER_ON_LINE            0x00000001UL
#define BATTERY_DISCHARGING              0x00000002UL
#define BATTERY_CHARGING                 0x00000004UL
#define BATTERY_CRITICAL                 0x00000008UL

#define BATTERY_TAG_INVALID              0x00000000UL
#define MAX_BATTERY_STRING_SIZE          128U

typedef enum _BATTERY_QUERY_INFORMATION_LEVEL {
    BatteryInformation = 0,
    BatteryGranularityInformation,
    BatteryTemperature,
    BatteryEstimatedTime,
    BatteryDeviceName,
    BatteryManufactureDate,
    BatteryManufactureName,
    BatteryUniqueID,
    BatterySerialNumber
} BATTERY_QUERY_INFORMATION_LEVEL;

typedef enum _BATTERY_SET_INFORMATION_LEVEL {
    BatteryCriticalBias = 0,
    BatteryCharge,
    BatteryDischarge,
    BatteryChargingSource,
    BatteryChargerId,
    BatteryChargerStatus
} BATTERY_SET_INFORMATION_LEVEL;

typedef struct _BATTERY_INFORMATION {
    ULONG Capabilities;
    UCHAR Technology;
    UCHAR Reserved[3];
    UCHAR Chemistry[4];
    ULONG DesignedCapacity;
    ULONG FullChargedCapacity;
    ULONG DefaultAlert1;
    ULONG DefaultAlert2;
    ULONG CriticalBias;
    ULONG CycleCount;
} BATTERY_INFORMATION, *PBATTERY_INFORMATION;

typedef struct _BATTERY_REPORTING_SCALE {
    ULONG Granularity;
    ULONG Capacity;
} BATTERY_REPORTING_SCALE, *PBATTERY_REPORTING_SCALE;

typedef struct _BATTERY_STATUS {
    ULONG PowerState;
    ULONG Capacity;
    ULONG Voltage;
    LONG  Rate;
} BATTERY_STATUS, *PBATTERY_STATUS;

typedef struct _BATTERY_NOTIFY {
    ULONG PowerState;
    ULONG LowCapacity;
    ULONG HighCapacity;
} BATTERY_NOTIFY, *PBATTERY_NOTIFY;

typedef NTSTATUS (NTAPI *PBCLASS_QUERY_TAG_CALLBACK)(IN PVOID Context, OUT PULONG BatteryTag);
typedef NTSTATUS (NTAPI *PBCLASS_QUERY_INFORMATION_CALLBACK)(
    IN PVOID Context,
    IN ULONG BatteryTag,
    IN BATTERY_QUERY_INFORMATION_LEVEL Level,
    IN LONG AtRate,
    OUT PVOID Buffer,
    IN ULONG BufferLength,
    OUT PULONG ReturnedLength);
typedef NTSTATUS (NTAPI *PBCLASS_SET_INFORMATION_CALLBACK)(
    IN PVOID Context,
    IN ULONG BatteryTag,
    IN BATTERY_SET_INFORMATION_LEVEL Level,
    IN PVOID Buffer OPTIONAL);
typedef NTSTATUS (NTAPI *PBCLASS_QUERY_STATUS_CALLBACK)(
    IN PVOID Context,
    IN ULONG BatteryTag,
    OUT PBATTERY_STATUS BatteryStatus);
typedef NTSTATUS (NTAPI *PBCLASS_SET_STATUS_NOTIFY_CALLBACK)(
    IN PVOID Context,
    IN ULONG BatteryTag,
    IN PBATTERY_NOTIFY BatteryNotify);
typedef NTSTATUS (NTAPI *PBCLASS_DISABLE_STATUS_NOTIFY_CALLBACK)(IN PVOID Context);

typedef struct _BATTERY_MINIPORT_INFO_V1_1 {
    USHORT                                 MajorVersion;
    USHORT                                 MinorVersion;
    PVOID                                  Context;
    PBCLASS_QUERY_TAG_CALLBACK             QueryTag;
    PBCLASS_QUERY_INFORMATION_CALLBACK     QueryInformation;
    PBCLASS_SET_INFORMATION_CALLBACK       SetInformation;
    PBCLASS_QUERY_STATUS_CALLBACK          QueryStatus;
    PBCLASS_SET_STATUS_NOTIFY_CALLBACK     SetStatusNotify;
    PBCLASS_DISABLE_STATUS_NOTIFY_CALLBACK DisableStatusNotify;
    PDEVICE_OBJECT                         Pdo;
    PUNICODE_STRING                        DeviceName;
    PDEVICE_OBJECT                         Fdo;
} BATTERY_MINIPORT_INFO_V1_1, *PBATTERY_MINIPORT_INFO_V1_1;

_Static_assert(sizeof(BATTERY_INFORMATION) == 0x24, "BATTERY_INFORMATION size");
_Static_assert(sizeof(BATTERY_REPORTING_SCALE) == 0x08, "BATTERY_REPORTING_SCALE size");
_Static_assert(sizeof(BATTERY_STATUS) == 0x10, "BATTERY_STATUS size");
_Static_assert(sizeof(BATTERY_NOTIFY) == 0x0C, "BATTERY_NOTIFY size");
_Static_assert(sizeof(BATTERY_MINIPORT_INFO_V1_1) == 0x58, "ARM64 BATTERY_MINIPORT_INFO_V1_1 size");

NTSTATUS NTAPI BatteryClassInitializeDevice(IN PBATTERY_MINIPORT_INFO_V1_1 MiniportInfo, OUT PVOID *ClassData);
NTSTATUS NTAPI BatteryClassUnload(IN PVOID ClassData);
NTSTATUS NTAPI BatteryClassIoctl(IN PVOID ClassData, IN OUT PIRP Irp);
NTSTATUS NTAPI BatteryClassStatusNotify(IN PVOID ClassData);
NTSTATUS NTAPI BatteryClassSystemControl(
    IN PVOID ClassData,
    IN PVOID WmiLibContext,
    IN PDEVICE_OBJECT DeviceObject,
    IN OUT PIRP Irp,
    OUT PVOID Disposition);

#ifndef KeAcquireSpinLock
#define KeAcquireSpinLock(SpinLock, OldIrql) (*(OldIrql) = KeAcquireSpinLockRaiseToDpc(SpinLock))
#endif

static inline ULONG J6pReadReg32(volatile ULONG *Reg)
{
    ULONG v = *Reg;
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}

static inline VOID J6pWriteReg32(volatile ULONG *Reg, ULONG Val)
{
    __asm__ volatile("dsb sy" ::: "memory");
    *Reg = Val;
    __asm__ volatile("dsb sy" ::: "memory");
}

#define J6P_FB_DIAG_PHYS   0xA9000000ULL
#define J6P_FB_DIAG_SPAN   0x0002E000U /* Covers rows 0..63 at 720x4=2880 B/row (0x2D000 B) */
#define J6P_FB_DIAG_WIDTH  720U

static inline VOID J6pDrawDiagBarRow(PUCHAR FbBase, ULONG RowStart, ULONG Quad, ULONG Color)
{
#ifdef J6P_SHUTDOWN_DIAG_BARS
    if (!FbBase || Quad > 3U || RowStart > 48U)
        return;
    ULONG x0 = Quad * 180U;
    ULONG x1 = x0 + 180U;
    volatile ULONG *fb = (volatile ULONG *)FbBase;
    for (ULONG y = RowStart; y < RowStart + 16U; ++y) {
        ULONG row = y * J6P_FB_DIAG_WIDTH;
        for (ULONG x = x0; x < x1; ++x)
            fb[row + x] = Color;
    }
    __asm__ volatile("dsb sy" ::: "memory");
#else
    (void)FbBase;
    (void)RowStart;
    (void)Quad;
    (void)Color;
#endif
}

static inline VOID J6pDrawDiagBar(PUCHAR FbBase, ULONG Quad, ULONG Color)
{
    J6pDrawDiagBarRow(FbBase, 32U, Quad, Color);
}

#endif /* _ARM64_WDM_COMPAT_H_ */
