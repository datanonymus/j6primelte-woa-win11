/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Standalone Windows 11 ARM64 WDM Battery Miniclass Driver for Galaxy J6+ (SM-J610F / j6primelte)
 * Hardware ID: ACPI\J6PBATT
 *
 * Phase 4C: Fuel Gauge (0x3B) read-only + Dynamic S2MU005 (0x3D) hot-plug
 * OTG <-> charging state machine guarded by a strict 17-register whitelist:
 *   - S2MU005-FG  (0x3B, i2c@11): SDA = GPIO 0 (0x01000000),  SCL = GPIO 1 (0x01001000)
 *       0x04 RVBAT  (16-bit LE): mV  = (raw * 1000) >> 13
 *       0x06 RCURCC (16-bit LE): mA  = -((int16)raw * 1000) >> 12
 *       0x08 RSOC   (16-bit LE): %x10 = (raw * 1000) >> 14
 *   - S2MU005-CHG (0x3D, i2c@13): SDA = GPIO 18 (0x01012000), SCL = GPIO 19 (0x01013000)
 *       0x08 CHGR_STATUS0: BIT7 = VBUS, BIT5 = VMID_OK, BIT4 = CHG
 *       0x0B CHGR_STATUS3: bits[3:0] = EVENT (0 = OK, 1 = TSD, 2 = Foldback, 3 = VOVP)
 *       0x0E CHGR_CTRL0:   bits[2:0] = OP_MODE (0x04 = OTG, 0x02 = CHG), BIT4 = EN_CHG
 *       0x49 MUIC_ADC:     BIT7 = conversion busy, bits[4:0] = ID (0x00 = GND/OTG, 0x1F = OPEN)
 *       0x4A MUIC_DEV1:    BIT6 = DCP, BIT5 = CDP, BIT4 = T1/T2, BIT2 = SDP
 *
 * Maps ONLY the 4 individual 4 KB TLMM pages to avoid conflicting with TCS0 / BTNS.
 */
#include "../common/arm64_wdm_compat.h"

#define J6P_BATT_TAG            0x5442364AU /* 'J6BT' */
#define J6P_TLMM_PAGE_SIZE      0x00001000U

#define J6P_FG_SDA_PHYS         0x01000000ULL /* GPIO 0  */
#define J6P_FG_SCL_PHYS         0x01001000ULL /* GPIO 1  */
#define J6P_CHG_SDA_PHYS        0x01012000ULL /* GPIO 18 */
#define J6P_CHG_SCL_PHYS        0x01013000ULL /* GPIO 19 */

#define J6P_FG_ADDR7            0x3BU
#define J6P_CHG_ADDR7           0x3DU

#define S2MU005_FG_REG_RVBAT    0x04U
#define S2MU005_FG_REG_RCURCC   0x06U
#define S2MU005_FG_REG_RSOC     0x08U
#define S2MU005_CHG_REG_STATUS0 0x08U
#define S2MU005_CHG_REG_STATUS3 0x0BU
#define S2MU005_CHG_REG_CTRL0   0x0EU
#define S2MU005_MUIC_REG_ADC    0x49U
#define S2MU005_MUIC_REG_DEV1   0x4AU
#define S2MU005_CHGR_VBUS       0x80U
#define S2MU005_CHGR_VMID       0x20U
#define S2MU005_CHGR_CHG        0x10U

#define J6P_DIAG_HAS_SM_STATE   0x08000000U /* AckMask bit 27 */

typedef enum _J6P_SM_STATE {
    J6P_STATE_IDLE           = 0U,
    J6P_STATE_OTG            = 1U,
    J6P_STATE_CHG_DCP        = 2U,
    J6P_STATE_CHG_CDP        = 3U,
    J6P_STATE_CHG_SDP        = 4U,
    J6P_STATE_FAULT_COOLDOWN = 5U,
    J6P_STATE_SHUTDOWN       = 6U
} J6P_SM_STATE;

typedef enum _J6P_FAULT_REASON {
    J6P_FAULT_NONE            = 0U,
    J6P_FAULT_DETACH_ADC      = 1U,
    J6P_FAULT_ST3             = 2U,
    J6P_FAULT_VBUS_UNEXPECTED = 3U,
    J6P_FAULT_VMID_DROP       = 4U,
    J6P_FAULT_OPMODE_LOST     = 5U,
    J6P_FAULT_I2C_WRITE_ERR   = 6U,
    J6P_FAULT_WHITELIST_DENY  = 7U
} J6P_FAULT_REASON;

#define J6P_DESIGN_CAP_MWH      12705U /* 3300 mAh * 3.85 V */
#define J6P_ALERT1_MWH          635U   /* ~5%  */
#define J6P_ALERT2_MWH          1270U  /* ~10% */

#define IOCTL_J6P_BATT_DIAG_READ    0x00226000U /* CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_READ_ACCESS) */
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184L)
#define J6P_BATT_DIAG_REG_COUNT     24U

typedef struct _J6P_BATT_DIAG_DATA {
    ULONG  Version;
    ULONG  AckMask;
    UCHAR  Regs[J6P_BATT_DIAG_REG_COUNT];
    USHORT RawVbat;
    USHORT RawCur;
    USHORT RawSoc;
    USHORT Reserved;
} J6P_BATT_DIAG_DATA, *PJ6P_BATT_DIAG_DATA;
_Static_assert(sizeof(J6P_BATT_DIAG_DATA) == 40, "J6P_BATT_DIAG_DATA must be 40 bytes");

typedef struct _J6P_BATT_EXT {
    PDEVICE_OBJECT LowerDevice;
    PDEVICE_OBJECT Pdo;
    PDEVICE_OBJECT Fdo;
    PVOID          ClassData;
    IO_REMOVE_LOCK RemoveLock;

    PUCHAR         FgSdaPage;
    PUCHAR         FgSclPage;
    PUCHAR         ChgSdaPage;
    PUCHAR         ChgSclPage;

    FAST_MUTEX     I2cMutex;
    KSPIN_LOCK     StateLock;
    KEVENT         StopEvent;
    HANDLE         PollThread;

    ULONG          BatteryTag;
    ULONG          LastPowerState;
    ULONG          LastCapacityMwh;
    ULONG          LastVoltageMv;
    LONG           LastRateMw;
    ULONG          LastSocPct;
    BOOLEAN        HasGoodSample;
    BOOLEAN        ClassReady;
    BOOLEAN        NotifyEnabled;
    BATTERY_NOTIFY Notify;

    volatile LONG  ShuttingDown;
    BOOLEAN        ShutdownRegistered;
    UCHAR          DriverState;
    UCHAR          LastFaultReason;
    UCHAR          OtgToggleCount;
    UCHAR          WriteErrCount;
    UCHAR          OtgAttachDeb;
    UCHAR          ChgSettleTicks;
    UCHAR          CooldownTicks;
    BOOLEAN        CooldownNeedOpen;
    UCHAR          PostOtgSkipVbusTicks;
    UCHAR          FastTickCount;
    BOOLEAN        ThermalFoldback;
} J6P_BATT_EXT, *PJ6P_BATT_EXT;

