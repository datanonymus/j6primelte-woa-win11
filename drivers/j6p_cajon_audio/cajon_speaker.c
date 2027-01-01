/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "cajon_speaker.h"

typedef struct {
    uint16_t reg;
    uint8_t  mask;
    uint8_t  value;
    unsigned delay_us;
    bool     keep_on_disable;
} RegisterUpdate;

/* Primary MI2S RX1 feeds RX3 MIX1 and the internal PM8937 speaker DAC/PA.
 * Matches j6primelte mixer_paths.xml + Linux msm8916-wcd-digital.c / msm8916-wcd-analog.c:
 *   RX3 MIX1 INP1 = RX1, SPK = Switch, Speaker Boost = ENABLE,
 *   RX3 Digital Volume = 82 (-2 dB = 0xFE @ LPASS_CDC_RX3_VOL_CTL_B2_CTL 0x29C).
 * Ordering guarantees:
 *   1. TOP_CTL (0x2A4 = 9.6 MHz) and PDM_CLK_SEL_FB (0x228 bit 1) are set BEFORE PDM_EN (0x228 bit 0).
 *   2. PM8937 digital reset (0x046 bit 7) is pulsed 0->0x80 on every enable and asserted 0 on disable
 *      before q6_codec_clock(false) cuts MCLK, preventing stuck/out-of-phase PDM state across sessions.
 *   3. RX3 interpolator (0x220 bit 2) gets 10 ms settle (matching Linux) before latching 0x29C.
 * RX3 (0x294 bit 0) remains muted until the caller invokes cajon_speaker_unmute().
 */
