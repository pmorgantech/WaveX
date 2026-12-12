#pragma once
#include "resident_sample_render.hpp"
#include "sample_edit_binding.hpp"
#include "storage/recording_save.hpp"
#include <cstdio>
#include <cstring>

namespace WaveX::AudioEngine {
// Foreground transaction owner. Only complete PCM and prepared bindings escape.
class SampleProcessSession {
   public:
    void Init(SamplePool* pool, SampleMemMgr* memory, SampleEditBindings bindings) {
        pool_ = pool;
        memory_ = memory;
        bindings_ = bindings;
    }
    bool Busy() const { return active_ != 0; }
    bool Saving() const { return Busy() && request_.op == Protocol::SAMPLE_PROCESS_SAVE; }
    bool Changed() {
        const bool changed = changed_;
        changed_ = false;
        return changed;
    }
    uint8_t ChangedVoice() const { return changed_voice_; }
    uint16_t ChangedSample() const { return changed_sample_; }
    bool ReplyPending() const { return pending_; }
    void ReplySent() { pending_ = false; }
    const Protocol::SampleProcessStatusMessage& Status() const { return status_; }
    void Request(const Protocol::SampleProcessOpMessage& r, bool unavailable) {
        using namespace Protocol;
        if (!IsValidSampleProcessOp(r) || !pool_ || !memory_)
            return;
        query_ = r;
        pending_ = true;
        if (r.op == SAMPLE_PROCESS_CANCEL) {
            if (active_ == r.request_id && SameTarget(r, request_)) {
                Storage::EditedSampleWriter().Cancel();
                CancelCandidate();
                Finish(SAMPLE_PROCESS_CANCELLED);
            }
            Refresh();
            return;
        }
        if (r.op == SAMPLE_PROCESS_GET || r.request_id == active_ ||
            r.request_id == status_.completed_request_id) {
            Refresh();
            return;
        }
        if (Busy() || unavailable) {
            Complete(r, SAMPLE_PROCESS_BUSY);
            Refresh();
            return;
        }
        SampleEditBinding before;
        if (!bindings_.read(r.voice, r.voice_id, r.zone, before) || before.revision != r.revision ||
            before.zone.sample_id != r.sample_id) {
            Complete(r, SAMPLE_PROCESS_STALE);
            Refresh();
            return;
        }
        auto* source = pool_->Find(r.sample_id);
        if (!source || !SampleIsPlayable(source->payload)) {
            Complete(r, SAMPLE_PROCESS_INVALID);
            Refresh();
            return;
        }
        if (r.op == SAMPLE_PROCESS_UNDO) {
            // From either version: the original ends bound and the copy is dropped.
            const bool on_copy = before.zone.sample_id == undo_result_;
            if (!CanUndo(r, before) ||
                (on_copy &&
                 !bindings_.replace(
                     *pool_, r.voice, r.voice_id, r.zone, before, undo_before_.zone, true))) {
                Complete(r, SAMPLE_PROCESS_STALE);
            } else {
                MarkChanged(r, undo_before_.zone.sample_id);
                ClearUndo();
                Complete(r, SAMPLE_PROCESS_OK);
            }
            Refresh();
            return;
        }
        if (r.op == SAMPLE_PROCESS_SWAP) {
            const bool on_copy = before.zone.sample_id == undo_result_;
            const Zone& next = on_copy ? undo_before_.zone : undo_after_;
            // The copy is leased only while unbound: a lease also blocks edits
            // (SetEditParams), and the bound copy must stay trimmable.
            const bool leased = CanSwap(r, before) && on_copy && pool_->Acquire(undo_result_);
            if (!CanSwap(r, before) || (on_copy && !leased) ||
                !bindings_.replace(*pool_, r.voice, r.voice_id, r.zone, before, next, true)) {
                if (leased)
                    pool_->ReleaseLease(undo_result_);
                Complete(r, SAMPLE_PROCESS_STALE);
            } else {
                if (!on_copy)
                    ReleaseKept(undo_result_);  // bound again: owned, not leased
                copy_leased_ = on_copy;
                // The version just unbound is leased by this pair, so it is
                // not garbage: keep the retirement collector from stopping
                // every Track to discover that.
                Unretire(before.zone.sample_id);
                MarkChanged(r, next.sample_id);
                Complete(r, SAMPLE_PROCESS_OK);
            }
            Refresh();
            return;
        }
        void* raw = nullptr;
        if (!memory_->ptr(source->payload.handle, &raw) || !raw) {
            Complete(r, SAMPLE_PROCESS_INVALID);
            Refresh();
            return;
        }
        if (r.op == SAMPLE_PROCESS_SAVE) {
            if (source->payload.path[0] ||
                !Storage::EditedSampleWriter().BeginSample(
                    r.request_id, r.name, static_cast<const int16_t*>(raw), source->payload.meta)) {
                Complete(r, SAMPLE_PROCESS_INVALID);
                Refresh();
                return;
            }
            if (pool_->FindByPath(Storage::EditedSampleWriter().Path())) {
                Storage::EditedSampleWriter().Cancel();
                Complete(r, SAMPLE_PROCESS_EXISTS);
                Refresh();
                return;
            }
            if (!pool_->Acquire(r.sample_id)) {
                Storage::EditedSampleWriter().Cancel();
                Complete(r, SAMPLE_PROCESS_STALE);
                Refresh();
                return;
            }
            source_lease_ = r.sample_id;
            request_ = r;
            active_ = r.request_id;
            Refresh();
            return;
        }
        auto meta = source->payload.meta;
        // Effective zone region belongs to this candidate, never the shared source.
        if (before.zone.start_frame)
            meta.start_frame = before.zone.start_frame;
        if (before.zone.end_frame)
            meta.end_frame = before.zone.end_frame;
        if (before.zone.loop_start)
            meta.loop_start = before.zone.loop_start;
        if (before.zone.loop_end)
            meta.loop_end = before.zone.loop_end;
        if (before.zone.loop_mode != ZONE_LOOP_INHERIT)
            meta.loop_enabled = before.zone.loop_mode == ZONE_LOOP_FORWARD;
        SamplePool::Record* candidate = nullptr;
        void* destination = nullptr;
        ResidentSampleRender::Plan plan;
        if (!ResidentSampleRender::ResolvePlan(r.op, meta, plan)) {
            Complete(r, SAMPLE_PROCESS_INVALID);
            Refresh();
            return;
        }
        void* scratch = nullptr;
        if (pool_->AdmitTransient(&candidate) != SamplePool::Admit::Ok) {
            Complete(r, SAMPLE_PROCESS_NO_MEMORY);
            Refresh();
            return;
        }
        candidate_ = candidate->sample_id;
        if (!memory_->alloc(plan.bytes, &candidate->payload.handle) ||
            !memory_->ptr(candidate->payload.handle, &destination) ||
            (plan.workspace_bytes && (!memory_->alloc(plan.workspace_bytes, &workspace_) ||
                                      !memory_->ptr(workspace_, &scratch)))) {
            CancelCandidate();
            Complete(r, SAMPLE_PROCESS_NO_MEMORY);
            Refresh();
            return;
        }
        // A lease not taken must not be released later: that would drop
        // another holder's lease and retire the source early.
        if (!pool_->Acquire(r.sample_id)) {
            CancelCandidate();
            Complete(r, SAMPLE_PROCESS_STALE);
            Refresh();
            return;
        }
        source_lease_ = r.sample_id;
        if (!render_.Begin(plan,
                           static_cast<const int16_t*>(raw),
                           static_cast<int16_t*>(destination),
                           static_cast<float*>(scratch))) {
            CancelCandidate();
            ReleaseSource();
            Complete(r, SAMPLE_PROCESS_INVALID);
            Refresh();
            return;
        }
        candidate->payload.sample_id = candidate_;
        before_ = before;
        request_ = r;
        active_ = r.request_id;
        Refresh();
    }
    void Pump() {
        using namespace Protocol;
        if (!Busy()) {
            if (undo_source_) {
                SampleEditBinding current;
                if (!bindings_.read(
                        undo_target_.voice, undo_target_.voice_id, undo_target_.zone, current) ||
                    current.epoch != undo_before_.epoch ||
                    (current.zone.sample_id != undo_result_ &&
                     current.zone.sample_id != undo_before_.zone.sample_id))
                    ClearUndo();
            }
            return;
        }
        if (Saving()) {
            Storage::EditedSampleWriter().Pump();
            if (Storage::EditedSampleWriter().Busy())
                return;
            if (Storage::EditedSampleWriter().Error() != REC_OK) {
                Finish(Storage::EditedSampleWriter().Error() == REC_EXISTS ? SAMPLE_PROCESS_EXISTS
                                                                           : SAMPLE_PROCESS_IO);
                return;
            }
            if (!pool_->BindPath(request_.sample_id, Storage::EditedSampleWriter().Path())) {
                Finish(SAMPLE_PROCESS_STALE);
                return;
            }
            MarkChanged(request_, request_.sample_id);
            Finish(SAMPLE_PROCESS_OK);
            return;
        }
        render_.Pump();
        if (render_.Busy())
            return;
        auto* candidate = pool_->Find(candidate_);
        if (!candidate) {
            Finish(SAMPLE_PROCESS_STALE);
            return;
        }
        const auto meta = render_.Metadata();
        const auto handle = candidate->payload.handle;
        ResidentSampleInfo resident{candidate_,
                                    meta.total_frames * meta.channels * 2u,
                                    meta.sample_rate,
                                    meta.total_frames,
                                    meta.channels,
                                    16};
        FillLoadedSample(candidate->payload, candidate_, "", resident, handle);
        candidate->payload.meta = meta;
        candidate->payload.meta.sample_id = candidate_;
        candidate->payload.meta.flags = SAMPLE_META_RESIDENT;
        NameCopy(candidate->payload.meta.name,
                 sizeof(candidate->payload.meta.name),
                 pool_->Find(before_.zone.sample_id),
                 request_.op);
        auto replacement = before_.zone;
        replacement.sample_id = candidate_;
        replacement.start_frame = replacement.end_frame = replacement.loop_start =
            replacement.loop_end = 0;
        replacement.loop_mode = ZONE_LOOP_INHERIT;
        if (!bindings_.replace(*pool_,
                               request_.voice,
                               request_.voice_id,
                               request_.zone,
                               before_,
                               replacement,
                               true)) {
            CancelCandidate();
            Finish(SAMPLE_PROCESS_STALE);
            return;
        }
        ClearUndo();
        // Transfer the job's source lease into the Undo record without releasing it.
        undo_source_ = source_lease_;
        source_lease_ = 0;
        undo_before_ = before_;
        undo_after_ = replacement;
        undo_target_ = request_;
        undo_result_ = candidate_;
        // The bound copy needs no lease; a swap to the original takes one.
        paired_ = true;
        Unretire(undo_source_);
        MarkChanged(request_, candidate_);
        candidate_ = 0;
        Finish(SAMPLE_PROCESS_OK);
    }

