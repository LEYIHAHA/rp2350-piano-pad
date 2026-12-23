#ifndef SEG7_H
#define SEG7_H

#include <stdint.h>

/*
 * 2-digit 7-segment display on the STEP-RP2350B core board, driven by two
 * cascaded 74HC595:
 *   U4: segments QA..QH = A,B,C,D,E,F,G,DP
 *   U5: digit commons QA = DIG1 (left), QB = DIG2 (right)
 * Serial chain: GPIO0 (SER) -> U4 -> QH' -> U5 ; GPIO2 = SRCLK ; GPIO1 = RCLK.
 *
 * Although the schematic symbol is labelled DA04-11EWA (common anode), the
 * panel actually fitted on the board behaves as a common-cathode display
 * (confirmed on hardware): digit common LOW = selected, segments HIGH = lit.
 */
void seg7_init(void);

/* Two characters (e.g. "C4", "rC", "PL"). Unsupported chars are blank. */
void seg7_set_text(const char *two_chars);

/* Call every 1 ms: refreshes one of the two digits (multiplexing). */
void seg7_tick(void);

#endif /* SEG7_H */
