#pragma once
#include "spi_protocol/protocol.h"
namespace WaveX::Storage::CardService {
void Request(const Protocol::CardOpMessage& request);
void Pump();
bool Busy();  // a format: the link gate drops everything else meanwhile
// Clean up card (card_cleanup_job.hpp). Its walk leaves the link open.
void RequestCleanup(const Protocol::CardCleanupOpMessage& request);
bool CleanupBusy();
}  // namespace WaveX::Storage::CardService
