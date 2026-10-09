// WaveX root screen and its three mode hubs (Browse / Edit / Play)
#pragma once

#include "ui_page.h"

#include <memory>

namespace wavex_ui {

/// The root screen (Voice/Preset roadmap Stage 7b, decision 14): three large mode
/// cards - Browse, Edit, Play - over a row of compact ones for Settings and
/// Diagnostics. Each mode card opens a hub; the hub's cards open the pages. The six
/// panel jump keys do not pass through here: they go straight to their pages.
std::shared_ptr<UIPage> createRootMenu();

/// Browse: lists that set the cursor and organise objects - Presets, Voices, Samples,
/// Patterns, Songs, Projects, Banks.
std::shared_ptr<UIPage> createBrowseHub();

/// Edit: one editor per object type, each acting on the cursor - Preset, Voice,
/// Sample, Pattern, Track setup. A card shows the object it would open and is
/// disabled, with the reason, while the cursor holds nothing for it.
std::shared_ptr<UIPage> createEditHub();

/// Play: the performance surface - Play (pads, keys, arp), Mixer, Scenes.
std::shared_ptr<UIPage> createPlayHub();

}  // namespace wavex_ui
