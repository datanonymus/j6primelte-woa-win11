/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "q6_pcm.h"

enum {
    APR_CORE = 3,
    APR_AFE = 4,
    APR_ASM = 7,
    APR_ADM = 8,
    APR_ADSP = 4,
    APR_APPS = 5,
    APR_HEADER_WORDS = 5,
    APR_SEQUENTIAL_COMMAND = 2,
    AVCS_GET_STATE = 0x1290C,
    AVCS_GET_STATE_RESPONSE = 0x1290D,
    ASM_OPEN_WRITE = 0x10DB3,
    ASM_UPDATE_MEDIA_FORMAT = 0x10D98,
    ASM_NO_POSTPROCESSING = 0x10C68,
    ASM_PCM_V2 = 0x10DA5,
    ASM_RUN = 0x10DAA,
    ASM_WRITE = 0x10DAB,
    ASM_MAP = 0x10D92,
    AFE_SET_PARAM = 0x100EF,
    AFE_START = 0x100E5,
    AFE_STOP = 0x100E6,
    AFE_PRIMARY_MI2S_RX = 0x1000,
    ADM_OPEN = 0x10326,
    ADM_CLOSE = 0x10327,
    ADM_MATRIX_ROUTE = 0x10325,
    ASM_CLOSE = 0x10BCD,
    ASM_STREAM_CMD_FLUSH = 0x10BCE,
    ASM_SESSION_CMD_PAUSE = 0x10BD3,
    ASM_UNMAP = 0x10D94,
    AFE_SET_SERVICE_PARAM = 0x100F3,
};

static void put16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *bytes, uint32_t value)
{
    put16(bytes, (uint16_t)value);
    put16(bytes + 2, (uint16_t)(value >> 16));
}

static unsigned get16(const uint8_t *bytes)
{
    return bytes[0] | ((unsigned)bytes[1] << 8);
}

static uint32_t get32(const uint8_t *bytes)
{
    return get16(bytes) | ((uint32_t)get16(bytes + 2) << 16);
}

static void command(uint8_t *packet, uint16_t length, uint8_t service,
                    uint16_t port, uint32_t token, uint32_t opcode)
{
    put16(packet, (APR_SEQUENTIAL_COMMAND << 8) | (APR_HEADER_WORDS << 4));
    put16(packet + 2, length);
    packet[4] = service;
    packet[5] = APR_APPS;
    put16(packet + 6, port);
    packet[8] = service;
    packet[9] = APR_ADSP;
    put16(packet + 10, port);
    put32(packet + 12, token);
    put32(packet + 16, opcode);
}

void q6_core_query(uint8_t packet[Q6_CORE_QUERY_SIZE], uint32_t token)
{
    command(packet, Q6_CORE_QUERY_SIZE, APR_CORE, 0, token, AVCS_GET_STATE);
}

bool q6_core_ready(const uint8_t *packet, size_t size, uint32_t token, bool *ready)
{
    if (size < Q6_CORE_QUERY_SIZE + 4 || size != get16(packet + 2))
        return false;
    unsigned field = get16(packet);
    size_t header_size = ((field >> 4) & 15) * 4;
    if ((field & 15) > 1 || header_size < Q6_CORE_QUERY_SIZE || header_size > size - 4 ||
        packet[4] != APR_CORE || packet[5] != APR_ADSP ||
        packet[8] != APR_CORE || packet[9] != APR_APPS ||
        get32(packet + 12) != token || get32(packet + 16) != AVCS_GET_STATE_RESPONSE)
        return false;
    *ready = get32(packet + header_size) != 0;
    return true;
}

bool q6_pcm_open(uint8_t packet[Q6_PCM_OPEN_SIZE], uint8_t session, uint8_t stream, uint32_t token)
{
    if (!session || !stream)
        return false;
    command(packet, Q6_PCM_OPEN_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_OPEN_WRITE);
    put32(packet + 20, 0); /* Legacy playback session. */
    put16(packet + 24, 0); /* Route to the playback matrix. */
    put16(packet + 26, 16);
    put32(packet + 28, ASM_NO_POSTPROCESSING);
    put32(packet + 32, ASM_PCM_V2);
    return true;
}

