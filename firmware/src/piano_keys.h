#ifndef PIANO_KEYS_H
#define PIANO_KEYS_H

#include <stdint.h>
#include <stdbool.h>

/*
 * 15 keys on the piano expansion board (SW1..SW15), active low, each pulled up
 * to 3V3 with a 4.7k resistor on the expansion board.
 *
 *   index 0..12 : piano keys C .. C (13 keys)
 *   index 13    : SW14 / GPIO17 -> octave down
 *   index 14    : SW15 / GPIO18 -> octave up
 */
void keys_init(void);

/* Call every 1 ms. Does 8-sample shift-register debouncing. */
void keys_tick(void);

/* True while key is stably held down. */
bool keys_is_down(int idx);

/* Returns bitmask of keys that changed to pressed since last call, clears the flags. */
uint32_t keys_take_pressed(void);

/* Returns bitmask of keys that changed to released since last call, clears the flags. */
uint32_t keys_take_released(void);

#endif /* PIANO_KEYS_H */
