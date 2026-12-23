#include "buttons_adc.h"
#include "config.h"
#include "pico/stdlib.h"
#include "hardware/adc.h"

/*
 * Thresholds are ratiometric against the idle (no button pressed) reading of
 * the ladder, so they follow the actual 3V3 / ADC reference / resistor spread
 * of the board instead of relying on absolute ADC counts.  Nominal ratios
 * (computed from the STEP-RP2350B schematic, idle = 4071 counts):
 *
 *   KEY1  2022 / 4071 = 0.497       KEY2  3044 / 4071 = 0.748
 *   KEY3  3556 / 4071 = 0.874       KEY4  3813 / 4071 = 0.937
 *
 * Decision limits are the mid-points between adjacent keys, giving each key
 * a much wider margin (about 250..370 counts) than the old fixed windows.
 * A press must be followed by a release before another press is reported,
 * so ADC noise or a slow release can never turn one press into two events.
 */
#define RATIO_K1_K2   0.622f    /* mid point of KEY1 / KEY2 */
#define RATIO_K2_K3   0.811f    /* mid point of KEY2 / KEY3 */
#define RATIO_K3_K4   0.905f    /* mid point of KEY3 / KEY4 */
#define RATIO_IDLE    0.968f    /* above this: released (or SW1..SW4) */
#define RATIO_MIN     0.250f    /* below this: invalid / noise */

static uint16_t s_last_raw = 0;
static uint16_t s_idle_raw = 4071;
static adc_btn_t s_candidate = ADCBTN_NONE;
static adc_btn_t s_stable = ADCBTN_NONE;
static uint8_t   s_same_count = 0;
static adc_btn_t s_press_event = ADCBTN_NONE;
static bool      s_armed = true;      /* needs a release before the next press */

static adc_btn_t decode(uint16_t v)
{
    float r = (float)v / (float)s_idle_raw;

    if (r >= RATIO_IDLE) return ADCBTN_NONE;   /* idle or SW1..SW4 */
    if (r >= RATIO_K3_K4) return ADCBTN_KEY4;
    if (r >= RATIO_K2_K3) return ADCBTN_KEY3;
    if (r >= RATIO_K1_K2) return ADCBTN_KEY2;
    if (r >= RATIO_MIN)   return ADCBTN_KEY1;
    return ADCBTN_NONE;
}

void buttons_adc_init(void)
{
    adc_init();
    adc_gpio_init(BTN_ADC_PIN);
    adc_select_input(BTN_ADC_CHANNEL);

    /* Calibrate the idle level: sample a few times and keep the maximum
     * (a pressed button only ever pulls the node lower). */
    uint16_t vmax = 0;
    for (int i = 0; i < 32; i++) {
        uint16_t v = adc_read();
        if (v > vmax) vmax = v;
        sleep_us(50);
    }
    if (vmax >= 3600 && vmax <= 4200) {
        s_idle_raw = vmax;
    } else {
        s_idle_raw = 4071;
    }

    s_last_raw = s_idle_raw;
    s_candidate = ADCBTN_NONE;
    s_stable = ADCBTN_NONE;
    s_same_count = 0;
    s_press_event = ADCBTN_NONE;
    s_armed = true;
}

void buttons_adc_tick(void)
{
    adc_select_input(BTN_ADC_CHANNEL);
    uint16_t raw = adc_read();
    s_last_raw = raw;
    adc_btn_t code = decode(raw);

    if (code == s_candidate) {
        if (s_same_count < 255) s_same_count++;
    } else {
        s_candidate = code;
        s_same_count = 1;
    }

    /* Require 3 equal samples (15 ms) before accepting a change. */
    if (s_same_count >= 3 && code != s_stable) {
        s_stable = code;
        if (code == ADCBTN_NONE) {
            s_armed = true;                 /* released: ready for the next press */
        } else if (s_armed) {
            s_press_event = code;
            s_armed = false;                /* one event per press, must release */
        }
    }
}

adc_btn_t buttons_adc_take_press(void)
{
    adc_btn_t b = s_press_event;
    s_press_event = ADCBTN_NONE;
    return b;
}

uint16_t buttons_adc_last_raw(void)
{
    return s_last_raw;
}
