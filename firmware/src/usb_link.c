#include "usb_link.h"

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/stdio_usb.h"

static const usb_handlers_t *s_handlers = NULL;

static char s_line[128];
static size_t s_line_len = 0;

void usb_link_init(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    s_line_len = 0;
}

void usb_link_set_handlers(const usb_handlers_t *h)
{
    s_handlers = h;
}

bool usb_link_connected(void)
{
    return stdio_usb_connected();
}

void usb_link_send(const char *fmt, ...)
{
    if (!stdio_usb_connected()) return;
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    fwrite(buf, 1, (size_t)n, stdout);
}

static int parse_int(const char *s)
{
    while (*s == ' ') s++;
    return atoi(s);
}

static void process_line(char *line)
{
    /* trim trailing \r / spaces */
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == ' ' || line[n - 1] == '\t')) {
        line[--n] = '\0';
    }
    if (n == 0 || !s_handlers) return;

    if (strcmp(line, "PING") == 0) {
        usb_link_send("PONG\n");
    } else if (strcmp(line, "HELLO") == 0) {
        if (s_handlers->on_hello) s_handlers->on_hello();
    } else if (strncmp(line, "VOL ", 4) == 0) {
        if (s_handlers->on_volume) s_handlers->on_volume(parse_int(line + 4));
    } else if (strncmp(line, "ON ", 3) == 0) {
        int m = parse_int(line + 3);
        if (m >= 0 && m <= 127 && s_handlers->on_note_on) s_handlers->on_note_on((uint8_t)m);
    } else if (strncmp(line, "OFF ", 4) == 0) {
        int m = parse_int(line + 4);
        if (m >= 0 && m <= 127 && s_handlers->on_note_off) s_handlers->on_note_off((uint8_t)m);
    } else if (strncmp(line, "ALLOFF", 6) == 0) {
        if (s_handlers->on_all_off) s_handlers->on_all_off();
    }
}

void usb_link_poll(void)
{
    for (int budget = 0; budget < 256; budget++) {
        int c = getchar_timeout_us(0);
        if (c == PICO_ERROR_TIMEOUT || c < 0) break;

        if (c == '\n' || c == '\r') {
            if (s_line_len > 0) {
                s_line[s_line_len] = '\0';
                process_line(s_line);
                s_line_len = 0;
            }
        } else if (s_line_len < sizeof(s_line) - 1) {
            s_line[s_line_len++] = (char)c;
        }
    }
}
