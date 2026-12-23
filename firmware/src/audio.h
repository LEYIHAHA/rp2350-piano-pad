#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

/*
 * Audio engine
 * ------------
 *  - Synth voices use additive synthesis: a per-note, band-limited, 512-point
 *    wavetable that contains the fundamental plus up to 15 harmonics, played
 *    with a piano-like envelope (fast attack, pitch-dependent exponential decay).
 *  - Up to 16 voices can sound at once, so any chord of the 13 keys works.
 *  - Output stage (both on PWM slice 10, 250 kHz carrier):
 *      speaker mode : GPIO20 (channel A) driven by DMA from a ring buffer ->
 *                     300R/100R + 100nF -> RV1 pot -> 8002B amp -> speaker
 *      buzzer mode  : GPIO21 (channel B) driven as a 50% square wave whose
 *                     frequency follows the lead note -> S8050 -> buzzer
 *  - The synth runs on core 1 and is completely independent from key scanning,
 *    recording and USB on core 0.
 */
typedef enum {
    AUDIO_MODE_SPEAKER = 0,   /* MODE switch pin high (VCC side) */
    AUDIO_MODE_BUZZER  = 1,   /* MODE switch pin low  (GND side) */
} audio_mode_t;

/* Core 0: initialise shared state (claims DMA channel, pre-generates tables). */
void audio_init(void);

/* Core 0: start the audio engine on core 1. */
void audio_launch(void);

/* Thread-safe (SPSC queue) note events from core 0. midi = 0..127 */
void audio_note_on(uint8_t midi);
void audio_note_off(uint8_t midi);
void audio_all_off(void);

/* Volume level 0..8 (0 = mute, 8 = max). Also shown on the LED bar by main. */
void audio_set_volume(uint8_t level);

/* Select output path. Can be changed at runtime. */
void audio_set_mode(audio_mode_t mode);

/* Core 0: quiesce / resume audio hardware around flash erase/program. */
void audio_pause_for_flash(void);
void audio_resume_after_flash(void);

#endif /* AUDIO_H */
