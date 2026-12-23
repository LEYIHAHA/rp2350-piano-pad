/*
 * PianoPad - RP2350B core board (STEP-RP2350B) + 电子琴拓展版 (piano expansion board)
 *
 * Core 0 : key scanning, octave shift, LED bar (volume), 7-seg display, ADC
 *          buttons (record / play / clear), flash recorder, USB CDC protocol.
 * Core 1 : audio engine (wavetable additive synth + PWM/DMA output stage).
 */
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/time.h"
#include "pico/stdio_usb.h"
#include "hardware/gpio.h"

#include "config.h"
#include "piano_keys.h"
#include "audio.h"
#include "led_bar.h"
#include "seg7.h"
#include "buttons_adc.h"
#include "recorder.h"
#include "usb_link.h"

#define FW_VERSION "1.0"

static int            s_octave_shift = OCTAVE_SHIFT_DEFAULT;
static uint8_t        s_key_midi[PIANO_KEY_COUNT];
static bool           s_key_active[PIANO_KEY_COUNT];

static uint8_t        s_volume = 6;
static audio_mode_t   s_mode = AUDIO_MODE_SPEAKER;

static int            s_mode_raw = 1;
static uint32_t       s_mode_raw_since = 0;

static rec_state_t    s_rec_state = REC_IDLE;
static bool           s_usb_prev_connected = false;
static uint8_t        s_div5 = 0;

static void cb_volume(int level);

/* ------------------------------------------------------------------------- */
static const char *state_name(rec_state_t s)
{
    switch (s) {
    case REC_RECORDING: return "REC";
    case REC_PLAYING:   return "PLAY";
    default:            return "IDLE";
    }
}

static void send_hello(void)
{
    usb_link_send("HELLO " FW_VERSION " MODE=%s OCT=%d VOL=%d STATE=%s N=%u\n",
                  (s_mode == AUDIO_MODE_SPEAKER) ? "SPK" : "BUZ",
                  s_octave_shift, (int)s_volume, state_name(s_rec_state),
                  (unsigned)recorder_event_count());
}

static void send_state(void)
{
    usb_link_send("ST %s\n", state_name(s_rec_state));
}

/* ------------------------------------------------------------------------- */
/* recorder control                                                          */
/* ------------------------------------------------------------------------- */
static void finish_recording(uint32_t now_ms, bool add_held_note_offs)
{
    if (s_rec_state != REC_RECORDING) return;
    if (add_held_note_offs) {
        for (int i = 0; i < PIANO_KEY_COUNT; i++) {
            if (s_key_active[i]) {
                if (!recorder_record(false, s_key_midi[i], now_ms)) break;
            }
        }
    }
    bool ok = recorder_stop_rec(now_ms);
    s_rec_state = REC_IDLE;
    send_state();
    usb_link_send("MSG %s %u\n", ok ? "SAVED" : "SAVEERR",
                  (unsigned)recorder_event_count());
}

static void stop_playback(void)
{
    if (s_rec_state != REC_PLAYING) return;
    recorder_play_stop();
    audio_all_off();
    s_rec_state = REC_IDLE;
    send_state();
}

static void on_adc_button(adc_btn_t b, uint32_t now_ms)
{
    /* raw value is handy for diagnosing button decoding on real hardware */
    usb_link_send("BTN %d %u\n", (int)b, (unsigned)buttons_adc_last_raw());

    switch (b) {
    case ADCBTN_KEY1:                       /* record toggle */
        if (s_rec_state == REC_PLAYING) stop_playback();
        if (s_rec_state == REC_RECORDING) {
            finish_recording(now_ms, true);
        } else {
            recorder_start_rec(now_ms);
            s_rec_state = REC_RECORDING;
            send_state();
            usb_link_send("MSG REC\n");
        }
        break;

    case ADCBTN_KEY2:                       /* play / stop recorded melody */
        if (s_rec_state == REC_PLAYING) {
            stop_playback();
        } else if (s_rec_state == REC_IDLE) {
            if (recorder_play_start(now_ms)) {
                s_rec_state = REC_PLAYING;
                send_state();
                usb_link_send("MSG PLAY\n");
            } else {
                usb_link_send("MSG EMPTY\n");
            }
        }
        break;

    case ADCBTN_KEY3:                       /* clear stored melody */
        if (s_rec_state == REC_PLAYING) audio_all_off();
        recorder_play_stop();
        recorder_clear();
        s_rec_state = REC_IDLE;
        send_state();
        usb_link_send("MSG CLEARED\n");
        break;

    case ADCBTN_KEY4: {                     /* volume up: cycles 0..8, also drives host slider */
        int nv = (s_volume >= 8) ? 0 : ((int)s_volume + 1);
        cb_volume(nv);
        usb_link_send("VOL %d\n", (int)s_volume);
        usb_link_send("MSG VOL %d\n", (int)s_volume);
        break;
    }

    default:
        break;
    }
}

