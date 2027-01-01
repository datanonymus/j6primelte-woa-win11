/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef CAJON_SPEAKER_H
#define CAJON_SPEAKER_H

#include <stdbool.h>
#include <stdint.h>

enum { CAJON_SPEAKER_REGISTER_COUNT = 39 };

typedef struct {
    void *context;
    bool (*read)(void *context, uint16_t reg, uint8_t *value);
    bool (*write)(void *context, uint16_t reg, uint8_t value);
    void (*delay_us)(void *context, unsigned microseconds);
    uint8_t saved[CAJON_SPEAKER_REGISTER_COUNT];
    unsigned applied;
    uint16_t fail_reg;
    uint8_t  fail_step;
    uint8_t  fail_write;
} CajonSpeaker;

bool cajon_speaker_enable(CajonSpeaker *speaker);
bool cajon_speaker_mute(CajonSpeaker *speaker);
bool cajon_speaker_unmute(CajonSpeaker *speaker);
bool cajon_speaker_disable(CajonSpeaker *speaker);

#endif
