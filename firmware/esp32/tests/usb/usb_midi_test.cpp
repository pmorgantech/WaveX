#include <gtest/gtest.h>

#include "comm/note_delivery.h"
#include "display_settings_store.h"
#include "esp_timer.h"
#include "midi_out.h"
#include "midi_settings_store.h"
#include "midi_task.h"
#include "nvs.h"
#include "usb_midi_host.h"
#include "usb_midi_port_internal.h"
#include "usb_midi_task.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

using namespace wavex_midi;
namespace {
std::vector<uint8_t> Descriptor(bool output = true) {
    std::vector<uint8_t> d = {9,
                              2,
                              0,
                              0,
                              2,
                              1,
                              0,
                              0x80,
                              50,
                              9,
                              4,
                              0,
                              0,
                              0,
                              1,
                              1,
                              0,
                              0,  // Audio control, not a MIDI
                                  // endpoint
                              9,
                              4,
                              3,
                              0,
                              2,
                              1,
                              3,
                              0,
                              0,
                              7,
                              0x24,
                              1,
                              0,
                              1,
                              7,
                              0,
                              9,
                              5,
                              0x81,
                              2,
                              64,
                              0,
                              0,
                              0,
                              0};
    if (output)
        d.insert(d.end(), {9, 5, 2, 2, 64, 0, 0, 0, 0});
    d[2] = static_cast<uint8_t>(d.size());
    return d;
}
std::vector<uint8_t> descriptor;
usb_host_client_config_t client_config;
std::vector<usb_host_client_event_msg_t> events;
std::vector<usb_transfer_t*> allocated, pending;
std::vector<uint8_t> notes_on, notes_off;
WaveX::Comm::NoteDelivery delivery;
std::vector<WaveX::Midi::Event> expression;
std::vector<WaveX::Protocol::MidiClockEventMessage> clocks;
int64_t fake_now_us = 1000;  // esp_timer_get_time; stamps USB transfer completion
int releases, closes, submits, frees, installs, uninstalls, device_starts, host_starts;
int fail_alloc, alloc_calls;
bool reject_on, reject_off, output_ready, tx_queued, tx_success, fail_claim, fail_submit;
bool fail_close;
esp_err_t nvs_result, commit_result;
int stored, staged;
int display_stored = -1, display_staged = -1;
bool staged_display = false;

void CompleteTransfer(usb_transfer_t* t,
                      usb_transfer_status_t status,
                      std::initializer_list<uint8_t> data = {}) {
    ASSERT_NE(std::find(pending.begin(), pending.end(), t), pending.end());
    pending.erase(std::remove(pending.begin(), pending.end(), t), pending.end());
    t->status = status;
    t->actual_num_bytes = static_cast<int>(data.size());
    std::copy(data.begin(), data.end(), t->data_buffer);
    t->callback(t);
}
class UsbMidi : public testing::Test {
   protected:
    Host host;
    void SetUp() override {
        descriptor = Descriptor();
        events.clear();
        pending.clear();
        allocated.clear();
        delivery = {};
        notes_on.clear();
        notes_off.clear();
        expression.clear();
        clocks.clear();
        fake_now_us = 1000;
        releases = closes = submits = frees = installs = uninstalls = 0;
        device_starts = host_starts = alloc_calls = 0;
        fail_alloc = -1;
        reject_on = reject_off = output_ready = tx_queued = tx_success = fail_claim = fail_submit =
            false;
        fail_close = false;
        nvs_result = commit_result = ESP_OK;
        stored = staged = -1;
        ASSERT_EQ(StartUsbPort(), ESP_OK);
    }
    void TearDown() override {
        // Test-owned replacement for the reboot boundary, never production teardown.
        for (auto* t: allocated) {
            delete[] t->data_buffer;
            delete t;
        }
        allocated.clear();
    }
    void Attach() {
        usb_host_client_event_msg_t event{};
        event.event = USB_HOST_CLIENT_EVENT_NEW_DEV;
        event.new_dev.address = 1;
        events.push_back(event);
        host.Service();
    }
    void Disconnect() {
        usb_host_client_event_msg_t event{};
        event.event = USB_HOST_CLIENT_EVENT_DEV_GONE;
        event.dev_gone.dev_hdl = this;
        events.push_back(event);
        host.Service();
    }
};
}  // namespace
const char* esp_err_to_name(esp_err_t) {
    return "injected";
}
int64_t esp_timer_get_time() {
    return fake_now_us;
}
esp_err_t usb_host_install(const usb_host_config_t* c) {
    EXPECT_TRUE(c->root_port_unpowered);
    ++installs;
    return ESP_OK;
}
esp_err_t usb_host_uninstall() {
    ++uninstalls;
    return ESP_OK;
}
esp_err_t usb_host_client_register(const usb_host_client_config_t* c,
                                   usb_host_client_handle_t* out) {
    client_config = *c;
    *out = &client_config;
    return ESP_OK;
}
esp_err_t usb_host_client_deregister(usb_host_client_handle_t) {
    return ESP_OK;
}
esp_err_t usb_host_transfer_alloc(size_t n, int, usb_transfer_t** out) {
    if (alloc_calls++ == fail_alloc)
        return ESP_ERR_NO_MEM;
    auto* t = new usb_transfer_t{};
    t->data_buffer = new uint8_t[n]{};
    t->data_buffer_size = n;
    allocated.push_back(t);
    *out = t;
    return ESP_OK;
}
esp_err_t usb_host_transfer_free(usb_transfer_t* t) {
    if (!t)
        return ESP_OK;
    EXPECT_EQ(std::find(pending.begin(), pending.end(), t), pending.end());
    allocated.erase(std::remove(allocated.begin(), allocated.end(), t), allocated.end());
    delete[] t->data_buffer;
    delete t;
    ++frees;
    return ESP_OK;
}
esp_err_t usb_host_transfer_submit(usb_transfer_t* t) {
    if (fail_submit)
        return ESP_FAIL;
    EXPECT_EQ(std::find(pending.begin(), pending.end(), t), pending.end());
    EXPECT_LE(static_cast<size_t>(t->num_bytes), t->data_buffer_size);
    pending.push_back(t);
    ++submits;
    return ESP_OK;
}
esp_err_t usb_host_lib_set_root_port_power(bool) {
    return ESP_OK;
}
esp_err_t usb_host_device_free_all() {
    return ESP_OK;
}
esp_err_t usb_host_lib_handle_events(uint32_t, uint32_t* flags) {
    *flags = 0;
    return ESP_OK;
}
esp_err_t usb_host_client_handle_events(usb_host_client_handle_t, uint32_t) {
    for (auto e: events) {
        // The fake device is the current fixture; use it for both event and open.
        if (e.event == USB_HOST_CLIENT_EVENT_DEV_GONE)
            e.dev_gone.dev_hdl = &client_config;
        client_config.async.client_event_callback(&e, client_config.async.callback_arg);
    }
    events.clear();
    return ESP_OK;
}
esp_err_t usb_host_device_open(usb_host_client_handle_t, uint8_t, usb_device_handle_t* out) {
    *out = &client_config;
    return ESP_OK;
}
esp_err_t usb_host_device_close(usb_host_client_handle_t, usb_device_handle_t) {
    EXPECT_TRUE(pending.empty());
    ++closes;
    return fail_close ? ESP_FAIL : ESP_OK;
}
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t,
                                                const usb_config_desc_t** out) {
    *out = reinterpret_cast<const usb_config_desc_t*>(descriptor.data());
    return ESP_OK;
}
esp_err_t usb_host_interface_claim(usb_host_client_handle_t,
                                   usb_device_handle_t,
                                   uint8_t n,
                                   uint8_t alt) {
    EXPECT_EQ(n, 3);
    EXPECT_EQ(alt, 0);
    return fail_claim ? ESP_FAIL : ESP_OK;
}
esp_err_t usb_host_interface_release(usb_host_client_handle_t, usb_device_handle_t, uint8_t) {
    EXPECT_TRUE(pending.empty());
    ++releases;
    return ESP_OK;
}
esp_err_t usb_host_endpoint_halt(usb_device_handle_t, uint8_t) {
    return ESP_OK;
}
esp_err_t usb_host_endpoint_flush(usb_device_handle_t, uint8_t) {
    // Deliberately asynchronous: tests decide when cancellation retires DMA.
    return ESP_OK;
}
bool SendNote(uint8_t type, const WaveX::Protocol::NoteMessage& m) {
    if (type == WaveX::Protocol::MSG_NOTE_ON) {
        if (reject_on)
            return false;
        notes_on.push_back(m.note);
    } else {
        if (reject_off)
            return false;
        notes_off.push_back(m.note);
    }
    return true;
}
void inter_mcu_retire_notes(WaveX::Comm::NoteSource source) {
    delivery.Retire(source);
    delivery.Service(SendNote);
}
esp_err_t inter_mcu_send_midi_clock(const WaveX::Protocol::MidiClockEventMessage& e) {
    clocks.push_back(e);
    return ESP_OK;
}
void midi_forward_event(const WaveX::Midi::Event& e, WaveX::Comm::NoteSource source) {
    using namespace WaveX;
    if (e.type == Midi::EventType::NoteOn || e.type == Midi::EventType::NoteOff) {
        Protocol::NoteMessage m;
        m.note = e.data1;
        m.velocity = e.data2;
        m.channel = e.channel;
        m.reserved = 0;
        delivery.Send(
            e.type == Midi::EventType::NoteOn ? Protocol::MSG_NOTE_ON : Protocol::MSG_NOTE_OFF,
            m,
            SendNote,
            source);
    } else
        expression.push_back(e);
}

