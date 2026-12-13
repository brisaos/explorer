#ifndef BRISA_EXPLORER_ASSOC_HPP
#define BRISA_EXPLORER_ASSOC_HPP

#include "base.hpp"

#include <stddef.h>

namespace explorer {

/* Parsed metadata from a BrisaOS .app descriptor file. */
struct AppEntry {
    ui::String id;
    ui::String name;
    ui::String name_es;
    ui::String icon_name;
    ui::String exec_cmd;
    ui::String app_id;
    ui::String category;
    ui::Vec<ui::String> mime_types;
    ui::Vec<ui::String> extensions;
    bool no_display = false;

    const char *localized_name(const char *lang_code) const;
    bool handles_extension(const char *ext) const;
    bool handles_mime(const char *mime) const;

    /* Expands %f/%u placeholders with a POSIX single-quoted file_path. */
    ui::String format_exec(const char *file_path = nullptr,
                           bool append_if_no_placeholder = false) const;
};

/* POSIX single-quote escapes a path/argument for /bin/sh -c. */
ui::String shell_quote_arg(const char *s);

/* Returns a best-effort MIME type for a lowercase file extension (or nullptr if unknown). */
const char *mime_for_extension(const char *ext);

/* Loads .app descriptors from /usr/share/apps (and user overrides) to resolve and launch files. */
class AppAssociations {
  public:
    AppAssociations() = default;

    void clear() {
        apps_.clear();
        overrides_.clear();
    }
    size_t count() const { return apps_.size(); }
    const ui::Vec<AppEntry> &apps() const { return apps_; }

    static bool parse_file(const char *path, AppEntry *out);

    size_t load_directory(const char *dir_path);
    bool load_overrides(const char *settings_conf_path);
    size_t load_defaults();
    void register_app(AppEntry entry);

    const AppEntry *find_by_id(const char *id) const;
    const AppEntry *find_for_extension(const char *ext) const;
    const AppEntry *find_for_mime(const char *mime) const;
    const AppEntry *find_for_file(const char *file_path, bool is_dir = false) const;

    /* Spawns a shell command detached from the explorer process. */
    static bool spawn_command(const char *cmd, const char *cwd = nullptr,
                              ui::String *out_err = nullptr);

    /* Resolves and launches the registered app for file_path. */
    bool launch_file(const char *file_path, bool is_dir = false, ui::String *out_cmd = nullptr,
                     ui::String *out_err = nullptr) const;

    /* Launches the registered terminal emulator (e.g. /bin/bterm) inside dir_path. */
    bool launch_terminal(const char *dir_path, ui::String *out_err = nullptr) const;

  private:
    struct AssocOverride {
        ui::String key;
        ui::String app_id;
    };

    const AppEntry *find_override(const char *mime_or_ext) const;

    ui::Vec<AppEntry> apps_;
    ui::Vec<AssocOverride> overrides_;
};

} // namespace explorer

#endif
