#include "audio.h"
#include "config.h"

#include <math.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/time.h"
#include "pico/multicore.h"
#include "pico/flash.h"
#include "hardware/pwm.h"
#include "hardware/dma.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"

/* ------------------------------------------------------------------------- */
/* constants                                                                 */
/* ------------------------------------------------------------------------- */
#define AUDIO_FS            62500.0f          /* audio sample rate (Hz)        */
#define AUDIO_FRAME_US      16                /* 1e6 / 62500 = 16 us exactly   */

#define RING_SAMPLES        256               /* audio samples in the ring     */
#define RING_REPEAT         4                 /* PWM periods per sample        */
#define RING_LEN            (RING_SAMPLES * RING_REPEAT)   /* 1024 halfwords  */
#define RING_MASK           (RING_LEN - 1)
#define RING_RING_BITS      11                /* 2048 bytes                    */
#define AUDIO_PREFILL_SAMPLES 64

#define PWM_CENTER          300               /* 50% of 0..599 = analog mid    */

#define MAX_VOICES          16
#define HARMONICS           15
#define TABLE_LEN           512
#define TABLE_MASK          (TABLE_LEN - 1)

#define EVQ_SIZE            64
#define EVQ_MASK            (EVQ_SIZE - 1)

#define NOTE_ON_EVT         0
#define NOTE_OFF_EVT        1
#define ALL_OFF_EVT         2

/* Piano-like harmonic amplitude profile (relative to the fundamental).
 * Reference: CQZHOUZR piano timbre analysis (1st..15th partials). */
static const float kHarmAmp[HARMONICS] = {
    1.000f, 0.340f, 0.102f, 0.085f, 0.070f,
    0.065f, 0.028f, 0.085f, 0.011f, 0.030f,
    0.010f, 0.014f, 0.012f, 0.013f, 0.004f,
};

/* Master gain per volume step (level 0..8). */
static const float kVolGain[9] = {
    0.000f, 0.060f, 0.122f, 0.188f, 0.255f, 0.322f, 0.388f, 0.452f, 0.520f,
};

/* ------------------------------------------------------------------------- */
/* state shared between cores                                                */
/* ------------------------------------------------------------------------- */
static int16_t s_tables[128][TABLE_LEN];      /* 128 KB in .bss               */
static uint8_t s_table_ready[128];

typedef struct {
    uint8_t  active;
    uint8_t  releasing;
    uint8_t  attacking;
    uint8_t  midi;
    uint32_t phase;
    uint32_t phase_inc;
    float    env;
    float    decay;        /* per-sample multiplier while held                */
} voice_t;

static voice_t s_voices[MAX_VOICES];

typedef struct {
    uint8_t type;
    uint8_t midi;
} audio_evt_t;

static audio_evt_t s_evq[EVQ_SIZE];
static volatile uint8_t s_evq_head;   /* consumer (core 1) */
static volatile uint8_t s_evq_tail;   /* producer (core 0) */

static volatile uint8_t s_req_mode = AUDIO_MODE_SPEAKER;
static volatile uint8_t s_volume   = 6;
static volatile bool    s_pause_req = false;
static volatile bool    s_pause_ack = false;

/* ------------------------------------------------------------------------- */
/* DMA ring buffer (core 1 only)                                             */
/* ------------------------------------------------------------------------- */
static int s_dma_ch = -1;
static uint16_t s_ring[RING_LEN] __attribute__((aligned(RING_LEN * sizeof(uint16_t))));
static uint32_t s_ring_wr = 0;         /* producer index, in halfwords */
static bool     s_dma_running = false;
static uint8_t  s_hw_mode = 0xFF;
static int      s_buzzer_lead = -2;
static float    s_dither_err = 0.0f;

/* ------------------------------------------------------------------------- */
/* wavetable generation                                                      */
/* ------------------------------------------------------------------------- */
static float s_tmp[TABLE_LEN];