static NTSTATUS CompleteIrp(PIRP Irp, NTSTATUS Status, ULONG_PTR Info)
{
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static SIZE_T WideStrLenBytes(CONST WCHAR *Str)
{
    SIZE_T n = 0;
    while (Str[n] != 0)
        ++n;
    return n * sizeof(WCHAR);
}

/* ------------------------------------------------------------------------- */
/* Open-drain bit-bang I2C (0x3B read-only; 0x3D strict 17-reg whitelist)    */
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

static BOOLEAN I2cReadReg16Le(PUCHAR Sda, PUCHAR Scl, UCHAR Addr7, UCHAR Reg, USHORT *OutVal)
{
    if (!Sda || !Scl || !OutVal)
        return FALSE;
    volatile ULONG *sdaCfg = (volatile ULONG *)Sda;
    volatile ULONG *sclCfg = (volatile ULONG *)Scl;
    UCHAR lo = 0, hi = 0;
    BOOLEAN ok;

    J6pWriteReg32(sdaCfg, (J6pReadReg32(sdaCfg) & ~0x3FFU) | 0x3U);
    J6pWriteReg32(sclCfg, (J6pReadReg32(sclCfg) & ~0x3FFU) | 0x3U);
    I2cStart(Sda, Scl);
    ok  = I2cWriteByte(Sda, Scl, (UCHAR)(Addr7 << 1));
    ok &= I2cWriteByte(Sda, Scl, Reg);
    if (ok) {
        I2cStart(Sda, Scl);
        ok = I2cWriteByte(Sda, Scl, (UCHAR)((Addr7 << 1) | 1U));
        if (ok) {
            lo = I2cReadByte(Sda, Scl, TRUE);
            hi = I2cReadByte(Sda, Scl, FALSE);
        }
    }
    I2cStop(Sda, Scl);
    *OutVal = (USHORT)((USHORT)lo | ((USHORT)hi << 8));
    return ok;
}

static VOID RecordWriteFault(PJ6P_BATT_EXT Ext, UCHAR Reason)
{
    Ext->LastFaultReason = Reason;
    if (Ext->WriteErrCount < 15U)
        Ext->WriteErrCount++;
}

static BOOLEAN IsRegWriteAllowed(UCHAR Addr7, UCHAR Reg, UCHAR Val)
{
    /* NEVER allow writes to Fuel Gauge (0x3B) or any slave other than S2MU005-CHG (0x3D) */
    if (Addr7 != J6P_CHG_ADDR7)
        return FALSE;

    switch (Reg) {
    case 0x01U: /* SC_INT_MASK */
    case 0x29U: /* FC/PRE_CHG timers */
    case 0x60U: /* SELFDIS_CFG3 */
    case 0x0FU: /* MIVR */
    case 0x12U: /* OTG_CTRL4 */
    case 0x13U: /* VMID_BST */
    case 0x19U: /* OSC_BST */
    case 0x1AU: /* WDT / MIVR_EN */
    case 0x1DU: /* T_EN_OTG */
    case 0x88U: /* OTG OCP debounce */
    case 0xB8U: /* MUIC_CTRL3 (ADC mode) */
        return TRUE;

    case 0x0EU: /* CHG_CTRL0: only OP_MODE=CHG(2) or OTG(4), EN_CHG=1, reserved[7:5]&bit3=0 */
        return (BOOLEAN)((((Val & 0x07U) == 0x02U) || ((Val & 0x07U) == 0x04U)) &&
                         ((Val & 0x10U) != 0U) &&
                         ((Val & 0xE8U) == 0U));

    case 0x10U: /* IIN_LIMIT: <= 1000 mA (0x12) */
        return (BOOLEAN)((Val & 0x3FU) <= 0x12U);

    case 0x14U: /* COOL_CHG: <= 1000 mA (0x13), preserve bits[7:6] */
        return (BOOLEAN)((Val & 0x3FU) <= 0x13U);

    case 0x15U: /* FAST_CHG: <= 1150 mA (0x16) */
        return (BOOLEAN)((Val & 0x3FU) <= 0x16U);

    case 0xB2U: /* MUIC_CTRL1: always keep SWITCH_OPEN (BIT4) = 1 */
        return (BOOLEAN)((Val & 0x10U) != 0U);

    case 0xB5U: /* MUIC_SW_CTRL: only USB (0x24) or OPEN (0x00) */
        return (BOOLEAN)(((Val & 0xFCU) == 0x24U) || ((Val & 0xFCU) == 0x00U));

    default:
        /* Hard deny everything else (incl. 0x16 VBAT_REG, 0x1C, 0x57, 0x59, 0x7C, 0xA1) */
        return FALSE;
    }
}

static BOOLEAN I2cWriteReg8(PJ6P_BATT_EXT Ext, UCHAR Addr7, UCHAR Reg, UCHAR Val)
{
    if (!IsRegWriteAllowed(Addr7, Reg, Val)) {
        RecordWriteFault(Ext, (UCHAR)J6P_FAULT_WHITELIST_DENY);
        return FALSE;
    }
    if (!Ext->ChgSdaPage || !Ext->ChgSclPage) {
        RecordWriteFault(Ext, (UCHAR)J6P_FAULT_I2C_WRITE_ERR);
        return FALSE;
    }

    PUCHAR sda = Ext->ChgSdaPage;
    PUCHAR scl = Ext->ChgSclPage;
    volatile ULONG *sdaCfg = (volatile ULONG *)sda;
    volatile ULONG *sclCfg = (volatile ULONG *)scl;
    BOOLEAN ok;

    J6pWriteReg32(sdaCfg, (J6pReadReg32(sdaCfg) & ~0x3FFU) | 0x3U);
    J6pWriteReg32(sclCfg, (J6pReadReg32(sclCfg) & ~0x3FFU) | 0x3U);
    I2cStart(sda, scl);
    ok  = I2cWriteByte(sda, scl, (UCHAR)(Addr7 << 1));
    ok &= I2cWriteByte(sda, scl, Reg);
    ok &= I2cWriteByte(sda, scl, Val);
    I2cStop(sda, scl);

    if (!ok) {
        RecordWriteFault(Ext, (UCHAR)J6P_FAULT_I2C_WRITE_ERR);
        return FALSE;
    }
    return TRUE;
}

static BOOLEAN I2cModifyReg8(PJ6P_BATT_EXT Ext, UCHAR Reg, UCHAR Mask, UCHAR Val)
{
    UCHAR cur = 0U;
    if (!I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, Reg, &cur)) {
        RecordWriteFault(Ext, (UCHAR)J6P_FAULT_I2C_WRITE_ERR);
        return FALSE;
    }
    UCHAR next = (UCHAR)((cur & (UCHAR)(~Mask)) | (Val & Mask));
    if (next == cur)
        return TRUE;
    return I2cWriteReg8(Ext, J6P_CHG_ADDR7, Reg, next);
}