namespace wavex_midi {
void Ready(Port, bool value) {
    output_ready = value;
}
bool Take(Port, WaveX::Midi::ClockPacket& p) {
    if (!tx_queued || !output_ready)
        return false;
    tx_queued = false;
    p.bytes[0] = 0xf8;
    p.size = 1;
    return true;
}
void Complete(Port, bool value) {
    tx_success = value;
}
esp_err_t StartUsbHost() {
    ++host_starts;
    return ESP_OK;
}
}  // namespace wavex_midi
extern "C" esp_err_t usb_midi_task_start() {
    ++device_starts;
    return ESP_OK;
}
esp_err_t nvs_flash_init() {
    return nvs_result;
}
esp_err_t nvs_open(const char*, int, nvs_handle_t* h) {
    *h = 1;
    return nvs_result;
}
esp_err_t nvs_get_u8(nvs_handle_t, const char*, uint8_t* value) {
    if (stored < 0)
        return ESP_ERR_NVS_NOT_FOUND;
    *value = static_cast<uint8_t>(stored);
    return ESP_OK;
}
esp_err_t nvs_set_u8(nvs_handle_t, const char*, uint8_t value) {
    staged_display = false;
    staged = value;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) {
    if (commit_result == ESP_OK) {
        if (staged_display)
            display_stored = display_staged;
        else
            stored = staged;
    }
    return commit_result;
}
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_get_u16(nvs_handle_t, const char*, uint16_t* value) {
    if (display_stored < 0)
        return ESP_ERR_NVS_NOT_FOUND;
    *value = static_cast<uint16_t>(display_stored);
    return ESP_OK;
}
esp_err_t nvs_set_u16(nvs_handle_t, const char*, uint16_t value) {
    staged_display = true;
    display_staged = value;
    return ESP_OK;
}

