#ifndef RECORDER_H
#define RECORDER_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Records what the user plays on the 13 piano keys ("指弹旋律") and stores it
 * persistently in the last two 4 KB flash sectors of the 2 MB QSPI flash.
 * Each event is { time since recording start (ms), note on/off, MIDI note }.
 */
typedef enum {
    REC_IDLE = 0,
    REC_RECORDING,
    REC_PLAYING,
} rec_state_t;

/* Load a previously stored melody from flash (validates magic + CRC32). */
void recorder_init(void);

rec_state_t recorder_get_state(void);
uint16_t recorder_event_count(void);

/* Start recording; clears the RAM event buffer (flash is untouched until stop). */
void recorder_start_rec(uint32_t now_ms);

/* Append an event while recording. Returns false if the buffer is full. */
bool recorder_record(bool note_on, uint8_t midi, uint32_t now_ms);

/* Stop recording, save to flash. Returns true if saved successfully. */
bool recorder_stop_rec(uint32_t now_ms);

/* Erase the stored melody (both RAM and flash). */
void recorder_clear(void);

/* Start playing back the stored melody. Returns false if there is nothing. */
bool recorder_play_start(uint32_t now_ms);
void recorder_play_stop(void);

/*
 * Poll during playback.
 *  return  1 : one event dispatched (is_on / midi filled)
 *  return  0 : nothing due yet
 *  return -1 : playback finished (state becomes REC_IDLE)
 */
int recorder_poll_play(uint32_t now_ms, bool *is_on, uint8_t *midi);

#endif /* RECORDER_H */