/* ------------------------------------------------------------------------- */
/* S2MU005 Phase 4C Hardware Sequences (caller MUST hold Ext->I2cMutex)      */
/* ------------------------------------------------------------------------- */
static VOID TurnOnOtgSafe(PJ6P_BATT_EXT Ext)
{
    LARGE_INTEGER delay5ms;
    delay5ms.QuadPart = -50000LL; /* 5 ms relative */

    /* 4 baseline steps matching J6+ stock init & UEFI J6pWcnssDxe */
    (void)I2cModifyReg8(Ext, 0x60U, 0x80U, 0x80U); /* SELFDIS_CFG3 */
    (void)I2cModifyReg8(Ext, 0x29U, 0x80U, 0x00U); /* disable FC_CHG/PRE_CHG timers */
    (void)I2cModifyReg8(Ext, 0xB8U, 0x04U, 0x00U); /* ADC CONTINUOUS */
    (void)I2cModifyReg8(Ext, 0x01U, 0x20U, 0x00U); /* unmask VMID_M */

    /* WDT OFF & lock MUIC switch to USB (AUTO_SW=0) before raising 5.1V VBUS */
    (void)I2cModifyReg8(Ext, 0x1AU, 0x03U, 0x01U);
    (void)I2cModifyReg8(Ext, 0xB5U, 0xFCU, 0x24U);
    (void)I2cModifyReg8(Ext, 0xB2U, 0x14U, 0x10U);

    /* Safe boost transition */
    (void)I2cModifyReg8(Ext, 0x1DU, 0x0CU, 0x00U); /* T_EN_OTG = 0 */
    (void)I2cModifyReg8(Ext, 0x12U, 0x20U, 0x20U); /* OTG SCP off */
    (void)I2cModifyReg8(Ext, 0x0EU, 0x17U, 0x14U); /* OP_MODE = OTG, EN_CHG = 1 */
    (void)I2cModifyReg8(Ext, 0x88U, 0x0CU, 0x0CU); /* OCP debounce 1 ms */

    KeDelayExecutionThread(KernelMode, FALSE, &delay5ms);

    (void)I2cModifyReg8(Ext, 0x1DU, 0x0CU, 0x04U); /* T_EN_OTG = 1 */
    (void)I2cModifyReg8(Ext, 0x12U, 0x20U, 0x00U); /* OTG SCP on */
    (void)I2cModifyReg8(Ext, 0x19U, 0x60U, 0x40U); /* boost osc 1 MHz */
    (void)I2cModifyReg8(Ext, 0x12U, 0x1CU, 0x1CU); /* OCP 1.5 A + OCP_SW_OFF=1 */
    (void)I2cModifyReg8(Ext, 0x13U, 0x1FU, 0x16U); /* VMID 5.1 V */

    Ext->OtgToggleCount = (UCHAR)((Ext->OtgToggleCount + 1U) & 0x0FU);
}

static VOID TurnOffOtgSafe(PJ6P_BATT_EXT Ext, BOOLEAN SetOneShot)
{
    UCHAR c0 = 0U;
    (void)I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_CTRL0, &c0);

    if (Ext->DriverState == (UCHAR)J6P_STATE_OTG || ((c0 & 0x07U) == 0x04U)) {
        (void)I2cModifyReg8(Ext, 0x0EU, 0x17U, 0x12U); /* OP_MODE = CHG, EN_CHG = 1 */
        (void)I2cModifyReg8(Ext, 0x88U, 0x0CU, 0x08U); /* OCP debounce 100 us */
        (void)I2cModifyReg8(Ext, 0x01U, 0x20U, 0x20U); /* mask VMID_M */
        (void)I2cModifyReg8(Ext, 0xB2U, 0x14U, 0x14U); /* SWITCH_OPEN=1, AUTO_SW=1 */
        (void)I2cModifyReg8(Ext, 0xB5U, 0xFCU, 0x00U); /* MANSW_OPEN */
        Ext->OtgToggleCount = (UCHAR)((Ext->OtgToggleCount + 1U) & 0x0FU);
    }

    if (SetOneShot)
        (void)I2cModifyReg8(Ext, 0xB8U, 0x04U, 0x04U); /* ONE_SHOT for clean shutdown/LPM */
}

static VOID ApplyChargeProfile(PJ6P_BATT_EXT Ext, BOOLEAN HighRate)
{
    (void)I2cModifyReg8(Ext, 0x1AU, 0x83U, 0x81U); /* MIVR_EN=1, WDT=OFF */
    (void)I2cModifyReg8(Ext, 0x0FU, 0x70U, 0x10U); /* MIVR = 4300 mV (DTS & aboot) */

    if (HighRate) {
        (void)I2cModifyReg8(Ext, 0x10U, 0x3FU, 0x12U); /* IIN  = 1000 mA */
        (void)I2cModifyReg8(Ext, 0x15U, 0x3FU, 0x16U); /* FAST = 1150 mA */
        (void)I2cModifyReg8(Ext, 0x14U, 0x3FU, 0x13U); /* COOL = 1000 mA */
        (void)I2cModifyReg8(Ext, 0x0EU, 0x17U, 0x12U); /* OP_MODE = CHG, EN_CHG = 1 */
    } else {
        (void)I2cModifyReg8(Ext, 0x10U, 0x3FU, 0x08U); /* IIN  = 500 mA */
        (void)I2cModifyReg8(Ext, 0x15U, 0x3FU, 0x09U); /* FAST = 500 mA */
        (void)I2cModifyReg8(Ext, 0x14U, 0x3FU, 0x09U); /* COOL = 500 mA */
    }
}

static UCHAR ClassifyChargerState(UCHAR Dev1)
{
    if ((Dev1 & 0x50U) != 0U) /* DCP (0x40) or T1/T2 (0x10) */
        return (UCHAR)J6P_STATE_CHG_DCP;
    if ((Dev1 & 0x20U) != 0U) /* CDP (0x20) */
        return (UCHAR)J6P_STATE_CHG_CDP;
    return (UCHAR)J6P_STATE_CHG_SDP;
}

