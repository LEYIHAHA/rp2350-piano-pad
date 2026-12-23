/*
 * config.h - hardware mapping for STEP-RP2350B + 电子琴拓展版 (piano expansion board)
 *
 * All pin numbers below were derived from the two schematics:
 *   - hardware/schematics/piano-expansion-board-schematic.pdf  (piano expansion board, header J1 "STEPFPGA")
 *   - hardware/schematics/step-rp2350b-core-board-schematic.pdf (core board, header J3 "Ext_Board_IO")
 * The two 40-pin headers mate pin-to-pin (J1 pin N <-> J3 pin N), so:
 *   J1 pin 2..16  = SW1..SW15  -> GPIO4..GPIO18
 *   J1 pin 18     = speaker amp PWM (via 300R/100R + 100nF, RV1 pot, 8002B) -> GPIO20
 *   J1 pin 19     = buzzer PWM (via R19 4.7k, S8050)                        -> GPIO21
 *   J1 pin 23     = SW16 "D/A" switch (VCC / GND) -> mode select           -> GPIO29
 *   J1 pin 1/40   = +3V3 / +5V, pin 20/21 = GND
 */
#ifndef CONFIG_H
#define CONFIG_H

/* ---------------- 13 piano keys + 2 octave keys ---------------- */
#define KEY_FIRST_PIN       4      /* SW1  -> GPIO4 */
#define PIANO_KEY_COUNT     13     /* SW1..SW13: C .. C (one octave + top C) */
#define OCTAVE_KEY_COUNT    2      /* SW14, SW15 */
#define KEY_TOTAL_COUNT     (PIANO_KEY_COUNT + OCTAVE_KEY_COUNT)
#define KEY_OCT_DOWN_PIN    17     /* SW14 (reference: "down") */
#define KEY_OCT_UP_PIN      18     /* SW15 (reference: "up") */

/* ---------------- output mode switch (SW16 "D/A") ---------------- */
#define MODE_SWITCH_PIN     29     /* 1 = speaker (amp), 0 = buzzer */

/* ---------------- audio outputs ---------------- */
#define SPK_PWM_PIN         20     /* speaker amplifier (analog-ish PWM DAC path) */
#define BUZ_PWM_PIN         21     /* buzzer transistor */
/* RP2350 PWM mapping (see pwm.h PWM_GPIO_SLICE_NUM):
 *   GPIO0..31 -> slice = (gpio >> 1) & 7 ; GPIO32..47 -> slice = 8 + ((gpio >> 1) & 3)
 * so GPIO20 & GPIO21 are slice 2, channels A & B. */
#define AUDIO_PWM_SLICE     2      /* GPIO20/21 both belong to PWM slice 2 */
#define AUDIO_PWM_WRAP      599    /* 150MHz / 600 = 250 kHz PWM carrier */

/* ---------------- 8-LED bar on the core board ("4IO_8LEDS") ----------------
 * IO1(GPIO27)..IO4(GPIO24) each drive one charlieplex line through a 1k resistor.
 */
#define LED_PIN_A           27     /* IO1 */
#define LED_PIN_B           26     /* IO2 */
#define LED_PIN_C           25     /* IO3 */
#define LED_PIN_D           24     /* IO4 */

/* ---------------- 2-digit 7-segment display (74HC595 x 2) ---------------- */
#define SEG_SER_PIN         0      /* 74HC595 SER  (serial data)   */
#define SEG_RCK_PIN         1      /* 74HC595 RCLK (latch)         */
#define SEG_SCK_PIN         2      /* 74HC595 SRCLK(shift clock)   */

/* ---------------- misc ---------------- */
#define STATUS_LED_PIN      3      /* D12 green LED (through 1k to GND) */
#define BTN_ADC_PIN         47     /* "Vout" of the 8-button resistor ladder (ADC7) */
#define BTN_ADC_CHANNEL     7
#define WS2812_PIN          46     /* 2x WS2812B-2020 (not used in this project) */

/* ---------------- octave range ---------------- */
#define OCTAVE_SHIFT_MIN    (-3)   /* C1..C2 */
#define OCTAVE_SHIFT_MAX    (3)    /* C7..C8 */
#define OCTAVE_SHIFT_DEFAULT 0     /* C4..C5 */
#define MIDI_C4             60

/* ---------------- recorder ---------------- */
#define REC_MAX_EVENTS      1000
#define REC_FLASH_SECTORS   2      /* 2 x 4KB sectors reserved at the end of flash */

#endif /* CONFIG_H */
