#ifndef BRISA_EXPLORER_DRIVES_HPP
#define BRISA_EXPLORER_DRIVES_HPP

#include "base.hpp"

#include <stdint.h>

namespace explorer {

struct DriveInfo {
    ui::String name;
    ui::String device;
    ui::String mount_point;
    ui::String fs_type;
    bool removable = false;
    bool read_only = false;
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    uint64_t used_bytes = 0;

    float usage_ratio() const {
        if (total_bytes == 0) return 0.0f;
        float r = static_cast<float>(used_bytes) / static_cast<float>(total_bytes);
        return ui::clamp(r, 0.0f, 1.0f);
    }
};

/* Unescapes Linux /proc/mounts octal escapes (e.g. \040 -> space, \134 -> backslash). */
ui::String unescape_mount_field(const char *raw);

/* Discovers root and mounted/removable drives from /proc/mounts (overrideable for tests). */
bool list_drives(ui::Vec<DriveInfo> *out, const char *mounts_path = "/proc/mounts",
                 const char *media_dir = "/media", bool query_statvfs = true);

/* Queries filesystem capacity for path via statvfs(). */
bool query_disk_space(const char *path, uint64_t *out_total, uint64_t *out_free,
                      uint64_t *out_used = nullptr);

/* Safely unmounts a removable drive under media_dir (refuses system mounts like "/"). */
bool unmount_drive(const char *mount_point, ui::String *out_err = nullptr,
                   const char *media_dir = "/media");

} // namespace explorer

#endif