static VOID StepStateMachine(PJ6P_BATT_EXT Ext, OUT PBOOLEAN StateChanged)
{
    UCHAR adc = 0U, dev1 = 0U, st0 = 0U, st3 = 0U, c0 = 0U;
    BOOLEAN ok;

    *StateChanged = FALSE;

    ExAcquireFastMutex(&Ext->I2cMutex);
    if (__atomic_load_n(&Ext->ShuttingDown, __ATOMIC_SEQ_CST) != 0L) {
        ExReleaseFastMutex(&Ext->I2cMutex);
        return;
    }

    ok  = I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_MUIC_REG_ADC,    &adc);
    ok &= I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_MUIC_REG_DEV1,   &dev1);
    ok &= I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_STATUS0, &st0);
    ok &= I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_STATUS3, &st3);
    ok &= I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_CTRL0,   &c0);
    if (!ok) {
        ExReleaseFastMutex(&Ext->I2cMutex);
        return;
    }

    BOOLEAN adcValid = (BOOLEAN)((adc & 0x80U) == 0U);
    UCHAR   adcCode  = (UCHAR)(adc & 0x1FU);
    UCHAR   ev       = (UCHAR)(st3 & 0x0FU);
    BOOLEAN vbusOk   = (BOOLEAN)((st0 & S2MU005_CHGR_VBUS) != 0U);
    BOOLEAN vmidOk   = (BOOLEAN)((st0 & S2MU005_CHGR_VMID) != 0U);
    UCHAR   opMode   = (UCHAR)(c0 & 0x07U);
    UCHAR   prev     = Ext->DriverState;

    if (Ext->PostOtgSkipVbusTicks > 0U) {
        Ext->PostOtgSkipVbusTicks--;
        vbusOk = FALSE; /* let VMID output cap discharge before trusting VBUS_OK */
    }

    switch (Ext->DriverState) {
    case J6P_STATE_OTG:
        if (adcValid && (adcCode != 0x00U)) {
            /* Immediate cut on OTG detach (0 debounce) */
            Ext->LastFaultReason = (UCHAR)J6P_FAULT_DETACH_ADC;
            TurnOffOtgSafe(Ext, FALSE);
            Ext->DriverState = (UCHAR)J6P_STATE_IDLE;
            Ext->PostOtgSkipVbusTicks = 1U;
            Ext->OtgAttachDeb = 0U;
        } else if ((ev != 0U) || vbusOk || !vmidOk || (opMode != 0x04U)) {
            /* Immediate cut on fault / unexpected VBUS / VMID drop / lost OP_MODE */
            if (ev != 0U)
                Ext->LastFaultReason = (UCHAR)J6P_FAULT_ST3;
            else if (vbusOk)
                Ext->LastFaultReason = (UCHAR)J6P_FAULT_VBUS_UNEXPECTED;
            else if (!vmidOk)
                Ext->LastFaultReason = (UCHAR)J6P_FAULT_VMID_DROP;
            else
                Ext->LastFaultReason = (UCHAR)J6P_FAULT_OPMODE_LOST;

            TurnOffOtgSafe(Ext, FALSE);
            Ext->DriverState = (UCHAR)J6P_STATE_FAULT_COOLDOWN;
            Ext->CooldownTicks = 10U; /* 5 s */
            Ext->CooldownNeedOpen = TRUE;
            Ext->PostOtgSkipVbusTicks = 1U;
            Ext->OtgAttachDeb = 0U;
        }
        break;

    case J6P_STATE_FAULT_COOLDOWN:
        if (adcValid && (adcCode == 0x1FU))
            Ext->CooldownNeedOpen = FALSE;
        if (Ext->CooldownTicks > 0U)
            Ext->CooldownTicks--;
        if (Ext->CooldownTicks == 0U && !Ext->CooldownNeedOpen && (ev == 0U)) {
            Ext->DriverState = (UCHAR)J6P_STATE_IDLE;
            Ext->OtgAttachDeb = 0U;
            Ext->ChgSettleTicks = 0U;
        }
        break;

    case J6P_STATE_IDLE:
        if (adcValid && (adcCode == 0x00U) && ((st0 & (S2MU005_CHGR_VBUS | S2MU005_CHGR_CHG)) == 0U) && (ev == 0U)) {
            Ext->ChgSettleTicks = 0U;
            if (++Ext->OtgAttachDeb >= 2U) {
                Ext->OtgAttachDeb = 0U;
                TurnOnOtgSafe(Ext);
                Ext->DriverState = (UCHAR)J6P_STATE_OTG;
            }
        } else if (vbusOk && (opMode != 0x04U)) {
            Ext->OtgAttachDeb = 0U;
            if ((ev == 1U) || (ev == 3U)) {
                ApplyChargeProfile(Ext, FALSE);
                Ext->LastFaultReason = (UCHAR)J6P_FAULT_ST3;
                Ext->DriverState = (UCHAR)J6P_STATE_FAULT_COOLDOWN;
                Ext->CooldownTicks = 10U;
                Ext->CooldownNeedOpen = FALSE;
            } else if (++Ext->ChgSettleTicks >= 2U) {
                UCHAR   target   = ClassifyChargerState(dev1);
                BOOLEAN foldback = (BOOLEAN)(ev == 2U);
                BOOLEAN highRate = (BOOLEAN)((target == (UCHAR)J6P_STATE_CHG_DCP ||
                                              target == (UCHAR)J6P_STATE_CHG_CDP) && !foldback);
                ApplyChargeProfile(Ext, highRate);
                Ext->ThermalFoldback = foldback;
                Ext->DriverState = target;
                Ext->ChgSettleTicks = 0U;
            }
        } else {
            Ext->OtgAttachDeb = 0U;
            Ext->ChgSettleTicks = 0U;
        }
        break;

    case J6P_STATE_CHG_DCP:
    case J6P_STATE_CHG_CDP:
    case J6P_STATE_CHG_SDP:
        if (!vbusOk) {
            ApplyChargeProfile(Ext, FALSE); /* restore safe 500/500 mA USB default */
            Ext->DriverState = (UCHAR)J6P_STATE_IDLE;
            Ext->ChgSettleTicks = 0U;
            Ext->ThermalFoldback = FALSE;
        } else if ((ev == 1U) || (ev == 3U)) {
            ApplyChargeProfile(Ext, FALSE);
            Ext->LastFaultReason = (UCHAR)J6P_FAULT_ST3;
            Ext->DriverState = (UCHAR)J6P_STATE_FAULT_COOLDOWN;
            Ext->CooldownTicks = 10U;
            Ext->CooldownNeedOpen = FALSE;
            Ext->ThermalFoldback = FALSE;
        } else {
            UCHAR   target   = ClassifyChargerState(dev1);
            BOOLEAN foldback = (BOOLEAN)(ev == 2U);
            if ((target != Ext->DriverState) || (foldback != Ext->ThermalFoldback)) {
                BOOLEAN highRate = (BOOLEAN)((target == (UCHAR)J6P_STATE_CHG_DCP ||
                                              target == (UCHAR)J6P_STATE_CHG_CDP) && !foldback);
                ApplyChargeProfile(Ext, highRate);
                Ext->ThermalFoldback = foldback;
                Ext->DriverState = target;
            }
        }
        break;

    default:
        break;
    }

    *StateChanged = (BOOLEAN)(Ext->DriverState != prev);
    ExReleaseFastMutex(&Ext->I2cMutex);
}