static const RegisterUpdate speaker_route[] = {
    {0x294, 0x01, 0x01, 0,     false}, /* 0:  Mute RX3 bit 0 during setup (bit 3 is RO status). */
    {0x20C, 0x3F, 0x23, 0,     true }, /* 1:  RX I2S 16-bit / 48 kHz, RX_I2S_CLK_EN=0 (keep on disable). */
    {0x224, 0x01, 0x01, 0,     false}, /* 2:  Codec digital MCLK enable. */
    {0x2A4, 0x01, 0x01, 0,     false}, /* 3:  Select board's 9.6 MHz MCLK BEFORE enabling PDM. */
    {0x228, 0x02, 0x02, 0,     false}, /* 4:  Select PDM_CLK_SEL_FB while PDM_EN=0. */
    {0x228, 0x01, 0x01, 1000,  false}, /* 5:  Enable PDM_EN (+1 ms) BEFORE PM8937 reset release (msm8x16-wcd). */
    {0x146, 0x30, 0x30, 1000,  true }, /* 6:  Master bias (+1 ms, keep on disable). */
    {0x046, 0x80, 0x80, 2000,  false}, /* 7:  Release PM8937 digital reset (+2 ms) with PDM clock live. */
    {0x048, 0x0C, 0x0C, 0,     false}, /* 8:  Analog top clocks (A_MCLK + A_MCLK2). */
    {0x04A, 0x84, 0x84, 0,     false}, /* 9:  Analog digital/PDM/RX3 clocks (RXD_PDM_CLK + RXD3_CLK). */
    {0x21C, 0x04, 0x04, 0,     false}, /* 10: LPASS CDC connection clock (CDC_CONN). */
    {0x20C, 0x10, 0x10, 0,     false}, /* 11: Enable RX_I2S_CLK_EN -> 0x33 (clean rising edge in 16-bit/48kHz). */
    {0x398, 0x07, 0x03, 0,     false}, /* 12: RX3 MIX1 input selects RX1. */
    {0x220, 0x04, 0x04, 10000, false}, /* 13: RX3 interpolator clock (+10 ms settle, matches Linux). */
    {0x29C, 0xFF, 0xFE, 0,     false}, /* 14: RX3 Digital Volume = 82 (-2 dB stock J6+, FROZEN). */
    {0x191, 0xFF, 0xD1, 0,     true }, /* 15: RX_COM_OCP_CTL default (keep on disable). */
    {0x192, 0xFF, 0xFF, 0,     true }, /* 16: RX_COM_OCP_COUNT default (keep on disable). */
    {0x193, 0x81, 0x81, 0,     false}, /* 17: Common RX DAC bias. */
    {0x183, 0xFF, 0xA8, 0,     false}, /* 18: Cajon charge pump feedback. */
    {0x185, 0xFF, 0xA4, 0,     false}, /* 19: Cajon charge pump voltage control. */
    {0x1B3, 0xFF, 0x41, 0,     false}, /* 20: Cajon speaker bias. */
    {0x1B4, 0xFF, 0xE1, 0,     true }, /* 21: SPKR_OCP_CTL default (keep on disable). */
    {0x1B7, 0xFF, 0x01, 0,     true }, /* 22: SPKR_DRV_DBG default (keep on disable). */
    /* CAJON_2_0 (PM8937) SPK_PMU: bypass_off -> 5.0V boost_on (msm8x16-wcd.c:1397-1456, 1511-1518). */
    {0x1C2, 0x20, 0x00, 0,     true }, /* 23: bypass_off: clear BYPASS_MODE bit 5. */
    {0x1C0, 0xFF, 0xA2, 0,     true }, /* 24: CURRENT_LIMIT = 0xA2 (CAJON_2_0). */
    {0x1C1, 0x1F, 0x14, 0,     true }, /* 25: BOOST_VOLTAGE = 5000 mV (DEFAULT_BOOST_VOLTAGE). */
    {0x1C4, 0x88, 0x88, 0,     true }, /* 26: SLOPE_COMP_IP_ZERO |= 0x88. */
    {0x1B2, 0x69, 0x69, 0,     true }, /* 27: SPKR_DRV_CTL |= 0x69 before boost enable. */
    {0x1C3, 0x40, 0x00, 0,     true }, /* 28: BOOST_EN_CTL bit 6 = 0 before boost clock. */
    {0x04A, 0x20, 0x20, 0,     false}, /* 29: Enable BOOST clock (0x04A bit 5 -> 0xA4). */
    {0x1C3, 0x80, 0x80, 500,   false}, /* 30: Enable BOOST_EN_CTL bit 7 (+500 us). */
    {0x1C3, 0x40, 0x40, 500,   true }, /* 31: Enable BOOST_EN_CTL bit 6 -> 0xDF (+500 us). */
    /* Speaker analog clock, DAC, power stage & PA enable (after boost is live). */
    {0x049, 0x10, 0x10, 0,     false}, /* 32: Speaker analog clock (SPKR_CLK). */
    {0x1B0, 0x93, 0x93, 0,     false}, /* 33: Enable Speaker DAC while holding SPKR_DAC_RESET (bit 4=1). */
    {0x1B5, 0x01, 0x01, 1000,  false}, /* 34: Bias speaker power stage (+1 ms). */
    {0x1B5, 0xE0, 0xE0, 1000,  false}, /* 35: Enable speaker power stage (+1 ms). */
    {0x19E, 0x01, 0x01, 1000,  true }, /* 36: Shared analog output bias / SPK_VBAT_LDO (+1 ms; cleared after 0x1B5 on disable). */
    {0x1B0, 0x10, 0x00, 1000,  false}, /* 37: Release SPKR_DAC_RESET (bit 4=0 -> 0x83, +1 ms) BEFORE 0x1B2=0xEF. */
    {0x1B2, 0xEF, 0xEF, 5000,  true }, /* 38: Enable Speaker PA with boost (0xEF, +5 ms settle). */
};

_Static_assert(sizeof(speaker_route) / sizeof(speaker_route[0]) ==
               CAJON_SPEAKER_REGISTER_COUNT, "Speaker state length");

/* Pulse LPASS_CDC_CLK_RX_RESET_CTL (0x200) bit 2 (RX3 interpolator reset) */
static bool pulse_rx3_reset(CajonSpeaker *speaker)
{
    uint8_t val = 0;
    if (!speaker->read(speaker->context, 0x200, &val))
        return false;
    if (!speaker->write(speaker->context, 0x200, (uint8_t)(val | 0x04U)))
        return false;
    speaker->delay_us(speaker->context, 100);
    if (!speaker->write(speaker->context, 0x200, (uint8_t)(val & ~0x04U)))
        return false;
    speaker->delay_us(speaker->context, 100);
    return true;
}

