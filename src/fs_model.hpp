#ifndef BRISA_EXPLORER_FS_MODEL_HPP
#define BRISA_EXPLORER_FS_MODEL_HPP

#include "base.hpp"

#include <stdint.h>

namespace explorer {

enum class SortField : uint8_t {
    Name = 0,
    Size = 1,
    Type = 2,
    Modified = 3,
};

enum class SortOrder : uint8_t {
    Ascending = 0,
    Descending = 1,
};

struct FileEntry {
    ui::String name;
    ui::String full_path;
    ui::String ext;
    bool is_dir = false;
    bool is_symlink = false;
    bool is_hidden = false;
    bool is_parent = false; /* synthetic ".." row added by FilePane, never on disk */
    uint64_t size = 0;
    int64_t mtime = 0;
    uint32_t mode = 0;
};

struct BreadcrumbPart {
    ui::String label;
    ui::String path;
};

/* Reads directory entries (skipping "." and "..") and populates metadata via lstat/stat. */
bool read_directory(const char *path, bool show_hidden, ui::Vec<FileEntry> *out,
                    ui::String *out_err = nullptr);

/* Sorts entries in place (directories always first, then by field/order). */
void sort_entries(ui::Vec<FileEntry> &entries, SortField field, SortOrder order);

/* Human-readable file size ("--" for directories, "B", "KiB", "MiB", "GiB", "TiB"). */
ui::String format_size(uint64_t bytes, bool is_dir);

/* Formats Unix epoch seconds as "YYYY-MM-DD HH:MM" in local time. */
ui::String format_mtime(int64_t mtime);

/* Path utilities. */
ui::String normalize_path(const char *path);
ui::String join_path(const char *dir, const char *name);
ui::String parent_path(const char *path);
void split_breadcrumbs(const char *path, ui::Vec<BreadcrumbPart> *out);

} // namespace explorer

#endif