TEST(DisplaySettings, SaveAndReloadBrightness) {
    display_stored = -1;
    nvs_result = commit_result = ESP_OK;
    stored = staged = -1;
    wavex_display::LoadSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 100);
    ASSERT_TRUE(wavex_display::SaveBrightness(42));
    EXPECT_TRUE(wavex_display::ReadSettings().saving);
    EXPECT_FALSE(wavex_display::SaveBrightness(55));
    wavex_display::ServiceSettings();
    EXPECT_EQ(display_stored, (5 << 8) | 42);
    EXPECT_EQ(stored, -1);
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 42);
    stored = 42;
    wavex_display::LoadSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 42);
}
TEST(DisplaySettings, InvalidValueAndFailedCommitRetainConfirmedBrightness) {
    display_stored = -1;
    nvs_result = commit_result = ESP_OK;
    stored = 255;
    wavex_display::LoadSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 100);
    EXPECT_EQ(wavex_display::ReadSettings().error, ESP_ERR_INVALID_RESPONSE);
    stored = 40;
    wavex_display::LoadSettings();
    commit_result = ESP_FAIL;
    ASSERT_TRUE(wavex_display::SaveBrightness(70));
    wavex_display::ServiceSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 40);
    EXPECT_EQ(wavex_display::ReadSettings().error, ESP_FAIL);
    EXPECT_EQ(stored, 40);
    commit_result = ESP_OK;
}