bool cajon_speaker_mute(CajonSpeaker *speaker)
{
    uint8_t rx3 = 0;
    if (!speaker->read(speaker->context, 0x294, &rx3)) {
        speaker->fail_reg = 0x294;
        speaker->fail_step = 0xFE;
        speaker->fail_write = 0;
        return false;
    }
    if (!speaker->write(speaker->context, 0x294, (uint8_t)(rx3 | 0x01U))) {
        speaker->fail_reg = 0x294;
        speaker->fail_step = 0xFE;
        speaker->fail_write = 1;
        return false;
    }
    return true;
}

bool cajon_speaker_unmute(CajonSpeaker *speaker)
{
    uint8_t rx3 = 0;
    if (!speaker->read(speaker->context, 0x294, &rx3)) {
        speaker->fail_reg = 0x294;
        speaker->fail_step = 0xFF;
        speaker->fail_write = 0;
        return false;
    }
    if (!speaker->write(speaker->context, 0x294, (uint8_t)(rx3 & ~0x01U))) {
        speaker->fail_reg = 0x294;
        speaker->fail_step = 0xFF;
        speaker->fail_write = 1;
        return false;
    }
    return true;
}

bool cajon_speaker_disable(CajonSpeaker *speaker)
{
    bool restored = true;
    uint16_t first_fail_reg = 0;
    uint8_t first_fail_step = 0;
    uint8_t first_fail_write = 0;
    bool recorded = false;

    /* Linux msm8x16_wcd_codec_enable_spk_pa PRE_PMD sequence */
    if (speaker->applied == CAJON_SPEAKER_REGISTER_COUNT) {
        uint8_t rx3 = 0, dac = 0, drv = 0;
        if (!speaker->read(speaker->context, 0x294, &rx3)) {
            restored = false;
            recorded = true;
            first_fail_reg = 0x294;
            first_fail_step = 0xFE;
            first_fail_write = 0;
        } else if (!speaker->write(speaker->context, 0x294, (uint8_t)(rx3 | 0x01U))) {
            restored = false;
            recorded = true;
            first_fail_reg = 0x294;
            first_fail_step = 0xFE;
            first_fail_write = 1;
        }
        speaker->delay_us(speaker->context, 1000);

        if (speaker->read(speaker->context, 0x1B0, &dac))
            (void)speaker->write(speaker->context, 0x1B0, (uint8_t)(dac | 0x10U));

        if (speaker->read(speaker->context, 0x1B2, &drv))
            (void)speaker->write(speaker->context, 0x1B2, (uint8_t)((drv & ~0xEFU) | 0x29U));
        speaker->delay_us(speaker->context, 1000);
    }

    while (speaker->applied) {
        unsigned index = --speaker->applied;
        const RegisterUpdate *update = &speaker_route[index];
        if (update->keep_on_disable)
            continue;
        uint8_t current;
        if (!speaker->read(speaker->context, update->reg, &current)) {
            restored = false;
            if (!recorded) {
                recorded = true;
                first_fail_reg = update->reg;
                first_fail_step = (uint8_t)index;
                first_fail_write = 0;
            }
        } else {
            uint8_t next = (uint8_t)((current & ~update->mask) | speaker->saved[index]);
            /* Ensure BOOST_EN_CTL always lands at 0x5F (bit 7=0, bit 6=1) even on partial enable failure. */
            if (update->reg == 0x1C3 && update->mask == 0x80)
                next = (uint8_t)((current & ~0xDFU) | 0x5FU);
            if (!speaker->write(speaker->context, update->reg, next)) {
                restored = false;
                if (!recorded) {
                    recorded = true;
                    first_fail_reg = update->reg;
                    first_fail_step = (uint8_t)index;
                    first_fail_write = 1;
                }
            }
        }
        /* Linux POST_PMD: 1 ms between PWRSTG 0xE0 off and 0x01 off */
        if (update->reg == 0x1B5 && update->mask == 0xE0)
            speaker->delay_us(speaker->context, 1000);
        /* Linux POST_PMD: clear SPKR_DAC_RESET and 0x19E bias after PWRSTG bias off */
        if (update->reg == 0x1B5 && update->mask == 0x01) {
            uint8_t dac = 0, ear = 0;
            if (speaker->read(speaker->context, 0x1B0, &dac))
                (void)speaker->write(speaker->context, 0x1B0, (uint8_t)(dac & ~0x10U));
            if (speaker->read(speaker->context, 0x19E, &ear))
                (void)speaker->write(speaker->context, 0x19E, (uint8_t)(ear & ~0x01U));
        }
        /* Linux SPK_PMD (msm8x16-wcd.c:1601): 40 ms settle after disabling boost clock */
        if (update->reg == 0x04A && update->mask == 0x20)
            speaker->delay_us(speaker->context, 40000);
        if (update->reg == 0x220 && !pulse_rx3_reset(speaker)) {
            restored = false;
            if (!recorded) {
                recorded = true;
                first_fail_reg = 0x200;
                first_fail_step = (uint8_t)index;
                first_fail_write = 1;
            }
        }
    }

    if (!restored && recorded) {
        speaker->fail_reg = first_fail_reg;
        speaker->fail_step = first_fail_step;
        speaker->fail_write = first_fail_write;
    }
    return restored;
}