static void make_table(uint8_t midi)
{
    float f = 440.0f * exp2f(((float)midi - 69.0f) / 12.0f);
    int hmax = (int)(0.45f * AUDIO_FS / f);
    if (hmax > HARMONICS) hmax = HARMONICS;
    if (hmax < 1) hmax = 1;

    for (int k = 0; k < TABLE_LEN; k++) s_tmp[k] = 0.0f;

    /* Add harmonics using a rotating phasor (cheap & accurate enough). */
    for (int h = 1; h <= hmax; h++) {
        float w  = 6.28318530718f * (float)h / (float)TABLE_LEN;
        float cw = cosf(w);
        float sw = sinf(w);
        float s  = 0.0f;      /* sin(h * 2*pi*k/N) */
        float c  = 1.0f;      /* cos(h * 2*pi*k/N) */
        float a  = kHarmAmp[h - 1];
        for (int k = 0; k < TABLE_LEN; k++) {
            s_tmp[k] += a * s;
            float ns = s * cw + c * sw;
            float nc = c * cw - s * sw;
            s = ns;
            c = nc;
        }
    }

    float peak = 0.0f;
    for (int k = 0; k < TABLE_LEN; k++) {
        float a = fabsf(s_tmp[k]);
        if (a > peak) peak = a;
    }
    float scale = (peak > 1e-9f) ? (27000.0f / peak) : 0.0f;
    for (int k = 0; k < TABLE_LEN; k++) {
        s_tables[midi][k] = (int16_t)(s_tmp[k] * scale);
    }
    s_table_ready[midi] = 1;
}

static void generate_all_tables(void)
{
    for (int m = 0; m < 128; m++) make_table((uint8_t)m);
}

/* ------------------------------------------------------------------------- */
/* voice handling (core 1 only)                                              */
/* ------------------------------------------------------------------------- */
static float note_to_hz(uint8_t midi)
{
    return 440.0f * exp2f(((float)midi - 69.0f) / 12.0f);
}

static void voice_note_on(uint8_t midi)
{
    if (midi > 127) return;

    voice_t *pick = NULL;
    /* re-trigger the same note if it is still sounding */
    for (int i = 0; i < MAX_VOICES; i++) {
        if (s_voices[i].active && s_voices[i].midi == midi) { pick = &s_voices[i]; break; }
    }
    /* otherwise a free voice */
    if (!pick) {
        for (int i = 0; i < MAX_VOICES; i++) {
            if (!s_voices[i].active) { pick = &s_voices[i]; break; }
        }
    }
    /* steal the quietest voice */
    if (!pick) {
        pick = &s_voices[0];
        for (int i = 1; i < MAX_VOICES; i++) {
            if (s_voices[i].env < pick->env) pick = &s_voices[i];
        }
    }

    float f = note_to_hz(midi);
    float tau = 1.55f * exp2f(-((float)midi - 60.0f) / 24.0f);
    if (tau < 0.35f) tau = 0.35f;
    if (tau > 2.40f) tau = 2.40f;

    pick->active    = 1;
    pick->releasing = 0;
    pick->attacking = 1;
    pick->midi      = midi;
    pick->phase     = 0;
    pick->phase_inc = (uint32_t)((double)f / (double)AUDIO_FS * 4294967296.0);
    pick->env       = 0.0f;
    pick->decay     = expf(-1.0f / (tau * AUDIO_FS));
}

static void voice_note_off(uint8_t midi)
{
    for (int i = 0; i < MAX_VOICES; i++) {
        voice_t *v = &s_voices[i];
        if (v->active && v->midi == midi && !v->releasing) {
            v->releasing = 1;
            v->attacking = 0;
        }
    }
}

static void voice_all_off(void)
{
    for (int i = 0; i < MAX_VOICES; i++) {
        if (s_voices[i].active) {
            s_voices[i].releasing = 1;
            s_voices[i].attacking = 0;
        }
    }
}

