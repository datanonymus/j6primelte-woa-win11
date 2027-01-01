/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef Q6_PCM_H
#define Q6_PCM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    Q6_CORE_QUERY_SIZE = 20,
    Q6_PCM_OPEN_SIZE = 36,
    Q6_PCM_FORMAT_SIZE = 44,
    Q6_PCM_RUN_SIZE = 32,
    Q6_PCM_WRITE_SIZE = 52,
    Q6_PCM_MAP_SIZE = 40,
    Q6_MI2S_CONFIG_SIZE = 68,
    Q6_MI2S_CONTROL_SIZE = 24,
    Q6_SPEAKER_OPEN_SIZE = 48,
    Q6_SPEAKER_ROUTE_SIZE = 36,
    Q6_MI2S_CLOCK_SIZE = 68,
    Q6_PCM_CLOSE_SIZE = 20,
    Q6_PCM_UNMAP_SIZE = 24,
};

void q6_core_query(uint8_t packet[Q6_CORE_QUERY_SIZE], uint32_t token);
bool q6_core_ready(const uint8_t *packet, size_t size, uint32_t token, bool *ready);
bool q6_pcm_open(uint8_t packet[Q6_PCM_OPEN_SIZE], uint8_t session, uint8_t stream, uint32_t token);
bool q6_pcm_format(uint8_t packet[Q6_PCM_FORMAT_SIZE], uint8_t session, uint8_t stream, uint32_t token);
bool q6_pcm_run(uint8_t packet[Q6_PCM_RUN_SIZE], uint8_t session, uint8_t stream, uint32_t token);
bool q6_pcm_write(uint8_t packet[Q6_PCM_WRITE_SIZE], uint8_t session, uint8_t stream,
                  uint32_t token, uint64_t address, uint32_t map, uint32_t bytes);
bool q6_pcm_map(uint8_t packet[Q6_PCM_MAP_SIZE], uint32_t token, uint64_t address, uint32_t bytes);
void q6_mi2s_config(uint8_t packet[Q6_MI2S_CONFIG_SIZE], uint32_t token);
void q6_mi2s_control(uint8_t packet[Q6_MI2S_CONTROL_SIZE], uint32_t token, bool start);
void q6_speaker_open(uint8_t packet[Q6_SPEAKER_OPEN_SIZE], uint32_t token);
bool q6_speaker_route(uint8_t packet[Q6_SPEAKER_ROUTE_SIZE], uint32_t token,
                      uint8_t session, uint16_t endpoint);
void q6_mi2s_clock(uint8_t packet[Q6_MI2S_CLOCK_SIZE], uint32_t token, bool enable);
void q6_codec_clock(uint8_t packet[Q6_MI2S_CLOCK_SIZE], uint32_t token, bool enable);
void q6_pcm_pause(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint8_t session, uint8_t stream);
void q6_pcm_flush(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint8_t session, uint8_t stream);
void q6_pcm_close(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint8_t session, uint8_t stream);
void q6_pcm_unmap(uint8_t packet[Q6_PCM_UNMAP_SIZE], uint32_t token, uint32_t map);
void q6_speaker_close(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint16_t endpoint);

#endif
