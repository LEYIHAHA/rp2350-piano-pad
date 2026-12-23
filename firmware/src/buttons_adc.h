#ifndef BUTTONS_ADC_H
#define BUTTONS_ADC_H

#include <stdint.h>

/*
 * The core board has 8 user buttons (SW1..SW4 + KEY1..KEY4) wired as a resistor
 * ladder to ADC7 (GPIO47, net "Detect_Input"/Vout). Unpressed the node is at
 * ~3.28 V (ADC ~4071). Pressing a button pulls one tap of the ladder down.
 *
 * Only KEY1..KEY4 give voltages that are far enough from the idle level to be
 * decoded reliably (computed from the schematic):
 *   KEY1 ~ 1.63 V (ADC ~2022)      KEY2 ~ 2.45 V (ADC ~3044)
 *   KEY3 ~ 2.87 V (ADC ~3556)      KEY4 ~ 3.07 V (ADC ~3813)
 *   SW1..SW4 give 3942..4059, practically indistinguishable from idle 4071.
 *
 * Decoding is ratiometric: buttons_adc_init() measures the idle ADC level
 * once at start-up and all thresholds are fractions of that value, so board
 * to board spread of 3V3 / ADC reference / resistor tolerances cannot push
 * KEY3 into KEY2's range (which made KEY3 start playback instead of clear).
 *
 *   KEY1 = record  (start / stop & save)
 *   KEY2 = play    (play / stop the recorded melody)
 *   KEY3 = clear   (erase the recorded melody)
 */
typedef enum {
    ADCBTN_NONE = 0,
    ADCBTN_KEY1,
    ADCBTN_KEY2,
    ADCBTN_KEY3,
    ADCBTN_KEY4,
} adc_btn_t;

void buttons_adc_init(void);

/* Call every 5 ms. */
void buttons_adc_tick(void);

/* Returns the button that was newly pressed since last call (NONE if none). */
adc_btn_t buttons_adc_take_press(void);

/* Last raw ADC value (for debugging). */
uint16_t buttons_adc_last_raw(void);

#endif /* BUTTONS_ADC_H */
