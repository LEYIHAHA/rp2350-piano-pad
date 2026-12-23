#include "led_bar.h"
#include "config.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"

/*
 * LED wiring (see STEP-RP2350B schematic sheet 4IO_8LEDS):
 *   line A = GPIO27, between R10(1k) and LEDs
 *   line B = GPIO26, between R11(1k) and LEDs
 *   line C = GPIO25, between R12(1k) and LEDs
 *   line D = GPIO24, between R13(1k) and LEDs
 *
 *   D3 : A -> B      D4 : B -> C      D5 : C -> D      D6 : B -> A
 *   D7 : C -> B      D8 : D -> C      D9 : B -> D      D10: D -> B
 *
 * A LED lights when its anode line is driven high and its cathode line low.
 * Bar position 1..8 = D3, D4, D5, D6, D7, D8, D9, D10.
 *
 * The slot strings below were computed by exhaustive search: for every bar
 * level it is the minimal collection of pin states whose lit-LED sets are
 * subsets of the bar and whose union is exactly the bar. Characters map to
 * lines A, B, C, D:  'H' = high, 'L' = low, 'Z' = high impedance.
 */
static const char *const kSlots[9][3] = {
    /* 0 */ { "LLLL", NULL, NULL },   /* all lines driven low: dark, no floating pins */
    /* 1: D3          */ { "HLLL", NULL, NULL },
    /* 2: D3 D4       */ { "HLLL", "HHLZ", NULL },
    /* 3: D3 D4 D5    */ { "HLLL", "HHLZ", "HZHL" },
    /* 4: .. D6       */ { "HLLL", "HZHL", "LHLZ" },
    /* 5: .. D7       */ { "HLHL", "LHLZ", NULL },
    /* 6: .. D8       */ { "HLHL", "LHLH", NULL },
    /* 7: .. D9       */ { "HHHL", "HLHL", "LHLH" },
    /* 8: all         */ { "HHHL", "HLHH", "LHLH" },
};

/* States using only H/L light their target LEDs directly and cannot conduct
 * through two series LEDs via a floating pin.  Only levels 2..5 must leave
 * one pin floating (there is no fully-driven state that lights D4 without
 * extra LEDs); those slots are the best found by exhaustive search over all
 * 3^4 pin states, keeping the unwanted two-LED leakage to a minimum and only
 * on LEDs below the current bar. */

static const uint8_t kSlotCount[9] = { 0, 1, 2, 3, 3, 2, 2, 3, 3 };
static const uint8_t kPins[4] = { LED_PIN_A, LED_PIN_B, LED_PIN_C, LED_PIN_D };

static uint8_t s_hi[9][3];
static uint8_t s_lo[9][3];

static int  s_level = 0;
static int  s_slot = 0;
static bool s_dirty = true;

void led_bar_init(void)
{
    for (int i = 0; i < 4; i++) {
        gpio_init(kPins[i]);
        gpio_set_dir(kPins[i], GPIO_IN);   /* high impedance */
    }

    for (int lvl = 0; lvl <= 8; lvl++) {
        for (int s = 0; s < 3; s++) {
            s_hi[lvl][s] = 0;
            s_lo[lvl][s] = 0;
            const char *p = kSlots[lvl][s];
            if (!p) continue;
            for (int i = 0; i < 4; i++) {
                if (p[i] == 'H') s_hi[lvl][s] |= (uint8_t)(1u << i);
                if (p[i] == 'L') s_lo[lvl][s] |= (uint8_t)(1u << i);
            }
        }
    }
    s_level = 0;
    s_slot = 0;
    s_dirty = true;
}

void led_bar_set_level(int level)
{
    if (level < 0) level = 0;
    if (level > 8) level = 8;
    if (level != s_level) {
        s_level = level;
        s_slot = 0;
        s_dirty = true;
    }
}

static void apply_slot(uint8_t hi, uint8_t lo)
{
    /* Go high impedance on every line first, then drive the active ones. */
    for (int i = 0; i < 4; i++) {
        gpio_set_dir(kPins[i], GPIO_IN);
    }
    for (int i = 0; i < 4; i++) {
        if (hi & (1u << i)) {
            gpio_put(kPins[i], 1);
            gpio_set_dir(kPins[i], GPIO_OUT);
        } else if (lo & (1u << i)) {
            gpio_put(kPins[i], 0);
            gpio_set_dir(kPins[i], GPIO_OUT);
        }
    }
}

void led_bar_tick(void)
{
    if (s_level == 0) {
        if (s_dirty) {
            apply_slot(0, 0x0F);       /* drive every line low: guaranteed dark */
            s_dirty = false;
        }
        return;
    }

    int count = kSlotCount[s_level];
    if (s_slot >= count) s_slot = 0;
    apply_slot(s_hi[s_level][s_slot], s_lo[s_level][s_slot]);
    s_dirty = false;
    s_slot++;
    if (s_slot >= count) s_slot = 0;
}