TEST_F(UsbMidi, SelectsStreamingInterfaceAndRejectsAllTruncations) {
    UsbMidiInterface result;
    ASSERT_TRUE(FindUsbMidiInterface(descriptor.data(), descriptor.size(), result));
    EXPECT_EQ(result.number, 3);
    EXPECT_EQ(result.in, 0x81);
    EXPECT_EQ(result.out, 2);
    for (size_t n = 0; n < descriptor.size(); ++n) {
        auto exact = std::make_unique<uint8_t[]>(n);
        std::copy_n(descriptor.data(), n, exact.get());
        EXPECT_FALSE(FindUsbMidiInterface(exact.get(), n, result)) << n;
    }
    descriptor[18] = 0;
    EXPECT_FALSE(FindUsbMidiInterface(descriptor.data(), descriptor.size(), result));
}
TEST_F(UsbMidi, RejectsUmpAndDoesNotBorrowAnotherInterfacesEndpoints) {
    UsbMidiInterface result;
    descriptor[31] = 2;
    EXPECT_FALSE(FindUsbMidiInterface(descriptor.data(), descriptor.size(), result));
    descriptor = Descriptor();
    descriptor[34] = 1;
    EXPECT_FALSE(FindUsbMidiInterface(descriptor.data(), descriptor.size(), result));
    descriptor = Descriptor();
    descriptor[23] = 0xff;
    EXPECT_FALSE(FindUsbMidiInterface(descriptor.data(), descriptor.size(), result));
    descriptor = Descriptor(false);
    descriptor.insert(descriptor.end(), {9, 4, 4, 0, 1, 0xff, 0, 0, 0, 7, 5, 2, 2, 64, 0, 0});
    descriptor[2] = static_cast<uint8_t>(descriptor.size());
    ASSERT_TRUE(FindUsbMidiInterface(descriptor.data(), descriptor.size(), result));
    EXPECT_EQ(result.out, 0);  // Vendor interface's OUT is not ours.
}
TEST_F(UsbMidi, MalformedPacketCannotBecomeAnUnrelatedNote) {
    const uint8_t invalid[][4] = {{0, 0x90, 60, 100},
                                  {9, 0xb0, 60, 100},
                                  {9, 0x90, 0xff, 100},
                                  {2, 0xf2, 1, 0},
                                  {3, 0xf2, 0xff, 0},
                                  {5, 0x90, 0, 0},
                                  {6, 0, 0, 0},
                                  {4, 0x90, 1, 2}};
    for (const auto& packet: invalid)
        EXPECT_EQ(UsbMidiPacketSize(packet), 0);
    const uint8_t sysex[] = {7, 0xf0, 1, 0xf7};
    EXPECT_EQ(UsbMidiPacketSize(sysex), 3);
}
TEST_F(UsbMidi, FailedResubmitClosesSessionAndClearsOutputReadiness) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_COMPLETED, {9, 0x90, 60, 100});
    fail_submit = true;
    host.Service();
    host.Service();
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Error);
    EXPECT_FALSE(output_ready);
    EXPECT_EQ(closes, 1);
    EXPECT_EQ(notes_off, std::vector<uint8_t>{60});
}
TEST_F(UsbMidi, InputOnlyDeviceWorksAndPacketsKeepCableAndLengths) {
    descriptor = Descriptor(false);
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    ASSERT_EQ(pending.size(), 1u);
    EXPECT_FALSE(output_ready);
    CompleteTransfer(allocated[0],
                     USB_TRANSFER_STATUS_COMPLETED,
                     {0x09, 0x90, 60,   100,  0x19, 0x90, 61,   100,  0x0c, 0xc2,
                      11,   127,  0x0f, 0xf8, 0,    0,    0x09, 0x90, 60,   0});
    host.Service();
    EXPECT_EQ(notes_on, std::vector<uint8_t>{60});
    EXPECT_EQ(notes_off, std::vector<uint8_t>{60});
    ASSERT_EQ(expression.size(), 1u);
    EXPECT_EQ(expression[0].channel, 2);
    EXPECT_EQ(expression[0].data1, 11);
    EXPECT_EQ(clocks.size(), 1u);
}
TEST_F(UsbMidi, ZeroPaddingPacketsDoNotResetTheClockFollower) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_COMPLETED, {0x0f, 0xf8, 0, 0, 0, 0, 0, 0});
    host.Service();
    fake_now_us = 21000;
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_COMPLETED, {0, 0, 0, 0, 0x0f, 0xf8, 0, 0});
    host.Service();
    ASSERT_EQ(clocks.size(), 2u);
    EXPECT_EQ(clocks[1].esp_delta_us, 20000u);
}
TEST_F(UsbMidi, UnpluggedTransferIsADisconnectNotAFault) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_NO_DEVICE);
    host.Service();
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Waiting);
    EXPECT_FALSE(output_ready);
    EXPECT_EQ(closes, 1);
    Attach();
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Connected);
}
TEST_F(UsbMidi, FailedDeviceCloseReportsErrorAndKeepsRetrying) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    fail_close = true;
    Disconnect();
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_CANCELED);
    host.Service();
    EXPECT_EQ(closes, 1);
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Error);
    host.Service();
    EXPECT_EQ(closes, 2);
    fail_close = false;
    host.Service();
    EXPECT_EQ(closes, 3);
    Attach();
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Connected);
}
TEST_F(UsbMidi, DisconnectWaitsForDmaAndReleasesHeldNotesBeforeReconnect) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    CompleteTransfer(
        allocated[0], USB_TRANSFER_STATUS_COMPLETED, {9, 0x90, 60, 100, 9, 0x90, 61, 100});
    host.Service();
    tx_queued = true;
    host.Service();
    ASSERT_EQ(pending.size(), 2u);
    reject_off = true;
    Disconnect();
    EXPECT_EQ(releases, 0);
    EXPECT_EQ(closes, 0);
    EXPECT_FALSE(output_ready);
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_CANCELED);
    host.Service();
    EXPECT_EQ(closes, 0);
    CompleteTransfer(allocated[1], USB_TRANSFER_STATUS_CANCELED);
    host.Service();
    EXPECT_EQ(closes, 1);  // retry owner outlives the retired USB session
    reject_off = false;
    delivery.Service(SendNote);
    delivery.Service(SendNote);
    host.Service();
    std::sort(notes_off.begin(), notes_off.end());
    EXPECT_EQ(notes_off, (std::vector<uint8_t>{60, 61}));
    EXPECT_EQ(releases, 1);
    EXPECT_EQ(closes, 1);
    Attach();
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Connected);
    EXPECT_EQ(allocated.size(), 2u);
    EXPECT_EQ(pending.size(), 1u);
}
TEST_F(UsbMidi, RejectedPressHasNoDisconnectReleaseAndMalformedTransferIsDropped) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    reject_on = true;
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_COMPLETED, {9, 0x90, 60, 100});
    host.Service();
    CompleteTransfer(allocated[0], USB_TRANSFER_STATUS_COMPLETED, {9, 0x90, 61});
    host.Service();
    EXPECT_EQ(ReadUsbPort().connection, UsbConnection::Error);
    host.Service();
    EXPECT_TRUE(notes_off.empty());
    EXPECT_TRUE(notes_on.empty());
    EXPECT_EQ(closes, 1);
}
TEST_F(UsbMidi, ClaimAndAllocationFailuresCleanUpWithoutTransfers) {
    fail_alloc = 1;
    EXPECT_EQ(host.Init(), ESP_ERR_NO_MEM);
    EXPECT_EQ(frees, 1);
    EXPECT_EQ(uninstalls, 1);
    EXPECT_TRUE(pending.empty());
    Host another;
    fail_alloc = -1;
    ASSERT_EQ(another.Init(), ESP_OK);
    fail_claim = true;
    usb_host_client_event_msg_t event{};
    event.event = USB_HOST_CLIENT_EVENT_NEW_DEV;
    event.new_dev.address = 1;
    events.push_back(event);
    another.Service();
    another.Service();
    EXPECT_EQ(closes, 1);
    EXPECT_EQ(releases, 0);
}
TEST_F(UsbMidi, ClockOutputCompletesOnlyAfterUsbTransfer) {
    ASSERT_EQ(host.Init(), ESP_OK);
    Attach();
    tx_queued = true;
    host.Service();
    ASSERT_EQ(pending.size(), 2u);
    EXPECT_FALSE(tx_success);
    EXPECT_EQ(allocated[1]->data_buffer[0], 15);
    EXPECT_EQ(allocated[1]->data_buffer[1], 0xf8);
    CompleteTransfer(allocated[1], USB_TRANSFER_STATUS_COMPLETED, {15, 0xf8, 0, 0});
    EXPECT_TRUE(tx_success);
}
TEST_F(UsbMidi, SavedModeAppliesOnlyAtRestartAndFailedCommitPreservesSelection) {
    EXPECT_EQ(device_starts, 1);
    EXPECT_EQ(host_starts, 0);
    ASSERT_TRUE(SaveUsbMode(UsbMode::Host));
    EXPECT_FALSE(SaveUsbMode(UsbMode::Device));
    EXPECT_TRUE(ReadUsbPort().saving);
    EXPECT_EQ(stored, -1);
    ServiceUsbSettings();
    EXPECT_EQ(stored, 1);
    EXPECT_EQ(ReadUsbPort().saved, UsbMode::Host);
    EXPECT_EQ(ReadUsbPort().active, UsbMode::Device);
    EXPECT_EQ(host_starts, 0);
    ASSERT_EQ(StartUsbPort(), ESP_OK);
    EXPECT_EQ(host_starts, 1);
    ASSERT_TRUE(SaveUsbMode(UsbMode::Device));
    commit_result = ESP_FAIL;
    ServiceUsbSettings();
    EXPECT_EQ(ReadUsbPort().saved, UsbMode::Host);
    EXPECT_EQ(ReadUsbPort().save_result, ESP_FAIL);
    EXPECT_FALSE(ReadUsbPort().saving);
    commit_result = ESP_OK;
    ASSERT_TRUE(SaveUsbMode(UsbMode::Device));
    ServiceUsbSettings();
    EXPECT_EQ(ReadUsbPort().saved, UsbMode::Device);
}
TEST_F(UsbMidi, InvalidOrUnreadableStoredModeFallsBackWithoutErasingNvs) {
    stored = 7;
    ASSERT_EQ(StartUsbPort(), ESP_OK);
    EXPECT_EQ(ReadUsbPort().active, UsbMode::Device);
    EXPECT_EQ(ReadUsbPort().save_result, ESP_ERR_INVALID_RESPONSE);
    EXPECT_EQ(stored, 7);
    nvs_result = ESP_FAIL;
    ASSERT_EQ(StartUsbPort(), ESP_OK);
    EXPECT_EQ(ReadUsbPort().save_result, ESP_FAIL);
    EXPECT_EQ(stored, 7);
    EXPECT_FALSE(SaveUsbMode(static_cast<UsbMode>(7)));
}