static void poll_playback(uint32_t now_ms)
{
    if (s_rec_state != REC_PLAYING) return;
    for (int k = 0; k < 8; k++) {
        bool on = false;
        uint8_t midi = 0;
        int r = recorder_poll_play(now_ms, &on, &midi);
        if (r == 1) {
            if (on) audio_note_on(midi);
            else    audio_note_off(midi);
            usb_link_send("P %u %d\n", (unsigned)midi, on ? 1 : 0);
        } else if (r == -1) {
            s_rec_state = REC_IDLE;
            send_state();
            break;
        } else {
            break;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* octave + piano keys                                                       */
/* ------------------------------------------------------------------------- */
static void octave_step(int dir)
{
    int ns = s_octave_shift + dir;
    if (ns < OCTAVE_SHIFT_MIN) ns = OCTAVE_SHIFT_MIN;
    if (ns > OCTAVE_SHIFT_MAX) ns = OCTAVE_SHIFT_MAX;
    if (ns == s_octave_shift) return;
    s_octave_shift = ns;
    usb_link_send("OCT %d %d\n", s_octave_shift, MIDI_C4 + s_octave_shift * 12);
}

static void handle_keys(uint32_t now_ms)
{
    uint32_t press = keys_take_pressed();
    uint32_t rel   = keys_take_released();

    if (press & (1u << PIANO_KEY_COUNT))       octave_step(-1);   /* SW14 */
    if (press & (1u << (PIANO_KEY_COUNT + 1))) octave_step(+1);   /* SW15 */

    for (int i = 0; i < PIANO_KEY_COUNT; i++) {
        uint32_t bit = 1u << i;

        if (press & bit) {
            uint8_t midi = (uint8_t)(MIDI_C4 + s_octave_shift * 12 + i);
            s_key_midi[i] = midi;
            s_key_active[i] = true;
            audio_note_on(midi);
            usb_link_send("K %d 1 %u\n", i, (unsigned)midi);

            if (s_rec_state == REC_RECORDING) {
                if (!recorder_record(true, midi, now_ms)) {
                    finish_recording(now_ms, false);       /* buffer full */
                }
            }
        }

        if (rel & bit) {
            if (s_key_active[i]) {
                uint8_t midi = s_key_midi[i];
                s_key_active[i] = false;
                audio_note_off(midi);
                usb_link_send("K %d 0 %u\n", i, (unsigned)midi);

                if (s_rec_state == REC_RECORDING) {
                    if (!recorder_record(false, midi, now_ms)) {
                        finish_recording(now_ms, false);
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* output mode switch (SW16 "D/A" on the expansion board, GPIO29)            */
/* ------------------------------------------------------------------------- */
static void handle_mode_switch(uint32_t now_ms)
{
    int raw = gpio_get(MODE_SWITCH_PIN) ? 1 : 0;
    if (raw != s_mode_raw) {
        s_mode_raw = raw;
        s_mode_raw_since = now_ms;
        return;
    }
    if ((now_ms - s_mode_raw_since) < 25) return;

    audio_mode_t want = raw ? AUDIO_MODE_SPEAKER : AUDIO_MODE_BUZZER;
    if (want != s_mode) {
        s_mode = want;
        audio_set_mode(want);
        usb_link_send("MODE %s\n", (want == AUDIO_MODE_SPEAKER) ? "SPK" : "BUZ");
        usb_link_send("MSG MODE %s\n", (want == AUDIO_MODE_SPEAKER) ? "SPK" : "BUZ");
    }
}

/* ------------------------------------------------------------------------- */
/* USB command handlers                                                      */
/* ------------------------------------------------------------------------- */
static void cb_hello(void)      { send_hello(); }

static void cb_volume(int level)
{
    if (level < 0) level = 0;
    if (level > 8) level = 8;
    s_volume = (uint8_t)level;
    audio_set_volume(s_volume);
    led_bar_set_level(s_volume);
}

static void cb_note_on(uint8_t midi)  { audio_note_on(midi); }
static void cb_note_off(uint8_t midi) { audio_note_off(midi); }
static void cb_all_off(void)          { audio_all_off(); }

static const usb_handlers_t kUsbHandlers = {
    .on_hello    = cb_hello,
    .on_volume   = cb_volume,
    .on_note_on  = cb_note_on,
    .on_note_off = cb_note_off,
    .on_all_off  = cb_all_off,
};

/* ------------------------------------------------------------------------- */
/* display helpers                                                           */
/* ------------------------------------------------------------------------- */
static void refresh_display(uint32_t now_ms)
{
    if (s_rec_state == REC_RECORDING) {
        seg7_set_text(((now_ms / 300u) & 1u) ? "rC" : "  ");
    } else if (s_rec_state == REC_PLAYING) {
        seg7_set_text("PL");
    } else {
        char t[3];
        t[0] = 'C';
        t[1] = (char)('0' + (4 + s_octave_shift));
        t[2] = '\0';
        seg7_set_text(t);
    }
    gpio_put(STATUS_LED_PIN, (s_rec_state != REC_IDLE) ? 1 : 0);
}

/* ------------------------------------------------------------------------- */
/* 1 ms periodic task                                                        */
/* ------------------------------------------------------------------------- */
static void task_1ms(void)
{
    uint32_t now_ms = (uint32_t)(time_us_64() / 1000u);

    keys_tick();
    handle_keys(now_ms);

    if (++s_div5 >= 5) {
        s_div5 = 0;
        buttons_adc_tick();
        adc_btn_t b = buttons_adc_take_press();
        if (b != ADCBTN_NONE) on_adc_button(b, now_ms);
    }

    handle_mode_switch(now_ms);
    poll_playback(now_ms);

    refresh_display(now_ms);
    led_bar_tick();
    seg7_tick();

    usb_link_poll();

    bool connected = usb_link_connected();
    if (connected && !s_usb_prev_connected) {
        send_hello();
    }
    s_usb_prev_connected = connected;
}

/* ------------------------------------------------------------------------- */
int main(void)
{
    stdio_init_all();
    usb_link_init();
    usb_link_set_handlers(&kUsbHandlers);

    keys_init();
    led_bar_init();
    seg7_init();
    buttons_adc_init();

    gpio_init(STATUS_LED_PIN);
    gpio_set_dir(STATUS_LED_PIN, GPIO_OUT);
    gpio_put(STATUS_LED_PIN, 0);

    gpio_init(MODE_SWITCH_PIN);
    gpio_set_dir(MODE_SWITCH_PIN, GPIO_IN);
    s_mode_raw = gpio_get(MODE_SWITCH_PIN) ? 1 : 0;
    s_mode_raw_since = (uint32_t)(time_us_64() / 1000u);
    s_mode = s_mode_raw ? AUDIO_MODE_SPEAKER : AUDIO_MODE_BUZZER;

    audio_init();                 /* claims DMA channel, generates all wavetables */
    audio_set_mode(s_mode);
    audio_set_volume(s_volume);
    led_bar_set_level(s_volume);

    recorder_init();              /* load recorded melody from flash */
    s_rec_state = recorder_get_state();

    audio_launch();               /* start audio engine on core 1 */

    uint32_t next_ms = (uint32_t)(time_us_64() / 1000u);

    while (true) {
        uint32_t now_ms = (uint32_t)(time_us_64() / 1000u);
        if ((int32_t)(now_ms - next_ms) >= 0) {
            next_ms += 1u;
            if ((int32_t)(now_ms - next_ms) > 100) next_ms = now_ms + 1u;
            task_1ms();
        } else {
            tight_loop_contents();
        }
    }
}
