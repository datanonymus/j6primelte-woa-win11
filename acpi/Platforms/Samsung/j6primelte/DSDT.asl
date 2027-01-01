//
// DSDT for Samsung Galaxy J6+ (SM-J610F / j6primelte / MSM8917 Rev06)
// Derived from Silicon/Qualcomm/MSM8917/DSDT.asl with J6+-specific hardware only.
//
DefinitionBlock ("DSDT.aml", "DSDT", 2, "QCOM  ", "QSW8917 ", 3)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU1)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 1)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU2)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU3)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (SDC1)
        {
            Name (_HID, "QCOM2466")
            Name (_CID, "PNP0D40")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07824900, 0x00000500)
                Memory32Fixed (ReadWrite, 0x07824000, 0x00000800)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 155 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 170 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Device (EMMC)
            {
                Name (_ADR, 8)
                Name (_RMV, 0)
            }
        }

        Device (SDC2)
        {
            Name (_HID, "QCOM2466")
            Name (_CID, "PNP0D40")
            Name (_UID, 1)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07864900, 0x00000500)
                Memory32Fixed (ReadWrite, 0x07864000, 0x00000800)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 157 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 253 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            OperationRegion (S2CD, SystemMemory, 0x01043004, 0x04)
            Field (S2CD, DWordAcc, NoLock, Preserve)
            {
                CDIN, 32
            }

            Device (CARD)
            {
                Name (_ADR, 0)
                Name (_RMV, 0)

                Method (_STA, 0, NotSerialized)
                {
                    If ((CDIN & 1) == 0)
                    {
                        Return (0x0F)
                    }
                    Return (Zero)
                }
            }
        }

        Device (USB0)
        {
            Name (_HID, "PNP0D20")
            Name (_UID, 0)
            Name (_HRV, 1)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078DB100, 0x00000300)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 166 }
            })

            OperationRegion (USBH, SystemMemory, 0x078DB000, 0x400)
            Field (USBH, DWordAcc, NoLock, Preserve)
            {
                Offset (0x90),
                ABST, 32,
                Offset (0x98),
                AHMD, 32,
                Offset (0x9C),
                GCFG, 32,
                Offset (0xA0),
                GCF2, 32,
                Offset (0x184),
                PRTS, 32,
                Offset (0x1A8),
                MODE, 32,
                Offset (0x380),
                APFC, 32
            }

            Method (_DSM, 4, Serialized)
            {
                If ((Arg0 == ToUUID ("ce2ee385-00e6-48cb-9f05-2edb927c4899")) &&
                    (Arg1 == Zero))
                {
                    If (Arg2 == Zero)
                    {
                        Return (Buffer () { 0x03 })
                    }

                    If (Arg2 == One)
                    {
                        ABST = Zero
                        AHMD = 8
                        GCFG = (GCFG & 0xFFFFFFEF)
                        GCF2 = (GCF2 & 0xFFF7FFFF)
                        APFC = (APFC & 0xFFFFFFFE)
                        PRTS = ((PRTS & 0x3FFFFFFF) | 0x80000000)
                        MODE = 0x13
                        Return (Zero)
                    }
                }

                Return (Buffer () { Zero })
            }

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        //
        // Samsung Galaxy J6+ Battery (S2MU005-FG @ 0x3B GPIO 0/1, CHG @ 0x3D GPIO 18/19)
        // Intentionally omits _CRS to avoid resource conflict with TCS0 TLMM window;
        // j6p_battery.sys maps only the 4 individual 4 KB TLMM GPIO pages.
        //
        Device (BAT0)
        {
            Name (_HID, "J6PB0001")
            Name (_UID, 0)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        //
        // Samsung Galaxy J6+ LCD Backlight (TI LM3632A @ 0x11, i2c@22: GPIO 20/21)
        // Intentionally omits _CRS to avoid resource conflict with TCS0 TLMM window;
        // j6p_backlight.sys maps only the 2 individual 4 KB TLMM GPIO pages.
        //
        Device (BL00)
        {
            Name (_HID, "J6PL0001")
            Name (_UID, 0)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        //
        // Samsung sec_ts Incell Touchscreen (BLSP1 QUP2 I2C2 @ 0x078B6000, addr 0x48)
        // - Memory[0]: BLSP1 QUP2 I2C2 Controller (0x078B6000, 0x1000)
        // - Memory[1]: TLMM GPIO 0..91 (GPIO 6=SDA, GPIO 7=SCL, GPIO 65=INT)
        //
        Device (TCS0)
        {
            Name (_HID, "SECS0048")
            Name (_CID, "MSHW1003")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078B6000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x01000000, 0x0005C000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        //
        // Physical Hardware Buttons (Power, Volume-, Volume+) via Direct-MMIO
        // - Memory[0]: TLMM GPIO 127 (Volume Up, active-low) @ 0x0107F000
        // - Memory[1]: SPMI Core (channel table @ +0x800)    @ 0x0200F000
        // - Memory[2]: SPMI Observer (PM8937 PON Power/Vol-) @ 0x02C00000
        //
        Device (BTNS)
        {
            Name (_HID, "SAMK0001")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0107F000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x0200F000, 0x00002000)
                Memory32Fixed (ReadWrite, 0x02C00000, 0x00800000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (UAR0)
        {
            Name (_HID, "QCOM241E")
            Name (_UID, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078B0000, 0x00001000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        //
        // Qualcomm WCN3610 / Pronto Native Wi-Fi (Rev06 DTB + Rev-7 UEFI Live Handoff)
        // - Memory[0]: WCNSS/DXE MMIO aperture (0x0A000000, 0x00280000)
        // - Memory[1]: Reserved Rev-7 handoff/report page (0xA9540000, 0x1000)
        // - Interrupts (GICv2 SPI = DT SPI + 32):
        //     TX = 0x91 + 32 = 177, RX = 0x92 + 32 = 178, SMD = 0x8E + 32 = 174
        //
        Device (WIFI)
        {
            Name (_HID, "J6PW0001")
            Name (_UID, Zero)
            Name (_DDN, "Samsung Galaxy J6+ WCN3610 Native Wi-Fi")
            Name (_CCA, Zero)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0A000000, 0x00280000)
                Memory32Fixed (ReadWrite, 0xA9540000, 0x00001000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 177 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 178 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, ,, ) { 174 }
            })

            Method (WRSC, 0, NotSerialized)
            {
                Return (Buffer (40)
                {
                    0x57, 0x52, 0x53, 0x43, // magic "WRSC"
                    0x01, 0x00, 0x00, 0x00, // version 1
                    0x28, 0x00, 0x00, 0x00, // byte count 40
                    0x00, 0x00, 0x30, 0x86, // SMEM base 0x86300000
                    0x00, 0x00, 0x10, 0x00, // SMEM size 0x00100000
                    0x08, 0x10, 0x01, 0x0B, // APCS_IPC doorbell 0x0B011008
                    0x04, 0x00, 0x00, 0x00, // doorbell length 4
                    0x00, 0x00, 0x02, 0x00, // WCNSS write-one mask 0x00020000
                    0x06, 0x00, 0x00, 0x00, // APPS/WCNSS edge 6
                    0x07, 0x00, 0x00, 0x00  // handoff revision 7
                })
            }

            OperationRegion (WREP, SystemMemory, 0xA9540000, 0x20)
            Field (WREP, DWordAcc, NoLock, Preserve)
            {
                WMAG, 32,
                WREV, 32,
                WCNT, 32,
                WSTG, 32,
                WVAL, 32,
                WSMC, 32,
                WSEC, 32,
                WCTL, 32
            }

            Method (_STA, 0, NotSerialized)
            {
                If ((WMAG == 0x33574E4A) && (WREV == 7) &&
                    (WCNT > 0) && (WCNT <= 60) && (WSTG == 56) &&
                    (WVAL == 0x4556494C) && (WSMC == 0) && (WSEC == 0))
                {
                    Return (0x0F)
                }
                Return (Zero)
            }

            Method (_DIS, 0, NotSerialized)
            {
            }
        }

        //
        // Samsung Galaxy J6+ Qualcomm Cajon ADSP Audio (Phase 5B-2 Live Handoff)
        // Intentionally omits _CRS to avoid resource conflicts with TCS0/BTNS;
        // gated strictly by ADSP Live Handoff page at 0xA9541000.
        //
        Device (AUD0)
        {
            Name (_HID, "J6PA0001")
            Name (_UID, Zero)
            Name (_DDN, "Samsung Galaxy J6+ Qualcomm Cajon ADSP Audio")
            Name (_CCA, Zero)

            OperationRegion (AREP, SystemMemory, 0xA9541000, 0x10)
            Field (AREP, DWordAcc, NoLock, Preserve)
            {
                AMAG, 32,
                AREV, 32,
                ASTA, 32,
                AFLG, 32
            }

            Method (_STA, 0, NotSerialized)
            {
                If ((AMAG == 0x4441364A) && (AREV == 1) &&
                    (ASTA == 0x4556494C) && ((AFLG & 3) == 3))
                {
                    Return (0x0F)
                }
                Return (Zero)
            }
        }
    }
}