/* ------------------------------------------------------------------------- */
/* Hardware sampling (100% READ-ONLY, PASSIVE_LEVEL)                         */
/* ------------------------------------------------------------------------- */
static BOOLEAN SampleBattery(PJ6P_BATT_EXT Ext, OUT PBOOLEAN ShouldNotify)
{
    USHORT rawVbat = 0, rawCur = 0, rawSoc = 0;
    UCHAR  chgSt0 = 0, chgC0 = 0;
    BOOLEAN fgOk, chgOk;

    *ShouldNotify = FALSE;

    ExAcquireFastMutex(&Ext->I2cMutex);
    fgOk  = I2cReadReg16Le(Ext->FgSdaPage, Ext->FgSclPage, J6P_FG_ADDR7, S2MU005_FG_REG_RVBAT, &rawVbat);
    fgOk &= I2cReadReg16Le(Ext->FgSdaPage, Ext->FgSclPage, J6P_FG_ADDR7, S2MU005_FG_REG_RCURCC, &rawCur);
    fgOk &= I2cReadReg16Le(Ext->FgSdaPage, Ext->FgSclPage, J6P_FG_ADDR7, S2MU005_FG_REG_RSOC, &rawSoc);
    chgOk = I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_STATUS0, &chgSt0);
    (void)I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_CTRL0, &chgC0);
    ExReleaseFastMutex(&Ext->I2cMutex);

    if (!fgOk)
        return FALSE;

    /* Formulas verified against torvalds/linux drivers/power/supply/s2mu005-battery.c */
    ULONG mv = ((ULONG)rawVbat * 1000U) >> 13;
    LONG  ma = -(((LONG)(SHORT)rawCur) * 1000) >> 12;
    LONG  socSigned = (LONG)(SHORT)rawSoc;
    ULONG socX10 = (socSigned <= 0) ? 0U : (((ULONG)socSigned * 1000U) >> 14);
    if (socX10 > 1000U) socX10 = 1000U;
    ULONG socPct = (socX10 + 5U) / 10U;
    if (socPct > 100U) socPct = 100U;

    ULONG capMwh = (socX10 * J6P_DESIGN_CAP_MWH) / 1000U;
    LONG  rateMw = (ma * (LONG)mv) / 1000;
    if (rateMw < 0) rateMw = -rateMw;

    ULONG pwrState = 0;
    BOOLEAN vbus = FALSE;
    BOOLEAN chgActive = FALSE;
    if (chgOk && ((chgC0 & 0x07U) != 0x04U)) { /* ignore VBUS flag while in OTG boost mode */
        vbus = (BOOLEAN)((chgSt0 & S2MU005_CHGR_VBUS) != 0U);
        chgActive = (BOOLEAN)((chgSt0 & S2MU005_CHGR_CHG) != 0U);
    }
    if (vbus) {
        pwrState |= BATTERY_POWER_ON_LINE;
        if (chgActive || ma > 20)
            pwrState |= BATTERY_CHARGING;
    } else if (ma > 50) {
        pwrState |= BATTERY_POWER_ON_LINE | BATTERY_CHARGING;
    } else {
        pwrState |= BATTERY_DISCHARGING;
    }
    if (socPct <= 5U && !(pwrState & BATTERY_POWER_ON_LINE))
        pwrState |= BATTERY_CRITICAL;

    KIRQL irql;
    KeAcquireSpinLock(&Ext->StateLock, &irql);
    BOOLEAN changed = (!Ext->HasGoodSample ||
                       Ext->LastPowerState != pwrState ||
                       Ext->LastSocPct != socPct);
    if (Ext->NotifyEnabled) {
        if (Ext->Notify.PowerState != pwrState ||
            capMwh < Ext->Notify.LowCapacity ||
            capMwh > Ext->Notify.HighCapacity) {
            changed = TRUE;
        }
    }
    Ext->LastPowerState  = pwrState;
    Ext->LastCapacityMwh = capMwh;
    Ext->LastVoltageMv   = mv;
    Ext->LastRateMw      = (rateMw > 0) ? rateMw : BATTERY_UNKNOWN_RATE;
    Ext->LastSocPct      = socPct;
    Ext->HasGoodSample   = TRUE;
    KeReleaseSpinLock(&Ext->StateLock, irql);

    *ShouldNotify = changed;
    return TRUE;
}

static VOID NTAPI PollBatteryThread(PVOID Context)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Context;
    LARGE_INTEGER interval;
    interval.QuadPart = -5000000LL; /* 500 ms fast MUIC/OTG poll */

    while (KeWaitForSingleObject(&ext->StopEvent, Executive, KernelMode, FALSE, &interval) == STATUS_TIMEOUT) {
        BOOLEAN smChanged = FALSE;
        StepStateMachine(ext, &smChanged);

        ext->FastTickCount++;
        if (smChanged || (ext->FastTickCount >= 8U)) { /* 4 s slow Fuel Gauge poll or immediate on transition */
            BOOLEAN notify = FALSE;
            ext->FastTickCount = 0U;
            if (SampleBattery(ext, &notify) && (notify || smChanged) && ext->ClassReady && ext->ClassData)
                BatteryClassStatusNotify(ext->ClassData);
        }
    }

    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ------------------------------------------------------------------------- */
/* battc.sys Miniclass Callbacks                                             */
/* ------------------------------------------------------------------------- */
static NTSTATUS NTAPI BattQueryTag(IN PVOID Context, OUT PULONG BatteryTag)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Context;
    if (!BatteryTag)
        return STATUS_INVALID_PARAMETER;
    *BatteryTag = ext->BatteryTag;
    return (ext->BatteryTag != BATTERY_TAG_INVALID) ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