static void process_events(void)
{
    while (s_evq_head != s_evq_tail) {
        audio_evt_t e = s_evq[s_evq_head];
        __dmb();
        s_evq_head = (uint8_t)((s_evq_head + 1) & EVQ_MASK);
        switch (e.type) {
        case NOTE_ON_EVT:  voice_note_on(e.midi);  break;
        case NOTE_OFF_EVT: voice_note_off(e.midi); break;
        default:           voice_all_off();        break;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* synthesis (core 1 only)                                                   */
/* ------------------------------------------------------------------------- */
static const float kAttackStep = 1.0f / (0.004f * AUDIO_FS);   /* 4 ms */
static const float kReleaseCoef = 0.999000f;                   /* tau ~ 16 ms @ 62.5 kHz */

static inline float table_lookup(const int16_t *t, uint32_t phase)
{
    uint32_t idx  = phase >> 23;                    /* 0..511 */
    uint32_t frac = (phase >> 7) & 0xFFFFu;         /* 16-bit fraction */
    float a = (float)t[idx];
    float b = (float)t[(idx + 1u) & TABLE_MASK];
    return a + (b - a) * ((float)frac * (1.0f / 65536.0f));
}

/* Produces one mono sample in [-1, 1] (before master gain / limiter). */
static float synth_next_sample(void)
{
    float sum = 0.0f;
    for (int i = 0; i < MAX_VOICES; i++) {
        voice_t *v = &s_voices[i];
        if (!v->active) continue;

        if (v->attacking) {
            v->env += kAttackStep;
            if (v->env >= 1.0f) {
                v->env = 1.0f;
                v->attacking = 0;
            }
        } else {
            v->env *= v->releasing ? kReleaseCoef : v->decay;
        }
        if (v->env < 0.0005f) {
            v->active = 0;
            continue;
        }

        v->phase += v->phase_inc;
        sum += table_lookup(s_tables[v->midi], v->phase) * v->env;
    }
    return sum * (1.0f / 32768.0f);
}

static inline float soft_clip(float x)
{
    const float knee = 0.80f;
    if (x > knee) {
        float t = (x - knee) * 5.0f;
        if (t > 4.0f) t = 4.0f;
        return knee + (1.0f - knee) * tanhf(t);
    }
    if (x < -knee) {
        float t = (-x - knee) * 5.0f;
        if (t > 4.0f) t = 4.0f;
        return -(knee + (1.0f - knee) * tanhf(t));
    }
    return x;
}

/* One sample -> 16-bit PWM compare value (0..599). Includes soft limiting,
 * master volume and first-order error-feedback dithering. */
static uint16_t synth_next_duty(void)
{
    float sum = synth_next_sample();
    uint8_t vol = s_volume;
    if (vol > 8) vol = 8;
    float y = soft_clip(sum * kVolGain[vol]);

    float target = y * 299.5f + s_dither_err;
    int d = (int)(target >= 0.0f ? target + 0.5f : target - 0.5f);
    if (d > 299) d = 299;
    if (d < -299) d = -299;
    s_dither_err = target - (float)d;
    if (s_dither_err > 1.0f) s_dither_err = 1.0f;
    if (s_dither_err < -1.0f) s_dither_err = -1.0f;
    return (uint16_t)(PWM_CENTER + d);
}

static int lead_voice_midi(void)
{
    int best = -1;
    for (int i = 0; i < MAX_VOICES; i++) {
        voice_t *v = &s_voices[i];
        if (v->active && !v->releasing && v->env > 0.01f) {
            if ((int)v->midi > best) best = (int)v->midi;
        }
    }
    return best;
}

/* ------------------------------------------------------------------------- */
/* PWM / DMA output stage (core 1 only)                                      */
/* ------------------------------------------------------------------------- */
static void hw_init_once(void)
{
    gpio_set_function(SPK_PWM_PIN, GPIO_FUNC_PWM);
    gpio_set_function(BUZ_PWM_PIN, GPIO_FUNC_PWM);

    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv(&cfg, 1.0f);
    pwm_config_set_wrap(&cfg, AUDIO_PWM_WRAP);
    /* GPIO20/21 -> PWM slice 2 (channels A/B), see config.h */
    pwm_init(AUDIO_PWM_SLICE, &cfg, true);
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_A, PWM_CENTER);
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
}

static inline uint32_t ring_read_index(void)
{
    uint32_t addr = dma_hw->ch[s_dma_ch].read_addr;
    return ((addr - (uint32_t)(uintptr_t)s_ring) & (RING_LEN * 2u - 1u)) >> 1;
}

static void speaker_start(void)
{
    pwm_set_clkdiv(AUDIO_PWM_SLICE, 1.0f);
    pwm_set_wrap(AUDIO_PWM_SLICE, AUDIO_PWM_WRAP);
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_A, PWM_CENTER);

    s_dither_err = 0.0f;
    s_ring_wr = 0;
    for (int i = 0; i < RING_LEN; i++) s_ring[i] = PWM_CENTER;

    /* Pre-fill a few milliseconds of real audio before starting the DMA so the
     * very first PWM periods already carry valid samples. */
    for (int k = 0; k < AUDIO_PREFILL_SAMPLES; k++) {
        uint16_t duty = synth_next_duty();
        for (int r = 0; r < RING_REPEAT; r++) {
            s_ring[(s_ring_wr + (uint32_t)r) & RING_MASK] = duty;
        }
        s_ring_wr = (s_ring_wr + RING_REPEAT) & RING_MASK;
    }
    __dmb();

    dma_channel_config c = dma_channel_get_default_config(s_dma_ch);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_ring(&c, false, RING_RING_BITS);   /* wrap read address */
    channel_config_set_dreq(&c, DREQ_PWM_WRAP0 + AUDIO_PWM_SLICE);
    dma_channel_configure(s_dma_ch, &c,
                          (void *)&pwm_hw->slice[AUDIO_PWM_SLICE].cc,
                          s_ring, 0xFFFFFFFFu, false);
    dma_channel_set_read_addr(s_dma_ch, s_ring, true);    /* go */
    s_dma_running = true;
}

static void speaker_stop(void)
{
    if (s_dma_running) {
        dma_channel_abort(s_dma_ch);
        s_dma_running = false;
    }
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_A, PWM_CENTER);
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
}

