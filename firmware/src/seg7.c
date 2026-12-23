#include "seg7.h"
#include "config.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"

/* active-high segment masks: bit0=a ... bit6=g, bit7=dp */
static uint8_t font_lookup(char c)
{
    switch (c) {
    case '0': return 0x3F;
    case '1': return 0x06;
    case '2': return 0x5B;
    case '3': return 0x4F;
    case '4': return 0x66;
    case '5': return 0x6D;
    case '6': return 0x7D;
    case '7': return 0x07;
    case '8': return 0x7F;
    case '9': return 0x6F;
    case 'A': return 0x77;
    case 'b': return 0x7C;
    case 'C': return 0x39;
    case 'd': return 0x5E;
    case 'E': return 0x79;
    case 'F': return 0x71;
    case 'H': return 0x76;
    case 'L': return 0x38;
    case 'o': return 0x5C;
    case 'P': return 0x73;
    case 'r': return 0x50;
    case 'U': return 0x3E;
    case '-': return 0x40;
    default:  return 0x00;   /* blank / space */
    }
}

static char    s_text[2] = { ' ', ' ' };
static uint8_t s_digit = 0;

void seg7_init(void)
{
    gpio_init(SEG_SER_PIN);
    gpio_set_dir(SEG_SER_PIN, GPIO_OUT);
    gpio_put(SEG_SER_PIN, 0);

    gpio_init(SEG_SCK_PIN);
    gpio_set_dir(SEG_SCK_PIN, GPIO_OUT);
    gpio_put(SEG_SCK_PIN, 0);

    gpio_init(SEG_RCK_PIN);
    gpio_set_dir(SEG_RCK_PIN, GPIO_OUT);
    gpio_put(SEG_RCK_PIN, 0);

    s_text[0] = ' ';
    s_text[1] = ' ';
    s_digit = 0;
    seg7_set_text("  ");
}

void seg7_set_text(const char *two_chars)
{
    if (!two_chars) return;
    s_text[0] = two_chars[0] ? two_chars[0] : ' ';
    s_text[1] = (two_chars[0] && two_chars[1]) ? two_chars[1] : ' ';
}

static void shift16(uint8_t digit_byte, uint8_t seg_byte)
{
    uint16_t v = (uint16_t)(((uint16_t)digit_byte << 8) | seg_byte);
    for (int i = 15; i >= 0; i--) {
        gpio_put(SEG_SER_PIN, (v >> i) & 1u);
        sleep_us(1);
        gpio_put(SEG_SCK_PIN, 1);
        sleep_us(1);
        gpio_put(SEG_SCK_PIN, 0);
    }
    gpio_put(SEG_RCK_PIN, 1);
    sleep_us(1);
    gpio_put(SEG_RCK_PIN, 0);
}

void seg7_tick(void)
{
    uint8_t idx = s_digit & 1u;
    s_digit ^= 1u;

    /* The display fitted on the STEP-RP2350B behaves as a common-cathode
     * panel (verified on hardware: driving it with the common-anode polarity
     * showed the bitwise-complement glyphs and lit the decimal points):
     *   digit common (U5) LOW = selected, segment anodes (U4) HIGH = lit.
     * DIG1 (U5.QA) is the left digit, DIG2 (U5.QB) is the right digit. */
    uint8_t dig_byte = (uint8_t)(~(1u << idx));   /* active low digit select */
    uint8_t seg_byte = font_lookup(s_text[idx]);  /* active high segments    */
    shift16(dig_byte, seg_byte);
}
