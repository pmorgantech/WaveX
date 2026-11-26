/**
 * @file midi_task.h
 * @brief DIN MIDI I/O task (roadmap Phase 2.P.5)
 *
 * Reads the 31250-baud serial MIDI stream on UART2 (pins/baud in
 * pin_config.h), parses it with the shared WaveX::Midi::StreamParser, and
 * forwards note on/off, CC, channel pressure and Program Change events to the Daisy backend over
 * the inter-MCU link (MSG_NOTE_ON/MSG_NOTE_OFF). Serializes queued clock/transport output from
 * midi_out.h through its own UART TX ring.
 *
 * Compiled out entirely when WAVEX_ESP_DIN_MIDI_ENABLED is 0 - the init
 * function then exists as a no-op returning ESP_OK.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Install the MIDI UART driver and start its sole reader/writer task.
 *
 * Requires inter_mcu_init()/inter_mcu_start() to have run - forwarded
 * events are dropped (and counted, see midi_forward_dropped()) until the
 * link is up.
 *
 * @return ESP_OK on success (also when the feature is compiled out)
 */
esp_err_t midi_task_start(void);

/**
 * @brief Stop the reader task and remove the UART driver.
 *
 * @return ESP_OK on success
 */
esp_err_t midi_task_stop(void);

/*
 * There is no receive-channel filter on this side. Incoming notes are
 * forwarded with their MIDI channel unchanged; the backend routes each to
 * every Track whose `midi_in` matches (track-and-patch-model.md §2.2), which
 * is what makes layering and Omni work per Track rather than globally.
 */

#ifdef __cplusplus
}

#include "note_source.h"
#include "spi_protocol/protocol.h"

#include "midi/midi_stream_parser.hpp"
#include <cstdint>

/**
 * @brief Forward a parsed MIDI event to the Daisy over the inter-MCU link.
 *
 * Shared by the DIN reader here and the USB MIDI reader
 * (usb_midi_task.cpp) so both transports get identical note, expression and Program Change
 * handling. Thread-safe (the underlying link send path is mutex-protected).
 */
void midi_forward_event(const WaveX::Midi::Event& ev,
                        WaveX::Comm::NoteSource source = WaveX::Comm::NoteSource::Midi);

/**
 * @brief Forward a MIDI clock/transport event; a refused send is counted.
 */
void midi_forward_clock(const WaveX::Protocol::MidiClockEventMessage& message);

/**
 * @brief Events and clock messages from any MIDI input the link refused
 *        since boot.
 */
uint32_t midi_forward_dropped();
#endif
