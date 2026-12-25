#pragma once

#include "apps/radio/radio_player.h"
#include "apps/podcast/podcast_catalog.h"
#include <algorithm>

namespace podcast {

// Legacy bookmarks without the high bit refer to the primary stream.
inline constexpr uint32_t kBackupBookmark = uint32_t{1} << 31;
// Podcast bookmark offset of a finished episode (the audiobook's kFinished has
// the same value). Never a byte position; older builds stored 0 instead.
inline constexpr uint32_t kFinishedBookmark = kBackupBookmark - 1;

// Newest-first shows can keep old episodes pinned above the most recent one.
// Counts those heading page 1; at least one episode always follows them.
inline unsigned pinned_count(const Page &page, unsigned page_number) {
    if (page.order != PageOrder::NewestFirst || page_number != 1) return 0;
    unsigned newest = 0;
    for (unsigned i = 1; i < page.count; ++i) {
        if (page.episodes[i].created > page.episodes[newest].created) newest = i;
    }
    // Episodes uploaded in one batch may be listed the other way round.
    constexpr uint32_t kBatchSeconds = 7 * 86400;
    unsigned pinned = 0;
    while (pinned < newest && page.episodes[pinned].created &&
           page.episodes[newest].created - page.episodes[pinned].created > kBatchSeconds) ++pinned;
    return pinned;
}

// Listening continues with the next newer episode after a finished one, and only
// ever towards newer ones: falling back would alternate between two heard episodes.
enum class AfterFinished : uint8_t {
    Here, PreviousPage, NextPage,
    Latest,   // nothing newer can be played
    Unknown,  // no list order, or a pinned episode: ask rather than guess
};
struct NextEpisode {
    AfterFinished where;
    unsigned index;  // valid for Here
};

// `finished` is its index on the page, or page.count when it is on the
// neighbouring page this one was reached from.
inline NextEpisode next_after_finished(const Page &page, unsigned finished, unsigned page_number) {
    if (page.order == PageOrder::NewestFirst) {  // newer episodes are above
        const unsigned top = pinned_count(page, page_number);
        if (finished < top) return {AfterFinished::Unknown, 0};
        for (unsigned i = std::min(finished, page.count); i-- > top;) {
            if (page.episodes[i].playable()) return {AfterFinished::Here, i};
        }
        return {page_number > 1 ? AfterFinished::PreviousPage : AfterFinished::Latest, 0};
    }
    if (page.order == PageOrder::OldestFirst) {
        for (unsigned i = finished < page.count ? finished + 1 : 0; i < page.count; ++i) {
            if (page.episodes[i].playable()) return {AfterFinished::Here, i};
        }
        const bool more = page.total ? page_number * kPageSize < page.total : page.count == kPageSize;
        return {more ? AfterFinished::NextPage : AfterFinished::Latest, 0};
    }
    return {AfterFinished::Unknown, 0};
}

struct EpisodeResume {
    bool backup = false;
    uint32_t saved_offset = 0;
    bool other_tried = false;
    bool converted = false;
    bool from_start = false;

    static EpisodeResume from_bookmark(uint32_t stored, const Episode &episode) {
        EpisodeResume resume{(stored & kBackupBookmark) != 0, stored & ~kBackupBookmark};
        if (!resume.backup && !episode.url && episode.backup_url) {
            // Older versions stored a lone 32K file as primary. Its untagged
            // offset may already be in 32K bytes.
            resume.backup = resume.other_tried = true;
            resume.converted = resume.saved_offset != 0;
        } else if (resume.backup && !episode.backup_url) {
            resume.switch_encoding();
        }
        return resume;
    }

    uint32_t start_offset() const {
        constexpr uint32_t rewind_bytes = 16000;
        return !from_start && saved_offset > rewind_bytes ? saved_offset - rewind_bytes : 0;
    }

    bool start(const Episode &episode) const {
        const auto &url = backup ? episode.backup_url : episode.url;
        return url && radio_player_play_episode(url.get(), start_offset());
    }

    bool recover(const Episode &episode, const EpisodePlayback &playback) {
        if (playback.state != RadioPlaybackState::Error) return false;
        auto next = *this;
        if (!other_tried && (backup ? episode.url : episode.backup_url)) {
            next.saved_offset = std::max(saved_offset, playback.offset);
            next.switch_encoding();
        } else if (converted && start_offset() && playback.offset <= start_offset()) {
            // Nominal bitrates only approximate a position in a different file.
            next.from_start = true;
        } else return false;
        if (!next.start(episode)) return false;
        *this = next;
        return true;
    }

    bool advances_bookmark(const EpisodePlayback &playback) const {
        // The player initially reports the requested offset before producing audio.
        // Keep the saved position through reconnects and replay of the rewind window.
        return playback.state == RadioPlaybackState::Finished || playback.offset > saved_offset;
    }

private:
    void switch_encoding() {
        backup = !backup;
        // The catalog names the streams by their nominal 64/32 kbps rates.
        saved_offset = backup ? saved_offset / 2 :
            std::min<uint32_t>(saved_offset, (kBackupBookmark - 1) / 2) * 2;
        converted = saved_offset != 0;
        other_tried = true;
    }
};

} // namespace podcast
