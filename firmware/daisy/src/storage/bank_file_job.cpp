#include "bank_file_job.hpp"

#include <strings.h>

#include "audio/rom_waveforms.hpp"
#include "bss_static.hpp"
#include "card_space.hpp"
#include <cstdio>
#include <cstring>

namespace WaveX::Storage {
namespace {
using Codec = BankFile::Result;
bool Directory(const char* path) {
    const auto r = f_mkdir(path);
    return r == FR_OK || r == FR_EXIST;
}
bool SameCardPath(const char* a, const char* b) {
    if (a[0] == '0' && a[1] == ':')
        a += 2;
    if (b[0] == '0' && b[1] == ':')
        b += 2;
    return strcasecmp(a, b) == 0;
}
}  // namespace
bool BankFileJob::Begin(const char* name) {
    if (Busy())
        return false;
    if (!BankFile::ValidName(name)) {
        result_ = Result::BadName;
        return false;
    }
    std::snprintf(name_, sizeof(name_), "%s", name);
    std::snprintf(destination_, sizeof(destination_), "0:/wavex/banks/%s.wxb", name);
    ReconstructInPlace(index_);
    scratch_ = nullptr;
    portable_doc_ = nullptr;
    preset_out_ = nullptr;
    bytes_ = 0;
    sample_bytes_ = 0;
    sample_files_ = scan_slot_ = 0;
    flat_zone_ = 0;
    slot_ = 0;
    read_entry_ = 0;
    compose_ = keep_temp_ = false;
    composed_preset_ = composed_voice_ = -1;
    io_failed_ = saving_ = with_samples_ = sample_input_open_ = sample_output_open_ = false;
    index_known_ = false;
    result_ = Result::Working;
    return true;
}
bool BankFileJob::SaveCopy(const char* name,
                           uint32_t request_id,
                           const char* source,
                           bool with_samples,
                           Wxv::VoiceFile* scratch) {
    if (Busy())
        return false;
    if (!request_id || (with_samples && (!source || !scratch))) {
        result_ = Result::Invalid;
        return false;
    }
    if (source && !BankFile::ValidName(source)) {
        result_ = Result::BadName;
        return false;
    }
    // source may refer to Index().name, which Begin clears.
    char source_name[24]{};
    if (source)
        std::snprintf(source_name, sizeof(source_name), "%s", source);
    if (!Begin(name))
        return false;
    saving_ = true;
    with_samples_ = with_samples;
    portable_doc_ = scratch;
    std::snprintf(temporary_,
                  sizeof(temporary_),
                  "0:/wavex/banks/.%s-%08lx.tmp",
                  name_,
                  static_cast<unsigned long>(request_id));
    if (source) {
        std::snprintf(source_, sizeof(source_), "0:/wavex/banks/%s.wxb", source_name);
        phase_ = Phase::OpenSource;
    } else
        phase_ = Phase::Prepare;
    return true;
}
namespace {
// What admission reserves for a composed Bank: a Preset record each and a typical
// Voice (a few KiB) with generous headroom. The real size is known only per append.
uint32_t ComposeEstimate(uint16_t presets, uint16_t voices) {
    const uint64_t bytes = 64ull + presets * (8ull + BankFile::kPresetChunkBytes) +
                           voices * (8ull + BankFile::kVoicePrefixBytes + 32ull * 1024);
    return bytes > BankFile::kMaxFileBytes ? BankFile::kMaxFileBytes : static_cast<uint32_t>(bytes);
}
}  // namespace
bool BankFileJob::Compose(const char* name,
                          uint32_t request_id,
                          uint16_t presets,
                          uint16_t voices) {
    if (Busy())
        return false;
    if (!request_id) {
        result_ = Result::Invalid;
        return false;
    }
    if (!Begin(name))
        return false;
    saving_ = compose_ = true;
    std::snprintf(temporary_,
                  sizeof(temporary_),
                  "0:/wavex/banks/.%s-%08lx.tmp",
                  name_,
                  static_cast<unsigned long>(request_id));
    bytes_ = ComposeEstimate(presets, voices);
    phase_ = Phase::CheckSpace;
    return true;
}
bool BankFileJob::ComposeAt(const char* temporary,
                            const char* name,
                            uint32_t request_id,
                            uint16_t presets,
                            uint16_t voices) {
    if (Busy())
        return false;
    if (!request_id || !temporary || std::strlen(temporary) >= sizeof(temporary_)) {
        result_ = Result::Invalid;
        return false;
    }
    if (!Begin(name))
        return false;
    saving_ = compose_ = keep_temp_ = true;
    std::snprintf(temporary_, sizeof(temporary_), "%s", temporary);
    bytes_ = ComposeEstimate(presets, voices);
    phase_ = Phase::CheckSpace;
    return true;
}

bool BankFileJob::AppendPreset(uint8_t slot, const Preset& preset) {
    if (!ComposeReady())
        return false;
    if (slot >= BankFile::kPresetSlots || static_cast<int>(slot) <= composed_preset_ ||
        bytes_ > BankFile::kMaxFileBytes - 8 - BankFile::kPresetChunkBytes) {
        Finish(Result::Invalid);
        return false;
    }
    const auto r = encoder_->AppendPreset(slot, preset);
    if (r != Codec::More) {
        Finish(r == Codec::Invalid ? Result::Invalid : Result::IoError);
        return false;
    }
    bytes_ += 8 + BankFile::kPresetChunkBytes;
    composed_preset_ = slot;
    return true;
}
bool BankFileJob::AppendVoice(uint8_t entry, const Wxv::VoiceFile& document) {
    if (!ComposeReady())
        return false;
    const uint32_t size = Wxv::detail::TotalFileSize(document);
    if (entry >= BankFile::kVoiceEntries || static_cast<int>(entry) <= composed_voice_ ||
        !BankFile::ValidVoiceName(document.name) || !size || size > BankFile::kMaxDocumentBytes ||
        bytes_ > BankFile::kMaxFileBytes - 8 - BankFile::kVoicePrefixBytes - size) {
        Finish(Result::Invalid);
        return false;
    }
    const auto r = encoder_->AppendVoice(entry, document);
    if (r != Codec::More) {
        Finish(r == Codec::Invalid ? Result::Invalid : Result::IoError);
        return false;
    }
    bytes_ += 8 + BankFile::kVoicePrefixBytes + size;
    composed_voice_ = entry;
    return true;
}
bool BankFileJob::FinishCompose() {
    if (!ComposeReady())
        return false;
    const auto r = encoder_->Finish();
    if (r != Codec::Done || !CloseFiles()) {
        Finish(r == Codec::Invalid ? Result::Invalid : Result::IoError);
        return false;
    }
    if (keep_temp_) {
        Finish(Result::Saved);  // the caller renames the closed file into place
        return true;
    }
    phase_ = Phase::Publish;
    return true;
}
bool BankFileJob::LoadIndex(const char* name) {
    if (!Begin(name))
        return false;
    std::snprintf(
        source_, sizeof(source_), "%s", source_override_ ? source_override_ : destination_);
    phase_ = Phase::OpenSource;
    return true;
}
bool BankFileJob::ReadVoice(const char* name,
                            uint8_t entry,
                            Wxv::VoiceFile& scratch,
                            const BankFile::Index* known) {
    if (Busy())
        return false;
    if (entry >= BankFile::kVoiceEntries) {
        result_ = Result::Invalid;
        return false;
    }
    if (!LoadIndex(name))
        return false;
    read_entry_ = entry;
    scratch_ = &scratch;
    if (known) {
        index_ = *known;
        index_known_ = true;
    }
    return true;
}
bool BankFileJob::ReadPreset(const char* name,
                             uint8_t slot,
                             Preset& out,
                             const BankFile::Index* known) {
    if (Busy())
        return false;
    if (slot >= BankFile::kPresetSlots) {
        result_ = Result::Invalid;
        return false;
    }
    if (!LoadIndex(name))
        return false;
    slot_ = slot;
    preset_out_ = &out;
    if (known) {
        index_ = *known;
        index_known_ = true;
    }
    return true;
}
bool BankFileJob::Read(void* ctx, void* out, size_t bytes) {
    auto& j = *static_cast<BankFileJob*>(ctx);
    UINT n = 0;
    if (bytes >= 512 || f_read(&j.input_, out, static_cast<UINT>(bytes), &n) != FR_OK) {
        j.io_failed_ = true;
        return false;
    }
    return n == bytes;
}
bool BankFileJob::Write(void* ctx, const void* data, size_t bytes) {
    auto& j = *static_cast<BankFileJob*>(ctx);
    UINT n = 0;
    return bytes < 512 && f_write(&j.output_, data, static_cast<UINT>(bytes), &n) == FR_OK &&
           n == bytes;
}
bool BankFileJob::Eof(void* ctx) {
    return f_eof(&static_cast<BankFileJob*>(ctx)->input_);
}
bool BankFileJob::Seek(uint32_t offset) {
    return f_lseek(&input_, offset) == FR_OK && f_tell(&input_) == offset;
}
bool BankFileJob::ReadSourceVoice(uint8_t entry) {
    if (!index_.VoiceUsed(entry) || !portable_doc_ || !Seek(index_.voice_offsets[entry]))
        return false;
    return BankFile::ReadVoice({this, Read, nullptr, Eof}, entry, *portable_doc_) == Codec::Done;
}
bool BankFileJob::SamplePath(uint8_t flat, char* path, size_t bytes) const {
    const int written = std::snprintf(path,
                                      bytes,
                                      "0:/wavex/banks/%s/samples/%03u-%02u.wav",
                                      name_,
                                      static_cast<unsigned>(scan_slot_),
                                      static_cast<unsigned>(flat));
    return written > 0 && static_cast<size_t>(written) < bytes;
}
void BankFileJob::CloseSampleFiles(bool discard_partial) {
    if (sample_input_open_) {
        f_close(&sample_input_);
        sample_input_open_ = false;
    }
    if (sample_output_open_) {
        f_close(&sample_output_);
        sample_output_open_ = false;
        if (discard_partial)
            f_unlink(sample_destination_);
    }
}
bool BankFileJob::CloseFiles() {
    bool ok = true;
    if (input_open_) {
        ok = f_close(&input_) == FR_OK;
        input_open_ = false;
    }
    if (output_open_) {
        if (f_close(&output_) != FR_OK)
            ok = false;
        output_open_ = false;
    }
    return ok;
}
void BankFileJob::Finish(Result result) {
    decoder_.reset();
    encoder_.reset();
    CloseSampleFiles(true);
    if (!CloseFiles())
        result = Result::IoError;
    if (keep_temp_ && result == Result::Saved)
        owned_temp_ = false;  // handed to the caller
    if (owned_temp_) {
        if (f_unlink(temporary_) != FR_OK)
            result = Result::IoError;
        owned_temp_ = false;
    }
    scratch_ = nullptr;
    portable_doc_ = nullptr;
    preset_out_ = nullptr;
    result_ = result;
}
void BankFileJob::Cancel() {
    if (Busy())
        Finish(Result::Cancelled);
}
const char* BankFileJob::StepName() const {
    if (!Busy())
        return "idle";
    switch (phase_) {
        case Phase::OpenSource:
            return "open_source";
        case Phase::Scan:
            return "scan";
        case Phase::Prepare:
            return "prepare";
        case Phase::PreflightSamples:
            return "sample_preflight";
        case Phase::CheckSpace:
            return "free_space";
        case Phase::MakeRoot:
            return "mkdir_root";
        case Phase::MakeBanks:
            return "mkdir_banks";
        case Phase::CheckDestination:
            return "stat_destination";
        case Phase::MakeSampleRoot:
        case Phase::MakeSampleDir:
            return "mkdir_samples";
        case Phase::OpenSave:
            return "open_save";
        case Phase::Write:
            return "write_close";
        case Phase::Copy:
            return "copy";
        case Phase::CopySampleOpen:
        case Phase::CopySampleChunk:
            return "copy_sample";
        case Phase::Publish:
            return "publish";
        case Phase::ReadSlot:
            return "read_slot";
        case Phase::ComposeWait:
            return "compose";
    }
    return "unknown";
}
void BankFileJob::Pump() {
    if (!Busy())
        return;
    switch (phase_) {
        case Phase::OpenSource: {
            const auto r = f_open(&input_, source_, FA_READ);
            if (r != FR_OK) {
                Finish(r == FR_NO_FILE || r == FR_NO_PATH ? Result::NotFound : Result::IoError);
                return;
            }
            input_open_ = true;
            bytes_ = f_size(&input_);
            if (bytes_ > BankFile::kMaxFileBytes) {
                Finish(Result::Invalid);
                return;
            }
            if (index_known_) {
                phase_ = Phase::ReadSlot;  // the caller already holds this Bank's index
                break;
            }
            decoder_.emplace(Wxcf::IoContext{this, Read, nullptr, Eof}, index_);
            phase_ = Phase::Scan;
            break;
        }
        case Phase::Scan: {
            const auto r = decoder_->Advance();
            if (r == Codec::More)
                break;
            decoder_.reset();
            if (r != Codec::Done)
                Finish(io_failed_ ? Result::IoError : Result::Invalid);
            else if (saving_)
                phase_ = Phase::Prepare;
            else if (scratch_ || preset_out_)
                phase_ = Phase::ReadSlot;
            else
                Finish(Result::Indexed);
            break;
        }
        case Phase::Prepare: {
            // A copy is never larger than its source file; a new empty Bank is
            // just the header and name.
            if (!input_open_)
                bytes_ = 12 + 8 + sizeof(index_.name);
            scan_slot_ = 0;
            flat_zone_ = 0;
            phase_ = with_samples_ ? Phase::PreflightSamples : Phase::CheckSpace;
            break;
        }
        case Phase::PreflightSamples: {
            if (scan_slot_ == BankFile::kVoiceEntries) {
                phase_ = Phase::CheckSpace;
                break;
            }
            if (!index_.VoiceUsed(static_cast<uint8_t>(scan_slot_))) {
                ++scan_slot_;
                break;
            }
            if (flat_zone_ == 0 && !ReadSourceVoice(static_cast<uint8_t>(scan_slot_))) {
                Finish(io_failed_ ? Result::IoError : Result::Invalid);
                break;
            }
            const unsigned zone = flat_zone_;
            // ROM waveforms (Stage 8b) keep their `rom:` path and have no card file.
            if (zone < portable_doc_->osc.zone_count &&
                !Audio::RomWaveforms::IsRomPath(portable_doc_->osc.zones[zone].path)) {
                const char* path = portable_doc_->osc.zones[zone].path;
                FILINFO info{};
                const FRESULT found = f_stat(path, &info);
                if (found != FR_OK || info.fattrib & AM_DIR) {
                    Finish(found == FR_NO_FILE || found == FR_NO_PATH ? Result::MissingSample
                           : found == FR_OK                           ? Result::Invalid
                                                                      : Result::IoError);
                    break;
                }
                sample_bytes_ += static_cast<uint64_t>(info.fsize);
                ++sample_files_;
            }
            if (++flat_zone_ == Wxv::kMaxZonesPerOsc) {
                flat_zone_ = 0;
                ++scan_slot_;
            }
            break;
        }
        case Phase::CheckSpace: {
            if (sample_bytes_ > UINT32_MAX - bytes_) {
                Finish(Result::NoSpace);
                break;
            }
            const auto space =
                CheckSaveSpace(bytes_ + static_cast<uint32_t>(sample_bytes_), sample_files_);
            if (space != SaveSpace::Ready) {
                Finish(space == SaveSpace::Full ? Result::NoSpace : Result::IoError);
                return;
            }
            phase_ = keep_temp_ ? Phase::OpenSave : Phase::MakeRoot;
            break;
        }
        case Phase::MakeRoot:
        case Phase::MakeBanks: {
            const bool root = phase_ == Phase::MakeRoot;
            if (!Directory(root ? "0:/wavex" : "0:/wavex/banks")) {
                Finish(Result::IoError);
                return;
            }
            phase_ = root ? Phase::MakeBanks : Phase::CheckDestination;
            break;
        }
        case Phase::CheckDestination: {
            FILINFO info{};
            const auto found = f_stat(destination_, &info);
            if (found != FR_NO_FILE) {
                Finish(found == FR_OK ? Result::Exists : Result::IoError);
                return;
            }
            phase_ = with_samples_ ? Phase::MakeSampleRoot : Phase::OpenSave;
            break;
        }
        case Phase::MakeSampleRoot:
        case Phase::MakeSampleDir: {
            char path[Wxv::kPathBytes];
            if (phase_ == Phase::MakeSampleRoot)
                std::snprintf(path, sizeof(path), "0:/wavex/banks/%s", name_);
            else
                std::snprintf(path, sizeof(path), "0:/wavex/banks/%s/samples", name_);
            if (!Directory(path)) {
                Finish(Result::IoError);
                break;
            }
            phase_ = phase_ == Phase::MakeSampleRoot ? Phase::MakeSampleDir : Phase::OpenSave;
            break;
        }
        case Phase::OpenSave: {
            const auto opened = f_open(&output_, temporary_, FA_WRITE | FA_CREATE_NEW);
            if (opened != FR_OK) {
                Finish(opened == FR_EXIST ? Result::Exists : Result::IoError);
                return;
            }
            output_open_ = owned_temp_ = true;
            encoder_.emplace(Wxcf::IoContext{this, nullptr, Write, nullptr});
            if (encoder_->Begin(name_) != Codec::More) {
                Finish(Result::IoError);
                return;
            }
            slot_ = 0;
            if (compose_) {
                bytes_ = 12 + 8 + sizeof(index_.name);  // grows per appended record
                phase_ = Phase::ComposeWait;
                break;
            }
            phase_ = Phase::Write;
            break;
        }
        case Phase::Write: {
            // Presets first (slots 0..127), then the Voice table (128..255).
            if (slot_ == BankFile::kPresetSlots + BankFile::kVoiceEntries) {
                const auto r = encoder_->Finish();
                if (r != Codec::Done || !CloseFiles())
                    Finish(r == Codec::Invalid ? Result::Invalid : Result::IoError);
                else
                    phase_ = Phase::Publish;
                break;
            }
            const uint16_t n = slot_++;
            if (n < BankFile::kPresetSlots) {
                if (!index_.presets[n].used())
                    break;
                Preset preset;
                if (!Seek(index_.presets[n].offset) ||
                    BankFile::ReadPreset(
                        {this, Read, nullptr, Eof}, index_, static_cast<uint8_t>(n), preset) !=
                        Codec::Done ||
                    encoder_->AppendPreset(static_cast<uint8_t>(n), preset) != Codec::More)
                    Finish(io_failed_ ? Result::IoError : Result::Invalid);
                break;
            }
            const auto entry = static_cast<uint8_t>(n - BankFile::kPresetSlots);
            if (!index_.VoiceUsed(entry))
                break;
            if (with_samples_) {
                scan_slot_ = entry;
                if (!ReadSourceVoice(entry))
                    Finish(io_failed_ ? Result::IoError : Result::Invalid);
                else {
                    flat_zone_ = 0;
                    phase_ = Phase::CopySampleOpen;
                }
                break;
            }
            BankFile::VoiceMeta meta;
            if (!Seek(index_.voice_offsets[entry]) ||
                BankFile::ReadVoiceMeta({this, Read, nullptr, Eof}, entry, meta) != Codec::Done ||
                encoder_->BeginCopyVoice(entry, meta) != Codec::More)
                Finish(io_failed_ ? Result::IoError : Result::Invalid);
            else
                phase_ = Phase::Copy;
            break;
        }
        case Phase::Copy:
            if (encoder_->CopyNext({this, Read, nullptr, Eof}) != Codec::More)
                Finish(Result::IoError);
            else if (!encoder_->Copying())
                phase_ = Phase::Write;
            break;
        case Phase::CopySampleOpen: {
            if (flat_zone_ == Wxv::kMaxZonesPerOsc) {
                if (encoder_->AppendVoice(static_cast<uint8_t>(scan_slot_), *portable_doc_) !=
                    Codec::More)
                    Finish(Result::IoError);
                else
                    phase_ = Phase::Write;
                break;
            }
            const unsigned zone = flat_zone_;
            if (zone >= portable_doc_->osc.zone_count ||
                Audio::RomWaveforms::IsRomPath(portable_doc_->osc.zones[zone].path)) {
                ++flat_zone_;
                break;
            }
            auto& path = portable_doc_->osc.zones[zone].path;
            if (!SamplePath(flat_zone_, sample_destination_, sizeof(sample_destination_))) {
                Finish(Result::Invalid);
                break;
            }
            if (SameCardPath(path, sample_destination_)) {
                ++flat_zone_;
                break;
            }
            const auto opened = f_open(&sample_input_, path, FA_READ);
            if (opened != FR_OK) {
                Finish(opened == FR_NO_FILE || opened == FR_NO_PATH ? Result::MissingSample
                                                                    : Result::IoError);
                break;
            }
            sample_input_open_ = true;
            if (f_open(&sample_output_, sample_destination_, FA_WRITE | FA_CREATE_ALWAYS) !=
                FR_OK) {
                Finish(Result::IoError);
                break;
            }
            sample_output_open_ = true;
            phase_ = Phase::CopySampleChunk;
            break;
        }
        case Phase::CopySampleChunk: {
            UINT read = 0, written = 0;
            if (f_read(&sample_input_, sample_block_, sizeof(sample_block_), &read) != FR_OK) {
                Finish(Result::IoError);
                break;
            }
            if (read) {
                const auto result = f_write(&sample_output_, sample_block_, read, &written);
                if (result != FR_OK || written != read)
                    Finish(result != FR_OK ? Result::IoError : Result::NoSpace);
                break;
            }
            const bool closed = f_close(&sample_input_) == FR_OK;
            sample_input_open_ = false;
            const bool output_closed = f_close(&sample_output_) == FR_OK;
            sample_output_open_ = false;
            if (!closed || !output_closed) {
                f_unlink(sample_destination_);
                Finish(Result::IoError);
                break;
            }
            const unsigned zone = flat_zone_;
            std::snprintf(
                portable_doc_->osc.zones[zone].path, Wxv::kPathBytes, "%s", sample_destination_);
            ++flat_zone_;
            phase_ = Phase::CopySampleOpen;
            break;
        }
        case Phase::Publish: {
            const auto r = f_rename(temporary_, destination_);
            if (r == FR_OK)
                owned_temp_ = false;
            Finish(r == FR_OK ? Result::Saved : r == FR_EXIST ? Result::Exists : Result::IoError);
            break;
        }
        case Phase::ReadSlot: {
            if (preset_out_) {
                const auto slot = static_cast<uint8_t>(slot_);
                if (!index_.presets[slot].used()) {
                    Finish(Result::EmptySlot);
                    break;
                }
                if (!Seek(index_.presets[slot].offset)) {
                    Finish(Result::IoError);
                    break;
                }
                const auto r =
                    BankFile::ReadPreset({this, Read, nullptr, Eof}, index_, slot, *preset_out_);
                Finish(r == Codec::Done ? Result::PresetRead
                       : io_failed_     ? Result::IoError
                                        : Result::Invalid);
                break;
            }
            if (!index_.VoiceUsed(read_entry_)) {
                Finish(Result::EmptySlot);
                break;
            }
            if (!Seek(index_.voice_offsets[read_entry_])) {
                Finish(Result::IoError);
                break;
            }
            const auto r = BankFile::ReadVoice({this, Read, nullptr, Eof}, read_entry_, *scratch_);
            Finish(r == Codec::Done ? Result::VoiceRead
                   : io_failed_     ? Result::IoError
                                    : Result::Invalid);
            break;
        }
        case Phase::ComposeWait:
            break;  // the owner supplies records, then FinishCompose()
    }
}
}  // namespace WaveX::Storage
