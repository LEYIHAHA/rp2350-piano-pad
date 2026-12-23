#ifndef LED_BAR_H
#define LED_BAR_H

#include <stdint.h>

/*
 * 8 LEDs (D3..D10) on the STEP-RP2350B core board, charlieplexed on 4 pins
 * (GPIO27/26/25/24 = nets IO1..IO4 of sheet "4IO_8LEDS").
 *
 * Each "volume level" (0..8) is rendered by time-multiplexing a small set of
 * pin states (H = drive high, L = drive low, Z = high impedance). All LEDs that
 * belong to the same bar level are lit simultaneously inside a slot, so the
 * duty cycle stays as high as the 4-pin charlieplex wiring allows.
 */
void led_bar_init(void);

/* level: 0 (all off) .. 8 (all 8 LEDs on) */
void led_bar_set_level(int level);

/* Call every 1 ms: advances the multiplexing state machine. */
void led_bar_tick(void);

#endif /* LED_BAR_H */
