#ifndef BRISA_EXPLORER_SEARCH_HPP
#define BRISA_EXPLORER_SEARCH_HPP

#include "base.hpp"
#include "fs_model.hpp"
#include "loop.hpp"

#include <dirent.h>
#include <stddef.h>
#include <stdint.h>

namespace explorer {

/* Case-insensitive substring or glob (*, ?) matcher for file/folder names.
 * If query contains '*' or '?', matches the full name against the glob pattern;
 * otherwise matches case-insensitively as a substring. Empty query matches everything.
 */
bool match_name_query(const char *name, const char *query);

/* Filters an already-loaded directory listing with zero extra disk I/O. */
void filter_entries(const ui::Vec<FileEntry> &entries, const char *query,
                    ui::Vec<FileEntry> *out);

/* Same as filter_entries, but outputs matching indices into entries (avoids copying structs). */
void filter_entry_indices(const ui::Vec<FileEntry> &entries, const char *query,
                          ui::Vec<size_t> *out_indices);

struct SearchResult {
    FileEntry entry;
    ui::String rel_path;
};

/* Cancellable, non-blocking incremental recursive subtree search pumped via ui::EventLoop. */
class RecursiveSearch {
  public:
    static constexpr size_t DEFAULT_BATCH_SIZE = 64;
    static constexpr size_t DEFAULT_MAX_RESULTS = 2000;
    static constexpr uint32_t DEFAULT_MAX_DEPTH = 16;

    RecursiveSearch();
    ~RecursiveSearch();

    RecursiveSearch(const RecursiveSearch &) = delete;
    RecursiveSearch &operator=(const RecursiveSearch &) = delete;

    void set_max_results(size_t n) { max_results_ = n > 0 ? n : 1; }
    void set_max_depth(uint32_t d) { max_depth_ = d; }
    void set_batch_size(size_t n) { batch_size_ = n > 0 ? n : 1; }

    /* Starts a new recursive search (cancels any active search). If loop != nullptr, schedules
     * non-blocking post_idle batches automatically until finished or cancelled.
     */
    bool start(const char *root_dir, const char *query, bool show_hidden,
               ui::EventLoop *loop = nullptr);

    /* Cancels the active search immediately and closes open directory handles. */
    void cancel();

    /* Processes up to max_entries dirents. Returns true if more work remains. */
    bool step_batch(size_t max_entries = 0);

    bool running() const { return running_; }
    bool finished() const { return finished_; }
    bool truncated() const { return truncated_; }
    size_t scanned_count() const { return scanned_; }
    const ui::String &root_dir() const { return root_dir_; }
    const ui::String &query() const { return query_; }
    const ui::Vec<SearchResult> &results() const { return results_; }

    ui::Callback<void(size_t new_matches)> on_batch;
    ui::Callback<void(bool cancelled)> on_done;

  private:
    struct PendingDir {
        ui::String abs_path;
        ui::String rel_prefix;
        uint32_t depth = 0;
    };

    void schedule_next_batch();
    void close_active_dir();
    static bool should_skip_virtual_dir(const char *abs_path);

    ui::EventLoop *loop_;
    ui::String root_dir_;
    ui::String query_;
    bool show_hidden_;
    bool running_;
    bool finished_;
    bool truncated_;
    uint64_t generation_;
    size_t scanned_;
    size_t batch_size_;
    size_t max_results_;
    uint32_t max_depth_;

    ui::Vec<PendingDir> queue_;
    DIR *active_dir_;
    PendingDir active_meta_;
    ui::Vec<SearchResult> results_;
};

} // namespace explorer

#endif
