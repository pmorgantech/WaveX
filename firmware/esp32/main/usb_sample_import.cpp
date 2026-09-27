#include "usb_sample_import.h"

#include <dirent.h>
#include <sys/stat.h>

#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "inter_mcu.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"
#include "usb/usb_host.h"
#include "usb_midi_port_internal.h"

#include "usb_import_sender.hpp"
#include "wav/import_policy.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace wavex_usb {
namespace {
using namespace WaveX::Protocol;
portMUX_TYPE mutex = portMUX_INITIALIZER_UNLOCKED;
Snapshot published;
struct Command {
    enum Kind { Browse, Select, Cancel } kind = Browse;
    char path[256]{};
    uint32_t revision = 0;
    uint16_t page = 0;
    uint8_t index = 0;
};
Command command;
bool command_pending = false;
struct DeviceEvent {
    bool connected;
    uint8_t address;
    msc_host_device_handle_t handle;
};
QueueHandle_t events = nullptr;
bool event_overflow = false;
// Only the worker accesses the following state, handles and file buffers.
Snapshot state;
msc_host_device_handle_t device = nullptr;
msc_host_vfs_handle_t vfs = nullptr;
DIR* directory = nullptr;
FILE* source = nullptr;
ImportSender sender;
uint32_t listing_index = 0, serial = 0;
uint32_t nowMs() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}
void Publish() {
    portENTER_CRITICAL(&mutex);
    published = state;
    portEXIT_CRITICAL(&mutex);
}
void Fail(uint8_t error) {
    state.state = State::Failed;
    state.error = error;
    Publish();
}
void CloseSource() {
    if (source)
        std::fclose(source);
    source = nullptr;
}
bool SendOp(const ImportOpMessage& m) {
    return inter_mcu_send_import_op(m) == ESP_OK;
}
bool SendData(const ImportDataMessage& m) {
    return inter_mcu_send_import_data(m) == ESP_OK;
}
bool ReadSource(uint32_t offset, uint8_t* out, uint16_t size) {
    return source && std::fseek(source, static_cast<long>(offset), SEEK_SET) == 0 &&
           std::fread(out, 1, size, source) == size;
}
const ImportSender::Io io{SendOp, SendData, ReadSource};
bool ValidPath(const char* path) {
    if (!path || path[0] != '/' || std::strlen(path) >= sizeof(state.path))
        return false;
    // FAT has no symlinks; reject dot components and delimiters before VFS access.
    for (const char* p = path; *p; ++p) {
        if (static_cast<unsigned char>(*p) < 32 || *p == '\\' || *p == ':')
            return false;
        if (*p == '/' &&
            (p[1] == '.' && (p[2] == '/' || !p[2] || (p[2] == '.' && (p[3] == '/' || !p[3])))))
            return false;
    }
    return true;
}
void Browse(const char* path, uint16_t page) {
    if (!device || !vfs || sender.Busy() || !ValidPath(path))
        return;
    if (directory)
        closedir(directory);
    char full[sizeof(state.path) + 8];
    std::snprintf(full, sizeof(full), "/usb%s", path);
    directory = opendir(full);
    if (!directory) {
        Fail(IMPORT_IO);
        return;
    }
    std::strcpy(state.path, path);
    state.page = page;
    state.count = 0;
    state.more = false;
    state.error = 0;
    state.state = State::Scanning;
    listing_index = 0;
    ++state.revision;
    Publish();
}
void Scan() {
    for (unsigned budget = 0; directory && budget < 16; ++budget) {
        errno = 0;
        auto* entry = readdir(directory);
        if (!entry) {
            const bool failed = errno != 0;
            closedir(directory);
            directory = nullptr;
            state.state = failed ? State::Failed : State::Ready;
            state.error = failed ? IMPORT_IO : IMPORT_OK;
            Publish();
            break;
        }
        if (entry->d_name[0] == '.' || std::strlen(entry->d_name) >= sizeof(Entry::name))
            continue;
        char path[sizeof(state.path) + 72];
        std::snprintf(path,
                      sizeof(path),
                      "/usb%s%s%s",
                      state.path,
                      std::strcmp(state.path, "/") ? "/" : "",
                      entry->d_name);
        struct stat info {};
        if (stat(path, &info))
            continue;
        const bool folder = S_ISDIR(info.st_mode);
        char name[64]{};
        std::strcpy(name, entry->d_name);
        if (!folder && (!S_ISREG(info.st_mode) || !IsImportName(name)))
            continue;
        if (listing_index++ < uint32_t{state.page} * kPageEntries)
            continue;
        if (state.count == kPageEntries) {
            state.more = true;
            closedir(directory);
            directory = nullptr;
            state.state = State::Ready;
            Publish();
            break;
        }
        auto& out = state.entries[state.count++];
        std::strcpy(out.name, name);
        out.directory = folder;
    }
}
void Select(uint32_t revision, uint8_t index) {
    if (!device || !vfs || sender.Busy() || directory || revision != state.revision ||
        index >= state.count)
        return;
    const auto entry = state.entries[index];
    char path[sizeof(state.path) + 72];
    std::snprintf(path,
                  sizeof(path),
                  "%s%s%s",
                  state.path,
                  std::strcmp(state.path, "/") ? "/" : "",
                  entry.name);
    if (std::strlen(path) >= sizeof(state.path)) {
        Fail(IMPORT_BAD_FILE);
        return;
    }
    if (entry.directory) {
        Browse(path, 0);
        return;
    }
    char full[sizeof(path) + 8];
    std::snprintf(full, sizeof(full), "/usb%s", path);
    source = std::fopen(full, "rb");
    if (!source) {
        Fail(IMPORT_IO);
        return;
    }
    // Fixed application chunks; driver owns its DMA buffers and FAT sector cache.
    std::setvbuf(source, nullptr, _IONBF, 0);
    struct Reader {
        size_t Read(void* out, size_t n) { return std::fread(out, 1, n, source); }
        bool Seek(uint32_t offset) {
            return std::fseek(source, static_cast<long>(offset), SEEK_SET) == 0;
        }
        uint32_t Tell() const { return static_cast<uint32_t>(std::ftell(source)); }
    } reader;
    WaveX::Wav::WavInfo wav;
    struct stat info {};
    if (fstat(fileno(source), &info) || info.st_size < 44 ||
        static_cast<uint64_t>(info.st_size) > IMPORT_MAX_BYTES ||
        WaveX::Wav::ParseWavHeader(reader, wav) != WaveX::Wav::ParseResult::Ok ||
        !WaveX::Wav::IsImportable(wav, static_cast<uint32_t>(info.st_size)) ||
        !sender.Begin(++serial ? serial : ++serial,
                      entry.name,
                      static_cast<uint32_t>(info.st_size),
                      nowMs())) {
        CloseSource();
        Fail(IMPORT_BAD_FILE);
        return;
    }
    state.received = 0;
    state.total = sender.Total();
    std::strcpy(state.filename, entry.name);
    state.state = State::Importing;
    state.error = 0;
    Publish();
}
void Disconnect() {
    const bool was_busy = sender.Busy();
    sender.Abandon(io);
    CloseSource();
    if (directory)
        closedir(directory);
    directory = nullptr;
    if (vfs)
        msc_host_vfs_unregister(vfs);
    vfs = nullptr;
    if (device)
        msc_host_uninstall_device(device);
    device = nullptr;
    state.count = 0;
    state.more = false;
    ++state.revision;
    state.state = was_busy ? State::Unknown : State::Waiting;
    state.error = was_busy ? IMPORT_IO : IMPORT_OK;
    wavex_midi::SetUsbConnection(wavex_midi::UsbConnection::Waiting);
    Publish();
}
void Event(const msc_host_event_t* event, void*) {
    DeviceEvent e{};
    e.connected = event->event == msc_host_event_t::MSC_DEVICE_CONNECTED;
    if (e.connected)
        e.address = event->device.address;
    else
        e.handle = event->device.handle;
    if (xQueueSend(events, &e, 0) != pdTRUE) {
        portENTER_CRITICAL(&mutex);
        event_overflow = true;
        portEXIT_CRITICAL(&mutex);
    }
}
void Worker(void*) {
    serial = esp_random();
    std::strcpy(state.path, "/");
    state.state = State::Waiting;
    wavex_midi::SetUsbConnection(wavex_midi::UsbConnection::Waiting);
    Publish();
    for (;;) {
        DeviceEvent event{};
        portENTER_CRITICAL(&mutex);
        const bool overflow = event_overflow;
        event_overflow = false;
        portEXIT_CRITICAL(&mutex);
        if (overflow) {
            Disconnect();
            xQueueReset(events);
            Fail(IMPORT_IO);
        }
        if (xQueueReceive(events, &event, 0) == pdTRUE) {
            if (!event.connected) {
                if (event.handle == device)
                    Disconnect();
            } else if (!device) {
                esp_vfs_fat_mount_config_t config{};
                config.format_if_mount_failed = false;
                config.max_files = 2;
                config.allocation_unit_size = 4096;
                if (msc_host_install_device(event.address, &device) != ESP_OK ||
                    msc_host_vfs_register(device, "/usb", &config, &vfs) != ESP_OK) {
                    Disconnect();
                    Fail(IMPORT_IO);
                } else {
                    wavex_midi::SetUsbConnection(wavex_midi::UsbConnection::Connected);
                    Browse("/", 0);
                }
            }
        }
        Command c;
        portENTER_CRITICAL(&mutex);
        const bool pending = command_pending;
        if (pending)
            c = command;
        command_pending = false;
        portEXIT_CRITICAL(&mutex);
        if (pending) {
            if (c.kind == Command::Browse)
                Browse(c.path, c.page);
            else if (c.kind == Command::Select)
                Select(c.revision, c.index);
            else if (sender.Busy())
                sender.Cancel(io, nowMs());
        }
        Scan();
        if (state.state == State::Importing) {
            ImportStatusMessage status;
            if (inter_mcu_get_import_status(&status))
                sender.Accept(status, nowMs());
            sender.Pump(io, nowMs());
            if (state.received != sender.Received() || !sender.Busy()) {
                state.received = sender.Received();
                if (!sender.Busy()) {
                    CloseSource();
                    state.error = sender.Error();
                    state.state = sender.Outcome() == ImportSender::Result::Done ? State::Done
                                  : sender.Outcome() == ImportSender::Result::Unknown
                                      ? State::Unknown
                                      : State::Failed;
                }
                Publish();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
bool Submit(const Command& c) {
    portENTER_CRITICAL(&mutex);
    const bool accepted = !command_pending && published.state != State::Disabled;
    if (accepted) {
        command = c;
        command_pending = true;
    }
    portEXIT_CRITICAL(&mutex);
    return accepted;
}
}  // namespace
Snapshot ReadImport() {
    portENTER_CRITICAL(&mutex);
    const auto copy = published;
    portEXIT_CRITICAL(&mutex);
    return copy;
}
bool BrowseImport(const char* path, uint16_t page) {
    if (!ValidPath(path))
        return false;
    Command c;
    std::strcpy(c.path, path);
    c.page = page;
    return Submit(c);
}
bool SelectImport(uint32_t revision, uint8_t index) {
    Command c;
    c.kind = Command::Select;
    c.revision = revision;
    c.index = index;
    return Submit(c);
}
bool CancelImport() {
    Command c;
    c.kind = Command::Cancel;
    return Submit(c);
}
esp_err_t StartStorageHost() {
    events = xQueueCreate(8, sizeof(DeviceEvent));
    if (!events)
        return ESP_ERR_NO_MEM;
    usb_host_config_t host{};
    host.root_port_unpowered = true;
    host.intr_flags = ESP_INTR_FLAG_LEVEL1;
    auto result = usb_host_install(&host);
    if (result != ESP_OK) {
        vQueueDelete(events);
        events = nullptr;
        return result;
    }
    // Library events must continue while the worker waits on MSC/FAT reads.
    if (xTaskCreate(
            [](void*) {
                for (;;) {
                    uint32_t flags;
                    usb_host_lib_handle_events(portMAX_DELAY, &flags);
                }
            },
            "usb_storage_bus",
            3072,
            nullptr,
            2,
            nullptr) != pdPASS)
        return ESP_ERR_NO_MEM;
    msc_host_driver_config_t config{};
    config.create_backround_task = true;
    config.task_priority = 5;
    config.stack_size = 4096;
    config.callback = Event;
    config.core_id = tskNO_AFFINITY;
    result = msc_host_install(&config);
    if (result == ESP_OK)
        result = usb_host_lib_set_root_port_power(true);
    if (result == ESP_OK && xTaskCreate(Worker, "usb_import", 6144, nullptr, 3, nullptr) != pdPASS)
        result = ESP_ERR_NO_MEM;
    if (result != ESP_OK)
        Fail(IMPORT_IO);
    return result;
}
}  // namespace wavex_usb
