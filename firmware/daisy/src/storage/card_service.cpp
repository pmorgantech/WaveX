#include "card_service.hpp"

#include "audio/audio_engine.h"
#include "comm/daisy_filesystem.h"
#include "comm/log_ring.h"
#include "comm/mcu_link.h"
#include "sd_sdio.h"
#include "sys/system.h"

#include "card_cleanup_job.hpp"
#include "card_format_job.hpp"
#include "storage_arbiter.hpp"
namespace WaveX::Storage::CardService {
namespace {
CardFormatJob job;
CardCleanupJob cleanup;
void PumpCleanup() {
    if (cleanup.Dirty() &&
        Comm::LinkSend(
            Protocol::MSG_CARD_CLEANUP_STATE, &cleanup.State(), sizeof(cleanup.State())) >= 0)
        cleanup.Sent();
#if WAVEX_DAISY_SD_CARD_ENABLED && WAVEX_DAISY_SD_CARD_BACKEND == 1
    if (!cleanup.Busy())
        return;
    cleanup.Pump(daisy::System::GetNow(), SdSdio::MediaGeneration(), SdSdio::IsMounted());
    if (!cleanup.Busy()) {
        const auto& s = cleanup.State();
        WaveX::Log::PrintLine(
            "CARD_CLEANUP state=%u error=%u temps=%u wavs=%u bytes=%lu "
            "deleted=%u failed=%u",
            s.state,
            s.error,
            s.temporaries,
            s.partial_wavs,
            static_cast<unsigned long>(s.bytes),
            s.deleted,
            s.failed);
    }
#endif
}
}  // namespace
bool CleanupBusy() {
    return cleanup.Busy();
}
void RequestCleanup(const Protocol::CardCleanupOpMessage& request) {
#if WAVEX_DAISY_SD_CARD_ENABLED && WAVEX_DAISY_SD_CARD_BACKEND == 1
    cleanup.Handle(request,
                   daisy::System::GetNow(),
                   SdSdio::MediaGeneration(),
                   SdSdio::IsMounted(),
                   AudioEngine::StorageBusy(Conflicts::kCardCleanup));
    // The browser audition streams from the card: stop it before files go.
    if (cleanup.State().state == Protocol::CLEANUP_CLEANING)
        AudioEngine::CloseWav();
#else
    cleanup.Handle(request, daisy::System::GetNow(), 0, false, false);
#endif
}
bool Busy() {
    return job.Busy();
}
void Request(const Protocol::CardOpMessage& request) {
#if WAVEX_DAISY_SD_CARD_ENABLED && WAVEX_DAISY_SD_CARD_BACKEND == 1
    job.Handle(request,
               daisy::System::GetNow(),
               SdSdio::MediaGeneration(),
               SdSdio::CanFormat(),
               AudioEngine::StorageJobBusy(),
               SdSdio::IsMounted());
#else
    job.Handle(request, daisy::System::GetNow(), 0, false, false, false);
#endif
}
void Pump() {
    PumpCleanup();
    if (job.Dirty() &&
        Comm::LinkSend(Protocol::MSG_CARD_STATE, &job.State(), sizeof(job.State())) >= 0)
        job.Sent();
#if WAVEX_DAISY_SD_CARD_ENABLED && WAVEX_DAISY_SD_CARD_BACKEND == 1
    if (!job.TakeRun(daisy::System::GetNow(), SdSdio::MediaGeneration())) {
        if (!job.Busy())
            AudioEngine::AbandonCardFormat();  // a media change ended it mid-stop
        return;
    }
    if (AudioEngine::StorageJobBusy()) {
        AudioEngine::AbandonCardFormat();
        job.Complete(Protocol::CARD_BUSY, SdSdio::IsMounted());
        return;
    }
    switch (AudioEngine::PrepareCardFormat()) {
        case AudioEngine::StopState::Pending:
            job.Retry();  // the callback answers within a block
            return;
        case AudioEngine::StopState::Refused:
            job.Complete(Protocol::CARD_AUDIO_BUSY, SdSdio::IsMounted());
            return;
        case AudioEngine::StopState::Stopped:
            break;
    }
    Comm::NotifyStorageLost();
    const bool formatted = SdSdio::FormatCard();
    AudioEngine::FinishCardFormat();
    if (SdSdio::IsMounted())
        Comm::NotifyStorageAvailable();
    job.Complete(formatted ? Protocol::CARD_OK : Protocol::CARD_IO, SdSdio::IsMounted());
#endif
}
}  // namespace WaveX::Storage::CardService