bool q6_pcm_format(uint8_t packet[Q6_PCM_FORMAT_SIZE], uint8_t session, uint8_t stream, uint32_t token)
{
    if (!session || !stream)
        return false;
    command(packet, Q6_PCM_FORMAT_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_UPDATE_MEDIA_FORMAT);
    put32(packet + 20, 20); /* PCM format block size. */
    put16(packet + 24, 2);
    put16(packet + 26, 16);
    put32(packet + 28, 48000);
    put16(packet + 32, 1); /* Signed samples. */
    put16(packet + 34, 0);
    put32(packet + 36, 0x00000201); /* Left, right, and unused channels. */
    put32(packet + 40, 0);
    return true;
}

bool q6_pcm_run(uint8_t packet[Q6_PCM_RUN_SIZE], uint8_t session, uint8_t stream, uint32_t token)
{
    if (!session || !stream)
        return false;
    command(packet, Q6_PCM_RUN_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_RUN);
    put32(packet + 20, 0); /* Start immediately. */
    put32(packet + 24, 0);
    put32(packet + 28, 0);
    return true;
}

bool q6_pcm_write(uint8_t packet[Q6_PCM_WRITE_SIZE], uint8_t session, uint8_t stream,
                  uint32_t token, uint64_t address, uint32_t map, uint32_t bytes)
{
    if (!session || !stream || !map || !bytes || (bytes & 3) || (address & 31) ||
        address >= (UINT64_C(1) << 36) || bytes > (UINT64_C(1) << 36) - address)
        return false;
    command(packet, Q6_PCM_WRITE_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_WRITE);
    put32(packet + 20, (uint32_t)address);
    put32(packet + 24, (uint32_t)(address >> 32));
    put32(packet + 28, map);
    put32(packet + 32, bytes);
    put32(packet + 36, 0); /* No sequence number or timestamp. */
    put32(packet + 40, 0);
    put32(packet + 44, 0);
    put32(packet + 48, 0);
    return true;
}

bool q6_pcm_map(uint8_t packet[Q6_PCM_MAP_SIZE], uint32_t token, uint64_t address, uint32_t bytes)
{
    if (!bytes || ((address | bytes) & 4095) || address >= (UINT64_C(1) << 36) ||
        bytes > (UINT64_C(1) << 36) - address)
        return false;
    command(packet, Q6_PCM_MAP_SIZE, APR_ASM, 0, token, ASM_MAP);
    put16(packet + 20, 3); /* 4 KiB shared memory pool. */
    put16(packet + 22, 1);
    put32(packet + 24, 0); /* Physical address mode. */
    put32(packet + 28, (uint32_t)address);
    put32(packet + 32, (uint32_t)(address >> 32));
    put32(packet + 36, bytes);
    return true;
}

void q6_mi2s_config(uint8_t packet[Q6_MI2S_CONFIG_SIZE], uint32_t token)
{
    command(packet, Q6_MI2S_CONFIG_SIZE, APR_AFE, 0, token, AFE_SET_PARAM);
    put16(packet + 20, AFE_PRIMARY_MI2S_RX);
    put16(packet + 22, 32); /* Inline parameter header and I2S payload. */
    put32(packet + 24, 0);
    put32(packet + 28, 0);
    put32(packet + 32, 0);
    put32(packet + 36, 0x1020C); /* Audio device interface module. */
    put32(packet + 40, 0x1020D); /* I2S configuration parameter. */
    put16(packet + 44, 20);
    put16(packet + 46, 0);
    put32(packet + 48, 1); /* I2S API version. */
    put16(packet + 52, 16);
    put16(packet + 54, 1); /* SD0. */
    put16(packet + 56, 1); /* Stereo. */
    put16(packet + 58, 1); /* Internally generated word select. */
    put32(packet + 60, 48000);
    put32(packet + 64, 0); /* Linear PCM and reserved field. */
}

