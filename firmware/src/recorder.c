#include "recorder.h"
#include "config.h"
#include "audio.h"

#include <string.h>
#include "pico/stdlib.h"
#include "pico/flash.h"
#include "hardware/flash.h"

#define REC_MAGIC        0x504E4F31u   /* "PNO1" */
#define REC_VERSION      1u
#define REC_FLASH_SIZE   (REC_FLASH_SECTORS * FLASH_SECTOR_SIZE)   /* 8192 */
#define REC_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - REC_FLASH_SIZE)
#define REC_HDR_SIZE     16u

typedef struct __attribute__((packed)) {
    uint32_t t_ms;
    uint8_t  type;      /* 1 = note on, 0 = note off */
    uint8_t  midi;
    uint16_t reserved;
} rec_event_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t crc;       /* CRC32 over count * sizeof(rec_event_t) bytes */
} rec_header_t;

static rec_event_t s_events[REC_MAX_EVENTS];
static uint32_t    s_count = 0;

static uint8_t  s_flash_buf[REC_FLASH_SIZE] __attribute__((aligned(4)));

static rec_state_t s_state = REC_IDLE;
static uint32_t    s_rec_start_ms = 0;
static uint32_t    s_play_start_ms = 0;
static uint32_t    s_play_idx = 0;
static uint32_t    s_play_count = 0;

/* ------------------------------------------------------------------------- */
static uint32_t crc32_calc(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else          crc >>= 1;
        }
    }
    return ~crc;
}

typedef struct {
    uint32_t offset;
    uint32_t erase_len;
    const uint8_t *data;
    uint32_t prog_len;
} flash_job_t;

static void flash_job_cb(void *p)
{
    flash_job_t *j = (flash_job_t *)p;
    flash_range_erase(j->offset, j->erase_len);
    flash_range_program(j->offset, j->data, j->prog_len);
}

/* Builds a full 8 KB image (header + events + zero padding) and writes it. */
static bool flash_save_image(uint32_t count)
{
    memset(s_flash_buf, 0, sizeof(s_flash_buf));

    rec_header_t hdr;
    hdr.magic   = REC_MAGIC;
    hdr.version = REC_VERSION;
    hdr.count   = count;
    hdr.crc     = crc32_calc((const uint8_t *)s_events, count * (uint32_t)sizeof(rec_event_t));
    memcpy(s_flash_buf, &hdr, sizeof(hdr));
    if (count) {
        memcpy(s_flash_buf + REC_HDR_SIZE, s_events, count * sizeof(rec_event_t));
    }

    flash_job_t job;
    job.offset    = REC_FLASH_OFFSET;
    job.erase_len = REC_FLASH_SIZE;
    job.data      = s_flash_buf;
    job.prog_len  = REC_FLASH_SIZE;

    audio_pause_for_flash();
    int rc = flash_safe_execute(flash_job_cb, &job, 5000);
    audio_resume_after_flash();
    return rc == 0;   /* PICO_OK */
}

void recorder_init(void)
{
    s_count = 0;
    s_state = REC_IDLE;

    const uint8_t *p = (const uint8_t *)(XIP_BASE + REC_FLASH_OFFSET);
    rec_header_t hdr;
    memcpy(&hdr, p, sizeof(hdr));

    if (hdr.magic != REC_MAGIC || hdr.version != REC_VERSION) return;
    if (hdr.count > REC_MAX_EVENTS) return;

    uint32_t bytes = hdr.count * (uint32_t)sizeof(rec_event_t);
    if (hdr.crc != crc32_calc(p + REC_HDR_SIZE, bytes)) return;

    if (bytes) memcpy(s_events, p + REC_HDR_SIZE, bytes);
    s_count = hdr.count;
}

rec_state_t recorder_get_state(void) { return s_state; }
uint16_t recorder_event_count(void) { return (uint16_t)s_count; }

void recorder_start_rec(uint32_t now_ms)
{
    s_count = 0;
    s_state = REC_RECORDING;
    s_rec_start_ms = now_ms;
}

bool recorder_record(bool note_on, uint8_t midi, uint32_t now_ms)
{
    if (s_state != REC_RECORDING) return true;
    if (s_count >= REC_MAX_EVENTS) return false;

    rec_event_t *e = &s_events[s_count++];
    e->t_ms     = now_ms - s_rec_start_ms;
    e->type     = note_on ? 1u : 0u;
    e->midi     = midi;
    e->reserved = 0;
    return true;
}

bool recorder_stop_rec(uint32_t now_ms)
{
    (void)now_ms;
    if (s_state != REC_RECORDING) return false;
    s_state = REC_IDLE;
    return flash_save_image(s_count);
}

void recorder_clear(void)
{
    s_state = REC_IDLE;
    s_count = 0;
    (void)flash_save_image(0);
}

bool recorder_play_start(uint32_t now_ms)
{
    if (s_count == 0) return false;
    s_state = REC_PLAYING;
    s_play_start_ms = now_ms;
    s_play_idx = 0;
    s_play_count = s_count;
    return true;
}

void recorder_play_stop(void)
{
    if (s_state == REC_PLAYING) s_state = REC_IDLE;
}

int recorder_poll_play(uint32_t now_ms, bool *is_on, uint8_t *midi)
{
    if (s_state != REC_PLAYING) return 0;

    uint32_t elapsed = now_ms - s_play_start_ms;
    if (s_play_idx < s_play_count) {
        const rec_event_t *e = &s_events[s_play_idx];
        if (e->t_ms <= elapsed) {
            s_play_idx++;
            *is_on = (e->type != 0);
            *midi  = e->midi;
            return 1;
        }
        return 0;
    }

    s_state = REC_IDLE;
    return -1;
}
