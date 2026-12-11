#ifndef BRISA_EXPLORER_TRASH_HPP
#define BRISA_EXPLORER_TRASH_HPP

#include "base.hpp"

#include <stdint.h>

namespace explorer {

struct TrashItem {
    ui::String trash_id;
    ui::String original_path;
    ui::String deletion_date;
    ui::String files_path;
    ui::String info_path;
    bool is_dir = false;
    uint64_t size = 0;
};

/* Creates directory and missing parent directories (like mkdir -p). */
bool mkdir_p(const char *path, uint32_t mode = 0755, ui::String *out_err = nullptr);

/* Recursively copies a file, symlink, or directory from src to dst. */
bool copy_recursive(const char *src, const char *dst, ui::String *out_err = nullptr);

/* Recursively removes a file, symlink, or directory tree. */
bool remove_recursive(const char *path, ui::String *out_err = nullptr);

/* Moves src to dst via rename(), falling back to copy_recursive + remove_recursive on EXDEV. */
bool move_path(const char *src, const char *dst, ui::String *out_err = nullptr);

/* Percent-encodes/decodes paths per FreeDesktop Trash .trashinfo specification. */
ui::String trash_percent_encode(const char *path);
ui::String trash_percent_decode(const char *encoded);

/* XDG-style Trash manager ($HOME/.local/share/Trash with /tmp/.brisa-trash fallback). */
class TrashManager {
  public:
    explicit TrashManager(const char *override_root = nullptr);

    static ui::String default_root();

    const ui::String &root_dir() const { return root_; }
    ui::String files_dir() const;
    ui::String info_dir() const;

    bool ensure_dirs(ui::String *out_err = nullptr) const;
    bool is_inside_trash(const char *path) const;

    bool move_to_trash(const char *src_path, ui::String *out_trash_id = nullptr,
                       ui::String *out_err = nullptr) const;
    bool list_items(ui::Vec<TrashItem> *out) const;
    bool restore_item(const char *trash_id, ui::String *out_restored_path = nullptr,
                      ui::String *out_err = nullptr) const;
    bool delete_permanently(const char *trash_id, ui::String *out_err = nullptr) const;
    bool empty_trash(ui::String *out_err = nullptr) const;

  private:
    bool read_trashinfo(const char *info_path, ui::String *out_orig_path,
                        ui::String *out_date) const;
    ui::String allocate_trash_id(const char *base_name) const;

    ui::String root_;
};

} // namespace explorer

#endif