namespace {
uint8_t applied_clock_ports = 3;
}
namespace wavex_midi {
void SetClockPorts(uint8_t ports) {
    applied_clock_ports = ports;
}
}  // namespace wavex_midi
TEST(ClockSettings, SaveAppliesOnlyAfterCommitAndBadRecordsFallBack) {
    nvs_result = commit_result = ESP_OK;
    stored = -1;
    LoadClockRoute();
    EXPECT_EQ(ReadClockRoute().active, 3);
    EXPECT_EQ(applied_clock_ports, 3);
    EXPECT_FALSE(SaveClockRoute(4));
    ASSERT_TRUE(SaveClockRoute(0));
    EXPECT_FALSE(SaveClockRoute(1));
    EXPECT_EQ(ReadClockRoute().active, 3);
    ServiceClockRoute();
    EXPECT_EQ(ReadClockRoute().saved, 0);
    EXPECT_EQ(applied_clock_ports, 0);
    LoadClockRoute();
    EXPECT_EQ(ReadClockRoute().active, 0);
    ASSERT_TRUE(SaveClockRoute(2));
    commit_result = ESP_FAIL;
    ServiceClockRoute();
    EXPECT_EQ(ReadClockRoute().active, 0);
    EXPECT_EQ(ReadClockRoute().saved, 0);
    EXPECT_EQ(ReadClockRoute().error, ESP_FAIL);
    EXPECT_EQ(applied_clock_ports, 0);
    commit_result = ESP_OK;
    stored = 9;
    LoadClockRoute();
    EXPECT_EQ(ReadClockRoute().active, 3);
    EXPECT_EQ(ReadClockRoute().error, ESP_ERR_INVALID_RESPONSE);
}