bool cajon_speaker_enable(CajonSpeaker *speaker)
{
    uint16_t fail_reg = 0;
    uint8_t fail_step = 0;
    uint8_t fail_write = 0;

    if (speaker->applied)
        return false;

    speaker->fail_reg = 0;
    speaker->fail_step = 0;
    speaker->fail_write = 0;

    for (unsigned index = 0; index < CAJON_SPEAKER_REGISTER_COUNT; ++index) {
        const RegisterUpdate *update = &speaker_route[index];
        if (update->reg == 0x220 && !pulse_rx3_reset(speaker)) {
            fail_reg = 0x200;
            fail_step = (uint8_t)index;
            fail_write = 1;
            goto failed;
        }
        uint8_t current;
        if (!speaker->read(speaker->context, update->reg, &current)) {
            fail_reg = update->reg;
            fail_step = (uint8_t)index;
            fail_write = 0;
            goto failed;
        }
        /* Always give PM8937 digital PDM logic a clean 0 -> 0x80 reset edge after MCLK is up,
         * and save 0x00 so cajon_speaker_disable() asserts reset before MCLK is cut. */
        if (update->reg == 0x046 && (current & 0x80U) != 0U) {
            if (!speaker->write(speaker->context, 0x046, (uint8_t)(current & ~0x80U))) {
                fail_reg = update->reg;
                fail_step = (uint8_t)index;
                fail_write = 1;
                goto failed;
            }
            speaker->delay_us(speaker->context, 500);
            current &= (uint8_t)~0x80U;
        }
        speaker->saved[index] = (uint8_t)(current & update->mask);
        if ((update->reg == 0x1C3 && update->mask == 0x80) ||
            (update->reg == 0x04A && update->mask == 0x20))
            speaker->saved[index] = 0x00;
        ++speaker->applied;
        if (!speaker->write(speaker->context, update->reg,
                            (uint8_t)((current & ~update->mask) | update->value))) {
            fail_reg = update->reg;
            fail_step = (uint8_t)index;
            fail_write = 1;
            goto failed;
        }
        if (update->delay_us)
            speaker->delay_us(speaker->context, update->delay_us);
        /* Clear any stale latched analog OCP/IRQ flags once codec reset is released */
        if (update->reg == 0x046) {
            (void)speaker->write(speaker->context, 0x014, 0xFF);
            (void)speaker->write(speaker->context, 0x114, 0xFF);
        }
    }

    return true;

failed:
    cajon_speaker_disable(speaker);
    speaker->fail_reg = fail_reg;
    speaker->fail_step = fail_step;
    speaker->fail_write = fail_write;
    return false;
}