static void buzzer_start(void)
{
    if (s_dma_running) {
        dma_channel_abort(s_dma_ch);
        s_dma_running = false;
    }
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_A, 0);
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
    pwm_set_clkdiv(AUDIO_PWM_SLICE, 1.0f);
    pwm_set_wrap(AUDIO_PWM_SLICE, AUDIO_PWM_WRAP);
    s_buzzer_lead = -2;
}

static void buzzer_update(void)
{
    int lead = lead_voice_midi();
    if (lead == s_buzzer_lead) return;
    s_buzzer_lead = lead;

    if (lead < 0) {
        pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
        return;
    }

    float f = note_to_hz((uint8_t)lead);
    uint32_t wrap;

    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
    if (f >= 980.0f) {
        /* 250000 / f is in [1, 255.9] for f >= 980 Hz */
        pwm_set_wrap(AUDIO_PWM_SLICE, AUDIO_PWM_WRAP);
        pwm_set_clkdiv(AUDIO_PWM_SLICE, 250000.0f / f);
        wrap = AUDIO_PWM_WRAP;
    } else {
        /* low notes: keep divider at 250 and enlarge the wrap value */
        pwm_set_clkdiv(AUDIO_PWM_SLICE, 250.0f);
        float w = 600000.0f / f;            /* wrap + 1 */
        if (w < 2.0f) w = 2.0f;
        if (w > 65535.0f) w = 65535.0f;
        wrap = (uint32_t)(w + 0.5f) - 1u;
        pwm_set_wrap(AUDIO_PWM_SLICE, (uint16_t)wrap);
    }
    pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, (uint16_t)((wrap + 1u) / 2u));
}

