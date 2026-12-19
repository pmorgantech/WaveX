// WaveX global transport: the PLAY_STOP and REC panel keys, from any page
#pragma once

#include "spi_protocol/protocol.h"

#include <cstdint>

namespace wavex_ui {

/// Starts and stops sequencer transport (MSG_SEQ_TRANSPORT, the command the
/// Sequencer page's Play/Stop softkey sends) without a page: the PLAY_STOP key is
/// global (panel-controls.md §4.3).
///
///  * While the Daisy reports the transport playing (the same MSG_SEQ_PLAYHEAD cache
///    the PLAY_STOP LED reads), the key sends STOP. STOP needs no settings.
///  * Otherwise it sends PLAY with the session settings (clock source, input mode,
///    quantize, tempo) of the newest sequencer page the Daisy sent. If none arrived in
///    the last `kSettingsFreshMs`, it asks for one and sends PLAY when it lands
///    (serviceTransport(), once per UI pass), giving up after `kPlayWaitMs`.
///  * It does nothing while the backend link is down. REC is not touched.
/// UI task only.
bool togglePlayStop();
/// Arms or disarms live sequencer recording on the current Track from any page: the
/// REC key (panel-controls.md §4.3, Voice/Preset roadmap decision 15). It sends the
/// Notes page's two messages, a record target on the current Track and then the input
/// mode (live record, or play when a record mode is already on), using the same
/// session settings and the same wait as togglePlayStop(). It does nothing while the
/// link is down or a Song is playing (read-only). Sampling's Record is separate.
/// UI task only.
bool toggleRecord();
/// Whether the Daisy last reported a record input mode (step or live), or REC just
/// armed one: what the REC LED shows on a page that has no record state of its own.
bool recordArmed();
/// Completes a PLAY that was waiting for the Daisy's settings; cheap when idle.
void serviceTransport();
/// Whether a PLAY is waiting for the settings reply.
bool transportPlayPending();
/// Whether a REC press is waiting for the settings reply.
bool transportRecordPending();
/// A page sent a CONFIGURE or PLAY: cache its clock source, input mode, quantize and
/// tempo as fresh session settings. Without it a PLAY_STOP within kSettingsFreshMs of
/// the last page read would send the older settings back and, for example, turn a
/// record mode the Notes page just set back to Play. UI task only.
void noteTransportSent(const WaveX::Protocol::SeqTransportMessage& message);
/// Forget the cached settings and any pending PLAY (backend reboot, tests).
void resetTransportControl();

constexpr uint32_t kTransportSettingsFreshMs = 2000;
constexpr uint32_t kTransportPlayWaitMs = 500;

}  // namespace wavex_ui
