#ifndef USB_LINK_H
#define USB_LINK_H

#include <stdint.h>
#include <stdbool.h>

/*
 * USB CDC (virtual serial port) line protocol between the core board and the
 * PC host application. ASCII lines ending in '\n'.
 *
 *  Host -> Device:
 *    HELLO              ask for the device status
 *    VOL <0..8>         master volume level (also shown on the 8-LED bar)
 *    ON <midi>          turn a note on  (song streamed from the host)
 *    OFF <midi>         turn a note off
 *    ALLOFF             release every note
 *    PING
 *
 *  Device -> Host:
 *    HELLO <fw> MODE=SPK|BUZ OCT=<shift> VOL=<n> STATE=IDLE|REC|PLAY N=<events>
 *    K <idx> <on> <midi>   physical piano key event (idx 0..12)
 *    OCT <shift> <base>    octave changed (base = MIDI note of the lowest key)
 *    MODE SPK | MODE BUZ   output switch changed
 *    ST IDLE | REC | PLAY  recorder state changed
 *    P <midi> <on>         note event triggered by recorded melody playback
 *    VOL <0..8>            volume changed by core-board KEY4 (host follows)
 *    MSG <text ...>        human readable status message
 *    PONG
 */
typedef struct {
    void (*on_hello)(void);
    void (*on_volume)(int level);
    void (*on_note_on)(uint8_t midi);
    void (*on_note_off)(uint8_t midi);
    void (*on_all_off)(void);
} usb_handlers_t;

void usb_link_init(void);
void usb_link_set_handlers(const usb_handlers_t *h);

/* Call every 1 ms (or more often): drains USB RX and parses complete lines. */
void usb_link_poll(void);

bool usb_link_connected(void);

/* Formatted line output; silently dropped when no host is connected. */
void usb_link_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* USB_LINK_H */