static NTSTATUS NTAPI BattQueryInformation(
    IN PVOID Context,
    IN ULONG BatteryTag,
    IN BATTERY_QUERY_INFORMATION_LEVEL Level,
    IN LONG AtRate,
    OUT PVOID Buffer,
    IN ULONG BufferLength,
    OUT PULONG ReturnedLength)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Context;
    UNREFERENCED_PARAMETER(AtRate);

    if (!ReturnedLength)
        return STATUS_INVALID_PARAMETER;
    *ReturnedLength = 0;
    if (BatteryTag == BATTERY_TAG_INVALID || BatteryTag != ext->BatteryTag)
        return STATUS_NO_SUCH_DEVICE;
    if (!Buffer)
        return STATUS_BUFFER_TOO_SMALL;

    switch (Level) {
    case BatteryInformation: {
        if (BufferLength < sizeof(BATTERY_INFORMATION))
            return STATUS_BUFFER_TOO_SMALL;
        PBATTERY_INFORMATION info = (PBATTERY_INFORMATION)Buffer;
        RtlZeroMemory(info, sizeof(*info));
        info->Capabilities        = BATTERY_SYSTEM_BATTERY | BATTERY_SEALED;
        info->Technology          = 1; /* Secondary rechargeable */
        info->Chemistry[0]        = 'L';
        info->Chemistry[1]        = 'I';
        info->Chemistry[2]        = 'O';
        info->Chemistry[3]        = 'N';
        info->DesignedCapacity    = J6P_DESIGN_CAP_MWH;
        info->FullChargedCapacity = J6P_DESIGN_CAP_MWH;
        info->DefaultAlert1       = J6P_ALERT1_MWH;
        info->DefaultAlert2       = J6P_ALERT2_MWH;
        info->CriticalBias        = 0;
        info->CycleCount          = 0;
        *ReturnedLength = (ULONG)sizeof(*info);
        return STATUS_SUCCESS;
    }
    case BatteryGranularityInformation: {
        if (BufferLength < sizeof(BATTERY_REPORTING_SCALE))
            return STATUS_BUFFER_TOO_SMALL;
        PBATTERY_REPORTING_SCALE scale = (PBATTERY_REPORTING_SCALE)Buffer;
        scale->Granularity = 13U; /* ~0.1% of 12,705 mWh */
        scale->Capacity    = J6P_DESIGN_CAP_MWH;
        *ReturnedLength = (ULONG)sizeof(*scale);
        return STATUS_SUCCESS;
    }
    case BatteryEstimatedTime: {
        if (BufferLength < sizeof(ULONG))
            return STATUS_BUFFER_TOO_SMALL;
        *(PULONG)Buffer = BATTERY_UNKNOWN_TIME;
        *ReturnedLength = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    case BatteryDeviceName: {
        static const WCHAR name[] = { 'J','6','P','-','S','2','M','U','0','0','5',0 };
        ULONG bytes = (ULONG)(WideStrLenBytes(name) + sizeof(WCHAR));
        if (BufferLength < bytes)
            return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, name, bytes);
        *ReturnedLength = bytes;
        return STATUS_SUCCESS;
    }
    case BatteryManufactureName: {
        static const WCHAR mfg[] = { 'S','a','m','s','u','n','g',0 };
        ULONG bytes = (ULONG)(WideStrLenBytes(mfg) + sizeof(WCHAR));
        if (BufferLength < bytes)
            return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, mfg, bytes);
        *ReturnedLength = bytes;
        return STATUS_SUCCESS;
    }
    case BatteryUniqueID: {
        static const WCHAR uid[] = { 'S','M','-','J','6','1','0','F','-','0',0 };
        ULONG bytes = (ULONG)(WideStrLenBytes(uid) + sizeof(WCHAR));
        if (BufferLength < bytes)
            return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, uid, bytes);
        *ReturnedLength = bytes;
        return STATUS_SUCCESS;
    }
    case BatterySerialNumber: {
        static const WCHAR sn[] = { 'J','6','1','0','F',0 };
        ULONG bytes = (ULONG)(WideStrLenBytes(sn) + sizeof(WCHAR));
        if (BufferLength < bytes)
            return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(Buffer, sn, bytes);
        *ReturnedLength = bytes;
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

static NTSTATUS NTAPI BattSetInformation(
    IN PVOID Context,
    IN ULONG BatteryTag,
    IN BATTERY_SET_INFORMATION_LEVEL Level,
    IN PVOID Buffer OPTIONAL)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryTag);
    UNREFERENCED_PARAMETER(Level);
    UNREFERENCED_PARAMETER(Buffer);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS NTAPI BattQueryStatus(
    IN PVOID Context,
    IN ULONG BatteryTag,
    OUT PBATTERY_STATUS BatteryStatus)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Context;
    if (!BatteryStatus)
        return STATUS_INVALID_PARAMETER;
    if (BatteryTag == BATTERY_TAG_INVALID || BatteryTag != ext->BatteryTag)
        return STATUS_NO_SUCH_DEVICE;

    BOOLEAN dummy = FALSE;
    (void)SampleBattery(ext, &dummy);

    BATTERY_STATUS localStatus;
    KIRQL irql;
    KeAcquireSpinLock(&ext->StateLock, &irql);
    if (ext->HasGoodSample) {
        localStatus.PowerState = ext->LastPowerState;
        localStatus.Capacity   = ext->LastCapacityMwh;
        localStatus.Voltage    = ext->LastVoltageMv;
        localStatus.Rate       = ext->LastRateMw;
    } else {
        localStatus.PowerState = BATTERY_POWER_ON_LINE;
        localStatus.Capacity   = BATTERY_UNKNOWN_CAPACITY;
        localStatus.Voltage    = BATTERY_UNKNOWN_VOLTAGE;
        localStatus.Rate       = BATTERY_UNKNOWN_RATE;
    }
    KeReleaseSpinLock(&ext->StateLock, irql);
    *BatteryStatus = localStatus;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI BattSetStatusNotify(
    IN PVOID Context,
    IN ULONG BatteryTag,
    IN PBATTERY_NOTIFY BatteryNotify)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Context;
    if (!BatteryNotify)
        return STATUS_INVALID_PARAMETER;
    if (BatteryTag == BATTERY_TAG_INVALID || BatteryTag != ext->BatteryTag)
        return STATUS_NO_SUCH_DEVICE;

    BATTERY_NOTIFY localNotify = *BatteryNotify;
    KIRQL irql;
    KeAcquireSpinLock(&ext->StateLock, &irql);
    ext->Notify = localNotify;
    ext->NotifyEnabled = TRUE;
    KeReleaseSpinLock(&ext->StateLock, irql);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI BattDisableStatusNotify(IN PVOID Context)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Context;
    KIRQL irql;
    KeAcquireSpinLock(&ext->StateLock, &irql);
    ext->NotifyEnabled = FALSE;
    KeReleaseSpinLock(&ext->StateLock, irql);
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------------- */
/* Lifecycle & Dispatch                                                      */
/* ------------------------------------------------------------------------- */
static VOID StopBattery(PJ6P_BATT_EXT Ext)
{
    (void)__atomic_exchange_n(&Ext->ShuttingDown, 1L, __ATOMIC_SEQ_CST);
    if (Ext->PollThread) {
        KeSetEvent(&Ext->StopEvent, IO_NO_INCREMENT, FALSE);
        ZwWaitForSingleObject(Ext->PollThread, FALSE, NULL);
        ZwClose(Ext->PollThread);
        Ext->PollThread = NULL;
    }
    if (Ext->ChgSdaPage && Ext->ChgSclPage) {
        ExAcquireFastMutex(&Ext->I2cMutex);
        TurnOffOtgSafe(Ext, TRUE);
        Ext->DriverState = (UCHAR)J6P_STATE_SHUTDOWN;
        ExReleaseFastMutex(&Ext->I2cMutex);
    }
    if (Ext->ShutdownRegistered && Ext->Fdo) {
        IoUnregisterShutdownNotification(Ext->Fdo);
        Ext->ShutdownRegistered = FALSE;
    }
    if (Ext->ClassReady && Ext->ClassData) {
        BatteryClassUnload(Ext->ClassData);
        Ext->ClassData = NULL;
        Ext->ClassReady = FALSE;
    }
    if (Ext->FgSdaPage)  { MmUnmapIoSpace(Ext->FgSdaPage,  J6P_TLMM_PAGE_SIZE); Ext->FgSdaPage  = NULL; }
    if (Ext->FgSclPage)  { MmUnmapIoSpace(Ext->FgSclPage,  J6P_TLMM_PAGE_SIZE); Ext->FgSclPage  = NULL; }
    if (Ext->ChgSdaPage) { MmUnmapIoSpace(Ext->ChgSdaPage, J6P_TLMM_PAGE_SIZE); Ext->ChgSdaPage = NULL; }
    if (Ext->ChgSclPage) { MmUnmapIoSpace(Ext->ChgSclPage, J6P_TLMM_PAGE_SIZE); Ext->ChgSclPage = NULL; }
}

