#include "search.hpp"

#include <string.h>
#include <sys/stat.h>

namespace explorer {

namespace {

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool contains_glob_meta(const char *q) {
    for (const char *p = q; *p; p++) {
        if (*p == '*' || *p == '?') {
            return true;
        }
    }
    return false;
}

/* Iterative O(N*M) worst-case glob matcher supporting '*' and '?' (case-insensitive). */
bool match_glob_ci(const char *str, const char *pat) {
    const char *s = str;
    const char *p = pat;
    const char *star_p = nullptr;
    const char *star_s = nullptr;

    while (*s) {
        if (*p == '*') {
            star_p = p++;
            star_s = s;
        } else if (*p == '?' || ascii_lower(*p) == ascii_lower(*s)) {
            p++;
            s++;
        } else if (star_p) {
            p = star_p + 1;
            s = ++star_s;
        } else {
            return false;
        }
    }
    while (*p == '*') {
        p++;
    }
    return *p == '\0';
}

bool contains_ci(const char *haystack, const char *needle) {
    if (!needle || !needle[0]) return true;
    if (!haystack) return false;
    size_t nlen = strlen(needle);
    for (const char *h = haystack; *h; h++) {
        size_t i = 0;
        while (i < nlen && h[i] && ascii_lower(h[i]) == ascii_lower(needle[i])) {
            i++;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

ui::String ext_of_name(const char *name, bool is_dir) {
    if (!name || is_dir) return ui::String();
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name || dot[1] == '\0') return ui::String();
    ui::String out;
    for (const char *p = dot + 1; *p; p++) {
        out.push_back(ascii_lower(*p));
    }
    return out;
}

} // namespace

bool match_name_query(const char *name, const char *query) {
    if (!query || !query[0]) {
        return true;
    }
    if (!name) {
        return false;
    }
    while (*query == ' ' || *query == '\t') query++;
    size_t qlen = strlen(query);
    while (qlen > 0 && (query[qlen - 1] == ' ' || query[qlen - 1] == '\t')) {
        qlen--;
    }
    if (qlen == 0) {
        return true;
    }
    ui::String trimmed(query, qlen);
    if (contains_glob_meta(trimmed.c_str())) {
        return match_glob_ci(name, trimmed.c_str());
    }
    return contains_ci(name, trimmed.c_str());
}

void filter_entries(const ui::Vec<FileEntry> &entries, const char *query,
                    ui::Vec<FileEntry> *out) {
    if (!out) return;
    out->clear();
    for (size_t i = 0; i < entries.size(); i++) {
        if (match_name_query(entries[i].name.c_str(), query)) {
            out->push_back(entries[i]);
        }
    }
}

void filter_entry_indices(const ui::Vec<FileEntry> &entries, const char *query,
                          ui::Vec<size_t> *out_indices) {
    if (!out_indices) return;
    out_indices->clear();
    for (size_t i = 0; i < entries.size(); i++) {
        if (match_name_query(entries[i].name.c_str(), query)) {
            out_indices->push_back(i);
        }
    }
}

/* ---------------- RecursiveSearch ---------------- */

RecursiveSearch::RecursiveSearch()
    : loop_(nullptr),
      show_hidden_(false),
      running_(false),
      finished_(false),
      truncated_(false),
      generation_(0),
      scanned_(0),
      batch_size_(DEFAULT_BATCH_SIZE),
      max_results_(DEFAULT_MAX_RESULTS),
      max_depth_(DEFAULT_MAX_DEPTH),
      active_dir_(nullptr) {}

RecursiveSearch::~RecursiveSearch() {
    cancel();
}

void RecursiveSearch::close_active_dir() {
    if (active_dir_) {
        closedir(active_dir_);
        active_dir_ = nullptr;
    }
}

bool RecursiveSearch::should_skip_virtual_dir(const char *abs_path) {
    return strcmp(abs_path, "/proc") == 0 || strcmp(abs_path, "/sys") == 0 ||
           strcmp(abs_path, "/dev") == 0;
}

bool RecursiveSearch::start(const char *root_dir, const char *query, bool show_hidden,
                            ui::EventLoop *loop) {
    cancel();
    results_.clear();
    scanned_ = 0;
    finished_ = false;
    truncated_ = false;
    show_hidden_ = show_hidden;
    loop_ = loop;
    root_dir_ = normalize_path(root_dir);
    query_ = query ? query : "";

    struct stat st;
    if (stat(root_dir_.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        finished_ = true;
        return false;
    }

    PendingDir root;
    root.abs_path = root_dir_;
    root.rel_prefix = "";
    root.depth = 0;
    queue_.push_back(ui::move(root));

    running_ = true;
    generation_++;
    if (loop_) {
        schedule_next_batch();
    }
    return true;
}

void RecursiveSearch::cancel() {
    bool was_running = running_;
    running_ = false;
    generation_++;
    close_active_dir();
    queue_.clear();
    loop_ = nullptr;
    if (was_running) {
        finished_ = true;
        if (on_done) {
            on_done(true);
        }
    }
}

void RecursiveSearch::schedule_next_batch() {
    if (!loop_ || !running_) return;
    uint64_t expected_gen = generation_;
    loop_->post_idle([this, expected_gen]() {
        if (!running_ || generation_ != expected_gen) {
            return;
        }
        if (step_batch(batch_size_)) {
            schedule_next_batch();
        }
    });
}

bool RecursiveSearch::step_batch(size_t max_entries) {
    if (!running_) {
        return false;
    }
    size_t budget = max_entries > 0 ? max_entries : batch_size_;
    size_t processed = 0;
    size_t new_matches = 0;

    while (processed < budget && running_) {
        if (!active_dir_) {
            if (queue_.empty()) {
                running_ = false;
                finished_ = true;
                break;
            }
            active_meta_ = ui::move(queue_[0]);
            queue_.erase(0);
            active_dir_ = opendir(active_meta_.abs_path.c_str());
            if (!active_dir_) {
                continue;
            }
        }

        struct dirent *ent = readdir(active_dir_);
        if (!ent) {
            close_active_dir();
            continue;
        }

        const char *name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            continue;
        }
        bool hidden = (name[0] == '.');
        if (!show_hidden_ && hidden) {
            continue;
        }

        processed++;
        scanned_++;

        ui::String abs_child = join_path(active_meta_.abs_path.c_str(), name);
        struct stat lst;
        if (lstat(abs_child.c_str(), &lst) != 0) {
            continue;
        }

        bool is_sym = S_ISLNK(lst.st_mode);
        bool is_dir = S_ISDIR(lst.st_mode);
        ui::String rel_child;
        if (!active_meta_.rel_prefix.empty()) {
            rel_child = active_meta_.rel_prefix;
            rel_child.push_back('/');
            rel_child.append(name);
        } else {
            rel_child = name;
        }

        /* Enqueue real (non-symlink) subdirectories within max_depth, skipping virtual mounts. */
        if (is_dir && !is_sym && active_meta_.depth < max_depth_ &&
            !(root_dir_ == "/" && should_skip_virtual_dir(abs_child.c_str()))) {
            PendingDir sub;
            sub.abs_path = abs_child;
            sub.rel_prefix = rel_child;
            sub.depth = active_meta_.depth + 1;
            queue_.push_back(ui::move(sub));
        }

        if (match_name_query(name, query_.c_str())) {
            SearchResult sr;
            sr.entry.name = name;
            sr.entry.full_path = ui::move(abs_child);
            sr.entry.ext = ext_of_name(name, is_dir);
            sr.entry.is_dir = is_dir;
            sr.entry.is_symlink = is_sym;
            sr.entry.is_hidden = hidden;
            sr.entry.size = is_dir ? 0 : static_cast<uint64_t>(lst.st_size >= 0 ? lst.st_size : 0);
            sr.entry.mtime = static_cast<int64_t>(lst.st_mtime);
            sr.entry.mode = static_cast<uint32_t>(lst.st_mode);
            sr.rel_path = ui::move(rel_child);
            results_.push_back(ui::move(sr));
            new_matches++;

            if (results_.size() >= max_results_) {
                truncated_ = true;
                running_ = false;
                finished_ = true;
                close_active_dir();
                queue_.clear();
                break;
            }
        }
    }

    if (new_matches > 0 && on_batch) {
        on_batch(new_matches);
    }
    if (!running_) {
        if (on_done) {
            on_done(false);
        }
        return false;
    }
    return true;
}

} // namespace explorer