   private:
    static bool SameTarget(const Protocol::SampleProcessOpMessage& a,
                           const Protocol::SampleProcessOpMessage& b) {
        return a.voice == b.voice && a.voice_id == b.voice_id && a.zone == b.zone;
    }
    bool CanUndo(const Protocol::SampleProcessOpMessage& r,
                 const SampleEditBinding& current) const {
        return undo_source_ && SameTarget(r, undo_target_) && current.epoch == undo_before_.epoch &&
               (current.zone.sample_id == undo_result_ ||
                current.zone.sample_id == undo_before_.zone.sample_id) &&
               pool_->Find(undo_source_) && pool_->Find(undo_result_);
    }
    bool CanSwap(const Protocol::SampleProcessOpMessage& r,
                 const SampleEditBinding& current) const {
        return paired_ && CanUndo(r, current);
    }
    uint8_t AbState(const SampleEditBinding& current) const {
        if (!CanSwap(query_, current))
            return Protocol::SAMPLE_PROCESS_AB_NONE;
        return current.zone.sample_id == undo_result_ ? Protocol::SAMPLE_PROCESS_AB_PROCESSED
                                                      : Protocol::SAMPLE_PROCESS_AB_ORIGINAL;
    }
    // A record still owned by a Voice is not garbage: keep it off the collector.
    void Unretire(uint16_t sample) {
        auto* r = pool_->Find(sample);
        if (r && (r->leases || r->voice_owners.Any()))
            r->retired = false;
    }
    void ReleaseKept(uint16_t sample) {
        pool_->ReleaseLease(sample);
        Unretire(sample);
    }
    void ClearUndo() {
        if (undo_source_)
            ReleaseKept(undo_source_);
        if (copy_leased_)
            ReleaseKept(undo_result_);
        undo_source_ = undo_result_ = 0;
        paired_ = copy_leased_ = false;
    }
    // "<source name> <operation>", so a saved copy and its original are told apart.
    static void NameCopy(char* out, size_t size, const SamplePool::Record* source, uint8_t op) {
        using namespace Protocol;
        const char* tag = "edit";
        switch (op) {
            case SAMPLE_PROCESS_NORMALIZE:
                tag = "norm";
                break;
            case SAMPLE_PROCESS_REVERSE:
                tag = "rev";
                break;
            case SAMPLE_PROCESS_TRIM:
                tag = "trim";
                break;
            case SAMPLE_PROCESS_GAIN:
                tag = "gain";
                break;
            case SAMPLE_PROCESS_FADES:
                tag = "fades";
                break;
            case SAMPLE_PROCESS_EII:
                tag = "EII";
                break;
            case SAMPLE_PROCESS_EMAX:
                tag = "Emax";
                break;
            case SAMPLE_PROCESS_EMAX_10K:
                tag = "Emax 10k";
                break;
            case SAMPLE_PROCESS_EMAX_15K:
                tag = "Emax 15k";
                break;
            case SAMPLE_PROCESS_EMAX_20K:
                tag = "Emax 20k";
                break;
            case SAMPLE_PROCESS_EMAX_31K:
                tag = "Emax 31k";
                break;
            case SAMPLE_PROCESS_EMAX_42K:
                tag = "Emax 42k";
                break;
            case SAMPLE_PROCESS_DSS1:
                tag = "DSS1";
                break;
            case SAMPLE_PROCESS_DSS1_48K:
                tag = "DSS1 48k";
                break;
            case SAMPLE_PROCESS_DSS1_24K:
                tag = "DSS1 24k";
                break;
            case SAMPLE_PROCESS_DSS1_16K:
                tag = "DSS1 16k";
                break;
            case SAMPLE_PROCESS_DSS1_10:
                tag = "DSS1 10b";
                break;
            case SAMPLE_PROCESS_DSS1_8:
                tag = "DSS1 8b";
                break;
            case SAMPLE_PROCESS_DSS1_7:
                tag = "DSS1 7b";
                break;
            case SAMPLE_PROCESS_DSS1_6:
                tag = "DSS1 6b";
                break;
            case SAMPLE_PROCESS_MIRAGE:
                tag = "Mirage";
                break;
            default:
                break;
        }
        char stem[sizeof(SampleMetadata::name)] = "Sample";
        if (source && source->payload.meta.name[0]) {
            const char* name = source->payload.meta.name;
            for (const char* c = name; *c; ++c)
                if (*c == '/' || *c == ':')
                    name = c + 1;
            std::snprintf(stem, sizeof(stem), "%s", name[0] ? name : "Sample");
            const size_t len = std::strlen(stem);
            if (len > 4 &&
                (!std::strcmp(stem + len - 4, ".wav") || !std::strcmp(stem + len - 4, ".WAV")))
                stem[len - 4] = 0;
        }
        const size_t room = size > std::strlen(tag) + 2 ? size - std::strlen(tag) - 2 : 0;
        std::snprintf(out, size, "%.*s %s", static_cast<int>(room), stem, tag);
    }
    void ReleaseSource() {
        if (source_lease_)
            pool_->ReleaseLease(source_lease_);
        source_lease_ = 0;
    }
    void FreeWorkspace() {
        if (workspace_.len)
            memory_->release(&workspace_);
    }
    void CancelCandidate() {
        FreeWorkspace();
        if (auto* r = pool_->Find(candidate_)) {
            // Free the PCM only once the record is gone: a record Remove()
            // refuses still points at it.
            wxsamp_t handle = r->payload.handle;
            if (pool_->Remove(candidate_) && handle.len)
                memory_->release(&handle);
        }
        candidate_ = 0;
    }
    void MarkChanged(const Protocol::SampleProcessOpMessage& r, uint16_t sample) {
        changed_ = true;
        changed_voice_ = r.voice;
        changed_sample_ = sample;
    }
    void Complete(const Protocol::SampleProcessOpMessage& r, uint8_t error) {
        status_.completed_request_id = r.request_id;
        status_.completed_op = r.op;
        status_.error = error;
    }
    void Finish(uint8_t error) {
        FreeWorkspace();
        Complete(request_, error);
        ReleaseSource();
        active_ = 0;
        pending_ = true;
        Refresh();
    }
    void Refresh() {
        status_.request_id = query_.request_id;
        status_.voice = query_.voice;
        status_.voice_id = query_.voice_id;
        status_.zone = query_.zone;
        status_.active_request_id = active_;
        status_.busy = Busy();
        status_.progress =
            Busy() ? (Saving() ? Storage::EditedSampleWriter().Progress() : render_.Progress())
                   : 100;
        SampleEditBinding current;
        const bool valid = bindings_.read(query_.voice, query_.voice_id, query_.zone, current);
        status_.sample_id = valid ? current.zone.sample_id : 0;
        status_.revision = valid ? current.revision : 0;
        status_.undo = valid && CanUndo(query_, current);
        status_.ab = valid ? AbState(current) : Protocol::SAMPLE_PROCESS_AB_NONE;
        auto* r = pool_->Find(status_.sample_id);
        status_.unsaved = r && !r->payload.path[0];
    }
    SamplePool* pool_ = nullptr;
    SampleMemMgr* memory_ = nullptr;
    SampleEditBindings bindings_;
    ResidentSampleRender render_;
    SampleEditBinding before_, undo_before_;
    Zone undo_after_{};
    Protocol::SampleProcessOpMessage request_, query_, undo_target_;
    Protocol::SampleProcessStatusMessage status_;
    wxsamp_t workspace_{};
    uint32_t active_ = 0;
    uint16_t candidate_ = 0, source_lease_ = 0, undo_source_ = 0, undo_result_ = 0,
             changed_sample_ = 0;
    uint8_t changed_voice_ = 0;
    bool pending_ = false, changed_ = false, paired_ = false, copy_leased_ = false;
};
}  // namespace WaveX::AudioEngine