static NTSTATUS StartBattery(PJ6P_BATT_EXT Ext)
{
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = J6P_FG_SDA_PHYS;  Ext->FgSdaPage  = MmMapIoSpace(pa, J6P_TLMM_PAGE_SIZE, MmNonCached);
    pa.QuadPart = J6P_FG_SCL_PHYS;  Ext->FgSclPage  = MmMapIoSpace(pa, J6P_TLMM_PAGE_SIZE, MmNonCached);
    pa.QuadPart = J6P_CHG_SDA_PHYS; Ext->ChgSdaPage = MmMapIoSpace(pa, J6P_TLMM_PAGE_SIZE, MmNonCached);
    pa.QuadPart = J6P_CHG_SCL_PHYS; Ext->ChgSclPage = MmMapIoSpace(pa, J6P_TLMM_PAGE_SIZE, MmNonCached);

    if (!Ext->FgSdaPage || !Ext->FgSclPage || !Ext->ChgSdaPage || !Ext->ChgSclPage) {
        StopBattery(Ext);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    (void)__atomic_exchange_n(&Ext->ShuttingDown, 0L, __ATOMIC_SEQ_CST);
    Ext->OtgAttachDeb = 0U;
    Ext->ChgSettleTicks = 0U;
    Ext->CooldownTicks = 0U;
    Ext->CooldownNeedOpen = FALSE;
    Ext->PostOtgSkipVbusTicks = 0U;
    Ext->FastTickCount = 0U;
    Ext->ThermalFoldback = FALSE;

    /* Seamless adoption if UEFI already brought up OTG boost; otherwise enable continuous ADC */
    ExAcquireFastMutex(&Ext->I2cMutex);
    {
        UCHAR c0 = 0U, st0 = 0U, adc = 0U;
        BOOLEAN ok;
        ok  = I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_CTRL0,   &c0);
        ok &= I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_CHG_REG_STATUS0, &st0);
        ok &= I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, S2MU005_MUIC_REG_ADC,    &adc);
        if (ok && ((c0 & 0x07U) == 0x04U) && ((st0 & S2MU005_CHGR_VMID) != 0U) &&
            ((adc & 0x80U) == 0U) && ((adc & 0x1FU) == 0x00U)) {
            Ext->DriverState = (UCHAR)J6P_STATE_OTG;
        } else {
            (void)I2cModifyReg8(Ext, 0xB8U, 0x04U, 0x00U); /* ADC CONTINUOUS for hot-plug detection */
            Ext->DriverState = (UCHAR)J6P_STATE_IDLE;
        }
    }
    ExReleaseFastMutex(&Ext->I2cMutex);

    BOOLEAN dummy = FALSE;
    (void)SampleBattery(Ext, &dummy);

    BATTERY_MINIPORT_INFO_V1_1 info;
    RtlZeroMemory(&info, sizeof(info));
    info.MajorVersion        = BATTERY_CLASS_MAJOR_VERSION;
    info.MinorVersion        = BATTERY_CLASS_MINOR_VERSION;
    info.Context             = Ext;
    info.QueryTag            = BattQueryTag;
    info.QueryInformation    = BattQueryInformation;
    info.SetInformation      = BattSetInformation;
    info.QueryStatus         = BattQueryStatus;
    info.SetStatusNotify     = BattSetStatusNotify;
    info.DisableStatusNotify = BattDisableStatusNotify;
    info.Pdo                 = Ext->Pdo;
    info.Fdo                 = NULL;

    NTSTATUS st = BatteryClassInitializeDevice(&info, &Ext->ClassData);
    if (!NT_SUCCESS(st)) {
        StopBattery(Ext);
        return st;
    }
    Ext->ClassReady = TRUE;

    NTSTATUS sdnSt = IoRegisterShutdownNotification(Ext->Fdo);
    if (NT_SUCCESS(sdnSt))
        Ext->ShutdownRegistered = TRUE;
    else
        DbgPrint("j6p_battery: IoRegisterShutdownNotification failed: 0x%08X\n", (ULONG)sdnSt);

    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    KeClearEvent(&Ext->StopEvent);
    st = PsCreateSystemThread(&Ext->PollThread, SYNCHRONIZE, &oa, NULL, NULL, PollBatteryThread, Ext);
    if (!NT_SUCCESS(st)) {
        StopBattery(Ext);
        return st;
    }
    DbgPrint("j6p_battery: started (Phase 4C hot-plug OTG/CHG, state=%u)\n", (ULONG)Ext->DriverState);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI DispatchCreateClose(PDEVICE_OBJECT Device, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Device);
    return CompleteIrp(Irp, STATUS_SUCCESS, 0);
}

static VOID ReadDiagSnapshot(PJ6P_BATT_EXT Ext, OUT PJ6P_BATT_DIAG_DATA OutDiag)
{
    static const UCHAR kChgRegs[J6P_BATT_DIAG_REG_COUNT] = {
        0x00U, 0x04U, 0x05U, 0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU,
        0x0EU, 0x0FU, 0x10U, 0x12U, 0x13U, 0x14U, 0x15U, 0x16U,
        0x19U, 0x1AU, 0x1DU, 0x49U, 0x4AU, 0xB2U, 0xB5U, 0xB8U
    };

    RtlZeroMemory(OutDiag, sizeof(*OutDiag));
    OutDiag->Version = 1U;

    ExAcquireFastMutex(&Ext->I2cMutex);
    for (ULONG i = 0; i < J6P_BATT_DIAG_REG_COUNT; ++i) {
        if (I2cReadReg8(Ext->ChgSdaPage, Ext->ChgSclPage, J6P_CHG_ADDR7, kChgRegs[i], &OutDiag->Regs[i]))
            OutDiag->AckMask |= (1U << i);
    }
    if (I2cReadReg16Le(Ext->FgSdaPage, Ext->FgSclPage, J6P_FG_ADDR7, S2MU005_FG_REG_RVBAT, &OutDiag->RawVbat))
        OutDiag->AckMask |= (1U << 24);
    if (I2cReadReg16Le(Ext->FgSdaPage, Ext->FgSclPage, J6P_FG_ADDR7, S2MU005_FG_REG_RCURCC, &OutDiag->RawCur))
        OutDiag->AckMask |= (1U << 25);
    if (I2cReadReg16Le(Ext->FgSdaPage, Ext->FgSclPage, J6P_FG_ADDR7, S2MU005_FG_REG_RSOC, &OutDiag->RawSoc))
        OutDiag->AckMask |= (1U << 26);
    OutDiag->AckMask |= J6P_DIAG_HAS_SM_STATE;
    OutDiag->Reserved = (USHORT)((Ext->DriverState & 0x0FU) |
                                 (((USHORT)Ext->LastFaultReason & 0x0FU) << 4) |
                                 (((USHORT)Ext->OtgToggleCount & 0x0FU) << 8) |
                                 (((USHORT)Ext->WriteErrCount & 0x0FU) << 12));
    ExReleaseFastMutex(&Ext->I2cMutex);
}

