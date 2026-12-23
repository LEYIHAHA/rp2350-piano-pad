#include "piano_keys.h"
#include "config.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"

static uint8_t  s_hist[KEY_TOTAL_COUNT];   /* 8-bit shift register of raw samples */
static uint8_t  s_stable[KEY_TOTAL_COUNT]; /* debounced state, 1 = pressed */
static uint32_t s_pressed_events;
static uint32_t s_released_events;

static int8_t s_pin_of(int idx)
{
    if (idx < PIANO_KEY_COUNT) return (int8_t)(KEY_FIRST_PIN + idx);
    if (idx == PIANO_KEY_COUNT) return (int8_t)KEY_OCT_DOWN_PIN;
    return (int8_t)KEY_OCT_UP_PIN;
}

void keys_init(void)
{
    for (int i = 0; i < KEY_TOTAL_COUNT; i++) {
        int pin = s_pin_of(i);
        gpio_init(pin);
        gpio_set_dir(pin, GPIO_IN);
        gpio_pull_up(pin);          /* the board already has 4.7k pull-ups */
        s_hist[i] = 0;
        s_stable[i] = 0;
    }
    s_pressed_events = 0;
    s_released_events = 0;
}

void keys_tick(void)
{
    for (int i = 0; i < KEY_TOTAL_COUNT; i++) {
        /* pressed = low */
        uint8_t raw = gpio_get(s_pin_of(i)) ? 0u : 1u;
        s_hist[i] = (uint8_t)((s_hist[i] << 1) | raw);

        if (s_hist[i] == 0xFFu && !s_stable[i]) {
            s_stable[i] = 1;
            s_pressed_events |= (1u << i);
        } else if (s_hist[i] == 0x00u && s_stable[i]) {
            s_stable[i] = 0;
            s_released_events |= (1u << i);
        }
    }
}

bool keys_is_down(int idx)
{
    if (idx < 0 || idx >= KEY_TOTAL_COUNT) return false;
    return s_stable[idx] != 0;
}

uint32_t keys_take_pressed(void)
{
    uint32_t m = s_pressed_events;
    s_pressed_events = 0;
    return m;
}

uint32_t keys_take_released(void)
{
    uint32_t m = s_released_events;
    s_released_events = 0;
    return m;
}