TEST(DisplaySettings, TimeoutAndBrightnessPersistTogetherWithLegacyMigration) {
    nvs_result = commit_result = ESP_OK;
    display_stored = -1;
    stored = 42;
    wavex_display::LoadSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 42);
    EXPECT_EQ(wavex_display::ReadSettings().saved_blank_minutes, 5);
    EXPECT_FALSE(wavex_display::SaveDisplay(50, 7));
    ASSERT_TRUE(wavex_display::SaveDisplay(50, 0));
    wavex_display::ServiceSettings();
    wavex_display::LoadSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 50);
    EXPECT_EQ(wavex_display::ReadSettings().saved_blank_minutes, 0);
    commit_result = ESP_FAIL;
    ASSERT_TRUE(wavex_display::SaveDisplay(70, 30));
    wavex_display::ServiceSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_brightness, 50);
    EXPECT_EQ(wavex_display::ReadSettings().saved_blank_minutes, 0);
    commit_result = ESP_OK;
    display_stored = (7 << 8) | 50;
    wavex_display::LoadSettings();
    EXPECT_EQ(wavex_display::ReadSettings().saved_blank_minutes, 5);
    EXPECT_EQ(wavex_display::ReadSettings().error, ESP_ERR_INVALID_RESPONSE);
}

TEST(VelocitySettings, CurvesKeepReleaseAndMonotonicValidPresses) {
    nvs_result = commit_result = ESP_OK;
    for (int curve = 0; curve != 4; ++curve) {
        stored = curve;
        LoadVelocity();
        EXPECT_EQ(MapInputVelocity(0), 0);
        EXPECT_EQ(MapInputVelocity(128), 128);
        EXPECT_EQ(MapInputVelocity(255), 255);
        int previous = 0;
        for (int v = 1; v <= 127; ++v) {
            const int mapped = MapInputVelocity(v);
            EXPECT_GE(mapped, 1);
            EXPECT_LE(mapped, 127);
            EXPECT_GE(mapped, previous);
            if (curve == 0)
                EXPECT_EQ(mapped, v);
            if (curve == 1)
                EXPECT_GE(mapped, v);
            if (curve == 2)
                EXPECT_LE(mapped, v);
            if (curve == 3)
                EXPECT_EQ(mapped, 100);
            previous = mapped;
        }
        if (curve != 3)
            EXPECT_EQ(MapInputVelocity(127), 127);
    }
    stored = 1;
    LoadVelocity();
    EXPECT_EQ(MapInputVelocity(64), 96);
    stored = 2;
    LoadVelocity();
    EXPECT_EQ(MapInputVelocity(64), 32);
}
TEST(VelocitySettings, OnlyConfirmedSavesChangeFutureNotes) {
    nvs_result = commit_result = ESP_OK;
    stored = -1;
    LoadVelocity();
    EXPECT_EQ(MapInputVelocity(64), 64);
    EXPECT_FALSE(SaveVelocity(static_cast<VelocityCurve>(4)));
    ASSERT_TRUE(SaveVelocity(VelocityCurve::Hard));
    EXPECT_FALSE(SaveVelocity(VelocityCurve::Soft));
    EXPECT_EQ(MapInputVelocity(64), 64);
    ServiceVelocity();
    EXPECT_EQ(MapInputVelocity(64), 32);
    LoadVelocity();
    EXPECT_EQ(ReadVelocity().saved, VelocityCurve::Hard);
    ASSERT_TRUE(SaveVelocity(VelocityCurve::Soft));
    commit_result = ESP_FAIL;
    ServiceVelocity();
    EXPECT_EQ(ReadVelocity().error, ESP_FAIL);
    EXPECT_EQ(ReadVelocity().active, VelocityCurve::Hard);
    EXPECT_EQ(ReadVelocity().saved, VelocityCurve::Hard);
    EXPECT_EQ(MapInputVelocity(64), 32);
    commit_result = ESP_OK;
    ASSERT_TRUE(SaveVelocity(VelocityCurve::Soft));
    ServiceVelocity();
    EXPECT_EQ(MapInputVelocity(64), 96);
    stored = 99;
    LoadVelocity();
    EXPECT_EQ(ReadVelocity().error, ESP_ERR_INVALID_RESPONSE);
    EXPECT_EQ(MapInputVelocity(64), 64);
    EXPECT_EQ(stored, 99);
    nvs_result = ESP_FAIL;
    LoadVelocity();
    EXPECT_EQ(ReadVelocity().error, ESP_FAIL);
    EXPECT_EQ(ReadVelocity().saved, VelocityCurve::Linear);
    nvs_result = ESP_OK;
}