/* ------------------------------------------------------------------------- */
/* core 1 main loop                                                          */
/* ------------------------------------------------------------------------- */
static void audio_core1_entry(void)
{
    flash_safe_execute_core_init();
    hw_init_once();

    uint64_t next_us = time_us_64();

    while (true) {
        /* flash write in progress on core 0: silence output and wait */
        if (s_pause_req) {
            if (s_hw_mode == AUDIO_MODE_SPEAKER) speaker_stop();
            else if (s_hw_mode == AUDIO_MODE_BUZZER) {
                pwm_set_chan_level(AUDIO_PWM_SLICE, PWM_CHAN_B, 0);
            }
            s_pause_ack = true;
            while (s_pause_req) tight_loop_contents();
            s_pause_ack = false;
            s_hw_mode = 0xFF;               /* force full re-init on resume */
            next_us = time_us_64();
            continue;
        }

        uint8_t want = s_req_mode;
        if (want != s_hw_mode) {
            if (want == AUDIO_MODE_SPEAKER) speaker_start();
            else buzzer_start();
            s_hw_mode = want;
        }

        process_events();

        if (s_hw_mode == AUDIO_MODE_SPEAKER) {
            uint32_t rd = ring_read_index();
            uint32_t used = (s_ring_wr - rd) & RING_MASK;
            if (used <= RING_LEN - 2 * RING_REPEAT) {
                uint16_t duty = synth_next_duty();
                for (int r = 0; r < RING_REPEAT; r++) {
                    s_ring[(s_ring_wr + (uint32_t)r) & RING_MASK] = duty;
                }
                __dmb();
                s_ring_wr = (s_ring_wr + RING_REPEAT) & RING_MASK;
            } else {
                tight_loop_contents();
            }
        } else {
            (void)synth_next_sample();      /* keep envelopes running */
            buzzer_update();
            uint64_t now = time_us_64();
            /* resync after pauses / mode changes so the envelope clock never runs fast or slow */
            if (next_us < now || next_us > now + 500) next_us = now;
            next_us += AUDIO_FRAME_US;
            busy_wait_until(next_us);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* public API (core 0)                                                       */
/* ------------------------------------------------------------------------- */
void audio_init(void)
{
    s_dma_ch = (int)dma_claim_unused_channel(true);
    s_evq_head = 0;
    s_evq_tail = 0;
    s_req_mode = AUDIO_MODE_SPEAKER;
    s_volume = 6;
    s_pause_req = false;
    s_pause_ack = false;
    memset(s_voices, 0, sizeof(s_voices));
    memset(s_table_ready, 0, sizeof(s_table_ready));
    generate_all_tables();
}

void audio_launch(void)
{
    multicore_launch_core1(audio_core1_entry);
}

static void push_event(uint8_t type, uint8_t midi)
{
    uint8_t next = (uint8_t)((s_evq_tail + 1) & EVQ_MASK);
    if (next == s_evq_head) return;          /* queue full: drop */
    s_evq[s_evq_tail].type = type;
    s_evq[s_evq_tail].midi = midi;
    __dmb();
    s_evq_tail = next;
}

void audio_note_on(uint8_t midi)  { push_event(NOTE_ON_EVT, midi); }
void audio_note_off(uint8_t midi) { push_event(NOTE_OFF_EVT, midi); }
void audio_all_off(void)          { push_event(ALL_OFF_EVT, 0); }

void audio_set_volume(uint8_t level)
{
    if (level > 8) level = 8;
    s_volume = level;
}

void audio_set_mode(audio_mode_t mode)
{
    s_req_mode = (uint8_t)((mode == AUDIO_MODE_BUZZER) ? AUDIO_MODE_BUZZER : AUDIO_MODE_SPEAKER);
}

void audio_pause_for_flash(void)
{
    s_pause_req = true;
    __dmb();
    uint32_t guard = 0;
    while (!s_pause_ack) {
        tight_loop_contents();
        if (++guard > 20000000u) break;      /* never hang forever */
    }
}

void audio_resume_after_flash(void)
{
    s_pause_req = false;
    __dmb();
    uint32_t guard = 0;
    while (s_pause_ack) {
        tight_loop_contents();
        if (++guard > 20000000u) break;
    }
}