void q6_mi2s_control(uint8_t packet[Q6_MI2S_CONTROL_SIZE], uint32_t token, bool start)
{
    command(packet, Q6_MI2S_CONTROL_SIZE, APR_AFE, 0, token, start ? AFE_START : AFE_STOP);
    put32(packet + 20, AFE_PRIMARY_MI2S_RX);
}

void q6_speaker_open(uint8_t packet[Q6_SPEAKER_OPEN_SIZE], uint32_t token)
{
    command(packet, Q6_SPEAKER_OPEN_SIZE, APR_ADM, AFE_PRIMARY_MI2S_RX, token, ADM_OPEN);
    put16(packet + 20, 0);
    put16(packet + 22, 1); /* Playback processing path. */
    put16(packet + 24, AFE_PRIMARY_MI2S_RX);
    put16(packet + 26, 0xFFFF);
    put32(packet + 28, 0x10314); /* Default device topology. */
    put16(packet + 32, 2);
    put16(packet + 34, 16);
    put32(packet + 36, 48000);
    put32(packet + 40, 0x00000201);
    put32(packet + 44, 0);
}

static void set_clock(uint8_t packet[Q6_MI2S_CLOCK_SIZE], uint32_t token,
                      uint32_t clock_id, uint32_t rate, bool enable)
{
    command(packet, Q6_MI2S_CLOCK_SIZE, APR_AFE, 0, token, AFE_SET_SERVICE_PARAM);
    put32(packet + 20, 32);
    put32(packet + 24, 0);
    put32(packet + 28, 0);
    put32(packet + 32, 0);
    put32(packet + 36, 0x1028F);
    put32(packet + 40, 0x10290);
    put32(packet + 44, 20);
    put32(packet + 48, 1);
    put32(packet + 52, clock_id);
    put32(packet + 56, rate);
    put32(packet + 60, 1);
    put32(packet + 64, enable ? 1U : 0U);
}

void q6_mi2s_clock(uint8_t packet[Q6_MI2S_CLOCK_SIZE], uint32_t token, bool enable)
{
    set_clock(packet, token, 0x100, 1536000, enable);
}

void q6_codec_clock(uint8_t packet[Q6_MI2S_CLOCK_SIZE], uint32_t token, bool enable)
{
    set_clock(packet, token, 0x303, 9600000, enable);
}

void q6_pcm_pause(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint8_t session, uint8_t stream)
{
    command(packet, Q6_PCM_CLOSE_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_SESSION_CMD_PAUSE);
}

void q6_pcm_flush(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint8_t session, uint8_t stream)
{
    command(packet, Q6_PCM_CLOSE_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_STREAM_CMD_FLUSH);
}

void q6_pcm_close(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint8_t session, uint8_t stream)
{
    command(packet, Q6_PCM_CLOSE_SIZE, APR_ASM, (uint16_t)((uint16_t)session << 8 | stream), token, ASM_CLOSE);
}

void q6_pcm_unmap(uint8_t packet[Q6_PCM_UNMAP_SIZE], uint32_t token, uint32_t map)
{
    command(packet, Q6_PCM_UNMAP_SIZE, APR_ASM, 0, token, ASM_UNMAP);
    put32(packet + 20, map);
}

void q6_speaker_close(uint8_t packet[Q6_PCM_CLOSE_SIZE], uint32_t token, uint16_t endpoint)
{
    command(packet, Q6_PCM_CLOSE_SIZE, APR_ADM, AFE_PRIMARY_MI2S_RX, token, ADM_CLOSE);
    put16(packet + 10, endpoint);
}

bool q6_speaker_route(uint8_t packet[Q6_SPEAKER_ROUTE_SIZE], uint32_t token,
                      uint8_t session, uint16_t endpoint)
{
    if (!session || session > 8 || endpoint == 0xFFFF)
        return false;
    command(packet, Q6_SPEAKER_ROUTE_SIZE, APR_ADM, 0, token, ADM_MATRIX_ROUTE);
    put32(packet + 20, 0); /* Playback matrix. */
    put32(packet + 24, 1); /* One session. */
    put16(packet + 28, session);
    put16(packet + 30, 1); /* One device processor. */
    put16(packet + 32, endpoint);
    put16(packet + 34, 0);
    return true;
}
