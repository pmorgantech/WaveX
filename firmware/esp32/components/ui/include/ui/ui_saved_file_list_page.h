#pragma once
#include "spi_protocol/protocol.h"
#include "ui_page.h"

#include <cstdint>
#include <functional>
namespace wavex_ui {
// A saved-file folder listed for loading: Projects or Pattern Files.
struct SavedFileListConfig {
    const char* title;      // page name, e.g. "Project Files"
    const char* context;    // context line while a file can be chosen
    const char* empty;      // context line when the folder holds none
    const char* folder;     // browse path, e.g. "/wavex/projects"
    const char* extension;  // ".wxp"; also what the listing is filtered to
    WaveX::Protocol::BrowseFilter filter;
};
// The choice comes back as the validated name without its extension, which is how
// the Projects and Pattern Files pages load a file. The page pops itself after
// reporting it. `selected_index` remembers the row between visits.
std::shared_ptr<UIPage> createSavedFileListPage(const SavedFileListConfig& config,
                                                std::function<void(const char*)> selected,
                                                uint32_t& selected_index);
}  // namespace wavex_ui