static NTSTATUS NTAPI DispatchDeviceControl(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);

    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    ULONG ioctl = sp->Parameters.DeviceIoControl.IoControlCode;
    if (ioctl == IOCTL_J6P_BATT_DIAG_READ) {
        if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
            st = CompleteIrp(Irp, STATUS_INVALID_DEVICE_STATE, 0);
        } else if (!ext->ChgSdaPage || !ext->ChgSclPage || !ext->FgSdaPage || !ext->FgSclPage) {
            st = CompleteIrp(Irp, STATUS_DEVICE_NOT_READY, 0);
        } else if (sp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(J6P_BATT_DIAG_DATA) ||
                   !Irp->AssociatedIrp.SystemBuffer) {
            st = CompleteIrp(Irp, STATUS_BUFFER_TOO_SMALL, 0);
        } else {
            J6P_BATT_DIAG_DATA localDiag;
            ReadDiagSnapshot(ext, &localDiag);
            RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, &localDiag, sizeof(localDiag));
            st = CompleteIrp(Irp, STATUS_SUCCESS, sizeof(localDiag));
        }
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;
    }

    if (ext->ClassReady && ext->ClassData) {
        st = BatteryClassIoctl(ext->ClassData, Irp);
        if (st == STATUS_NOT_SUPPORTED) {
            ULONG devType = (ioctl >> 16) & 0xFFFFU;
            if (devType == 0x0032U) { /* FILE_DEVICE_ACPI */
                Irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
                IoSkipCurrentIrpStackLocation(Irp);
                st = IoCallDriver(ext->LowerDevice, Irp);
            } else {
                st = CompleteIrp(Irp, STATUS_NOT_SUPPORTED, 0);
            }
        }
    } else {
        st = CompleteIrp(Irp, STATUS_DEVICE_NOT_READY, 0);
    }

    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchShutdown(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);

    (void)__atomic_exchange_n(&ext->ShuttingDown, 1L, __ATOMIC_SEQ_CST);
    KeSetEvent(&ext->StopEvent, IO_NO_INCREMENT, FALSE);

    /* Do NOT wait on PollThread here (deadlock avoidance); serialize directly on I2cMutex */
    ExAcquireFastMutex(&ext->I2cMutex);
    if (ext->ChgSdaPage && ext->ChgSclPage)
        TurnOffOtgSafe(ext, TRUE);
    ext->DriverState = (UCHAR)J6P_STATE_SHUTDOWN;
    ExReleaseFastMutex(&ext->I2cMutex);

    st = CompleteIrp(Irp, STATUS_SUCCESS, 0);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchPower(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Device->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);

    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    if (sp->MinorFunction == IRP_MN_SET_POWER &&
        sp->Parameters.Power.Type == SystemPowerState &&
        sp->Parameters.Power.State.SystemState >= PowerSystemShutdown) {
        KeSetEvent(&ext->StopEvent, IO_NO_INCREMENT, FALSE);
    }

    IoSkipCurrentIrpStackLocation(Irp);
    st = PoCallDriver(ext->LowerDevice, Irp);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchPnp(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Device->DeviceExtension;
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
            st = StartBattery(ext);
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
        StopBattery(ext);
        Irp->IoStatus.Status = STATUS_SUCCESS;
        IoSkipCurrentIrpStackLocation(Irp);
        st = IoCallDriver(ext->LowerDevice, Irp);
        IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        return st;

    case IRP_MN_REMOVE_DEVICE:
        KeSetEvent(&ext->StopEvent, IO_NO_INCREMENT, FALSE);
        IoReleaseRemoveLockAndWaitEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
        StopBattery(ext);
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

static NTSTATUS NTAPI DispatchSystemControl(PDEVICE_OBJECT Device, PIRP Irp)
{
    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)Device->DeviceExtension;
    NTSTATUS st = IoAcquireRemoveLockEx(&ext->RemoveLock, Irp, __FILE__, __LINE__, sizeof(IO_REMOVE_LOCK));
    if (!NT_SUCCESS(st))
        return CompleteIrp(Irp, st, 0);
    IoSkipCurrentIrpStackLocation(Irp);
    st = IoCallDriver(ext->LowerDevice, Irp);
    IoReleaseRemoveLockEx(&ext->RemoveLock, Irp, sizeof(IO_REMOVE_LOCK));
    return st;
}

static NTSTATUS NTAPI DispatchDefault(PDEVICE_OBJECT Device, PIRP Irp)
{
    UNREFERENCED_PARAMETER(Device);
    return CompleteIrp(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Driver, PDEVICE_OBJECT Pdo)
{
    PDEVICE_OBJECT fdo = NULL;
    NTSTATUS st = IoCreateDevice(
        Driver, sizeof(J6P_BATT_EXT), NULL, FILE_DEVICE_BATTERY,
        FILE_DEVICE_SECURE_OPEN, FALSE, &fdo);
    if (!NT_SUCCESS(st))
        return st;

    PJ6P_BATT_EXT ext = (PJ6P_BATT_EXT)fdo->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->Pdo = Pdo;
    ext->Fdo = fdo;
    ext->BatteryTag = 1U;
    IoInitializeRemoveLockEx(&ext->RemoveLock, J6P_BATT_TAG, 0, 0, sizeof(IO_REMOVE_LOCK));
    ExInitializeFastMutex(&ext->I2cMutex);
    KeInitializeSpinLock(&ext->StateLock);
    KeInitializeEvent(&ext->StopEvent, NotificationEvent, FALSE);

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
    Driver->MajorFunction[IRP_MJ_SHUTDOWN]       = DispatchShutdown;
    Driver->MajorFunction[IRP_MJ_POWER]          = DispatchPower;
    Driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = DispatchSystemControl;
    Driver->MajorFunction[IRP_MJ_PNP]            = DispatchPnp;
    Driver->DriverExtension->AddDevice           = AddDevice;
    Driver->DriverUnload                         = Unload;
    return STATUS_SUCCESS;
}
