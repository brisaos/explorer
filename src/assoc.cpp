#include "assoc.hpp"

#include "fs_model.hpp"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace explorer {

namespace {

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool ascii_ieq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (ascii_lower(*a) != ascii_lower(*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

ui::String normalize_ext(const char *ext) {
    if (!ext) return ui::String();
    while (*ext == '.' || is_space(*ext)) ext++;
    ui::String out;
    while (*ext && !is_space(*ext)) {
        out.push_back(ascii_lower(*ext));
        ext++;
    }
    return out;
}

void split_list(const char *raw, bool as_ext, ui::Vec<ui::String> *out) {
    if (!raw || !out) return;
    const char *p = raw;
    while (*p) {
        while (*p && (*p == ',' || *p == ';' || is_space(*p))) p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ',' && *p != ';') p++;
        const char *end = p;
        while (end > start && is_space(end[-1])) end--;
        if (end > start) {
            ui::String tok(start, static_cast<size_t>(end - start));
            if (as_ext) {
                tok = normalize_ext(tok.c_str());
            } else {
                ui::String lower;
                for (size_t i = 0; i < tok.size(); i++) {
                    lower.push_back(ascii_lower(tok[i]));
                }
                tok = ui::move(lower);
            }
            if (!tok.empty()) {
                out->push_back(ui::move(tok));
            }
        }
    }
}

bool parse_bool(const char *s) {
    return s && (ascii_ieq(s, "true") || strcmp(s, "1") == 0 || ascii_ieq(s, "yes"));
}

void sort_strings(ui::Vec<ui::String> &v) {
    for (size_t i = 1; i < v.size(); i++) {
        ui::String key = ui::move(v[i]);
        size_t j = i;
        while (j > 0 && strcmp(key.c_str(), v[j - 1].c_str()) < 0) {
            v[j] = ui::move(v[j - 1]);
            j--;
        }
        v[j] = ui::move(key);
    }
}

ui::String file_extension_of(const char *path) {
    if (!path) return ui::String();
    const char *slash = strrchr(path, '/');
    const char *base = slash ? (slash + 1) : path;
    const char *dot = strrchr(base, '.');
    if (!dot || dot == base || dot[1] == '\0') {
        return ui::String();
    }
    return normalize_ext(dot + 1);
}

ui::String assoc_override_key(const char *mime_or_ext) {
    ui::String out("assoc.");
    if (!mime_or_ext) return out;
    for (size_t i = 0; mime_or_ext[i]; i++) {
        char c = ascii_lower(mime_or_ext[i]);
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        out.push_back(ok ? c : '_');
    }
    return out;
}

} // namespace

ui::String shell_quote_arg(const char *s) {
    ui::String out("'");
    if (s) {
        for (const char *p = s; *p; p++) {
            if (*p == '\'') {
                out.append("'\\''");
            } else {
                out.push_back(*p);
            }
        }
    }
    out.push_back('\'');
    return out;
}

const char *mime_for_extension(const char *ext) {
    if (!ext || !ext[0]) return nullptr;
    ui::String e = normalize_ext(ext);
    if (e == "sh") return "application/x-shellscript";
    if (e == "txt" || e == "md" || e == "c" || e == "h" || e == "cpp" || e == "hpp" ||
        e == "conf" || e == "lang" || e == "log" || e == "ini" || e == "json" || e == "cfg" ||
        e == "xml" || e == "yaml" || e == "yml" || e == "makefile") {
        return "text/plain";
    }
    if (e == "png") return "image/png";
    if (e == "jpg" || e == "jpeg") return "image/jpeg";
    if (e == "svg") return "image/svg+xml";
    return nullptr;
}

const char *AppEntry::localized_name(const char *lang_code) const {
    if (lang_code && strncmp(lang_code, "es", 2) == 0 && !name_es.empty()) {
        return name_es.c_str();
    }
    return name.c_str();
}

bool AppEntry::handles_extension(const char *ext) const {
    ui::String norm = normalize_ext(ext);
    if (norm.empty()) return false;
    for (size_t i = 0; i < extensions.size(); i++) {
        if (extensions[i] == norm) return true;
    }
    return false;
}

bool AppEntry::handles_mime(const char *mime) const {
    if (!mime || !mime[0]) return false;
    for (size_t i = 0; i < mime_types.size(); i++) {
        if (ascii_ieq(mime_types[i].c_str(), mime)) return true;
    }
    return false;
}

ui::String AppEntry::format_exec(const char *file_path, bool append_if_no_placeholder) const {
    const char *src = exec_cmd.c_str();
    bool has_file = (file_path && file_path[0] != '\0');
    bool substituted = false;

    ui::String quoted = has_file ? shell_quote_arg(file_path) : ui::String();
    ui::String out;
    for (size_t i = 0; src[i]; i++) {
        if (src[i] == '%' && (src[i + 1] == 'f' || src[i + 1] == 'F' || src[i + 1] == 'u' ||
                              src[i + 1] == 'U')) {
            if (has_file) {
                out.append(quoted);
                substituted = true;
            }
            i++;
            continue;
        }
        out.push_back(src[i]);
    }

    /* Trim trailing whitespace left if placeholder was stripped. */
    while (!out.empty() && is_space(out[out.size() - 1])) {
        out.erase(out.size() - 1, 1);
    }

    if (has_file && !substituted && append_if_no_placeholder && !out.empty()) {
        out.push_back(' ');
        out.append(quoted);
    }
    return out;
}

bool AppAssociations::parse_file(const char *path, AppEntry *out) {
    if (!path || !out) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;

    AppEntry e;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p && is_space(*p)) p++;
        if (*p == '\0' || *p == '#' || *p == '[') continue;

        char *eq = strchr(p, '=');
        if (!eq) continue;

        char *kend = eq;
        while (kend > p && is_space(kend[-1])) kend--;
        char *vstart = eq + 1;
        while (*vstart && is_space(*vstart)) vstart++;
        char *vend = vstart + strlen(vstart);
        while (vend > vstart && is_space(vend[-1])) vend--;
        *vend = '\0';

        ui::String key(p, static_cast<size_t>(kend - p));
        if (key == "id") e.id = vstart;
        else if (key == "name") e.name = vstart;
        else if (key == "name_es") e.name_es = vstart;
        else if (key == "icon") e.icon_name = vstart;
        else if (key == "exec") e.exec_cmd = vstart;
        else if (key == "app_id") e.app_id = vstart;
        else if (key == "category") e.category = vstart;
        else if (key == "mime_types") split_list(vstart, false, &e.mime_types);
        else if (key == "extensions") split_list(vstart, true, &e.extensions);
        else if (key == "no_display") e.no_display = parse_bool(vstart);
    }
    fclose(f);

    if (e.id.empty() || e.name.empty() || e.exec_cmd.empty()) {
        return false;
    }
    *out = ui::move(e);
    return true;
}

void AppAssociations::register_app(AppEntry entry) {
    for (size_t i = 0; i < apps_.size(); i++) {
        if (apps_[i].id == entry.id) {
            apps_[i] = ui::move(entry);
            return;
        }
    }
    apps_.push_back(ui::move(entry));
}

size_t AppAssociations::load_directory(const char *dir_path) {
    if (!dir_path || !dir_path[0]) return 0;
    DIR *d = opendir(dir_path);
    if (!d) return 0;

    ui::Vec<ui::String> files;
    struct dirent *ent = nullptr;
    while ((ent = readdir(d)) != nullptr) {
        ui::String name(ent->d_name);
        if (name.ends_with(".app")) {
            files.push_back(ui::move(name));
        }
    }
    closedir(d);

    sort_strings(files);
    size_t loaded = 0;
    for (size_t i = 0; i < files.size(); i++) {
        ui::String full = join_path(dir_path, files[i].c_str());
        AppEntry e;
        if (parse_file(full.c_str(), &e)) {
            register_app(ui::move(e));
            loaded++;
        }
    }
    return loaded;
}

size_t AppAssociations::load_defaults() {
    clear();
    size_t n = load_directory("/usr/share/apps");
    if (n == 0) {
        n += load_directory("share/apps");
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        ui::String user_dir = join_path(home, ".local/share/apps");
        n += load_directory(user_dir.c_str());
    }
    const char *env_conf = getenv("BRISA_SETTINGS_CONF");
    if (env_conf && env_conf[0]) {
        load_overrides(env_conf);
    } else {
        const char *xdg = getenv("XDG_CONFIG_HOME");
        if (xdg && xdg[0]) {
            ui::String p = join_path(xdg, "brisa/settings.conf");
            load_overrides(p.c_str());
        } else if (home && home[0]) {
            ui::String p = join_path(home, ".config/brisa/settings.conf");
            load_overrides(p.c_str());
        }
    }
    return n;
}

bool AppAssociations::load_overrides(const char *settings_conf_path) {
    if (!settings_conf_path || !settings_conf_path[0]) return false;
    FILE *f = fopen(settings_conf_path, "r");
    if (!f) return false;
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p && is_space(*p)) p++;
        if (*p == '\0' || *p == '#' || *p == ';') continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        char *kend = eq;
        while (kend > p && is_space(kend[-1])) kend--;
        char *vstart = eq + 1;
        while (*vstart && is_space(*vstart)) vstart++;
        char *vend = vstart + strlen(vstart);
        while (vend > vstart && is_space(vend[-1])) vend--;
        *vend = '\0';
        if (kend <= p || !vstart[0]) continue;
        ui::String raw_key(p, static_cast<size_t>(kend - p));
        if (!raw_key.starts_with("assoc.")) continue;
        ui::String key;
        for (size_t i = 0; i < raw_key.size(); i++) {
            key.push_back(ascii_lower(raw_key[i]));
        }
        bool updated = false;
        for (size_t i = 0; i < overrides_.size(); i++) {
            if (overrides_[i].key == key) {
                overrides_[i].app_id = vstart;
                updated = true;
                break;
            }
        }
        if (!updated) {
            overrides_.push_back(AssocOverride{ui::move(key), ui::String(vstart)});
        }
    }
    fclose(f);
    return true;
}

const AppEntry *AppAssociations::find_override(const char *mime_or_ext) const {
    if (!mime_or_ext || !mime_or_ext[0] || overrides_.empty()) return nullptr;
    ui::String key = assoc_override_key(mime_or_ext);
    for (size_t i = 0; i < overrides_.size(); i++) {
        if (overrides_[i].key == key) {
            return find_by_id(overrides_[i].app_id.c_str());
        }
    }
    return nullptr;
}

const AppEntry *AppAssociations::find_by_id(const char *id) const {
    if (!id || !id[0]) return nullptr;
    for (size_t i = 0; i < apps_.size(); i++) {
        if (apps_[i].id == id) return &apps_[i];
    }
    return nullptr;
}

const AppEntry *AppAssociations::find_for_extension(const char *ext) const {
    ui::String norm = normalize_ext(ext);
    if (norm.empty()) return nullptr;
    ui::String dotted = ui::String::format(".%s", norm.c_str());
    if (const AppEntry *ov = find_override(dotted.c_str())) return ov;
    if (const AppEntry *ov = find_override(norm.c_str())) return ov;
    for (size_t i = 0; i < apps_.size(); i++) {
        if (apps_[i].handles_extension(norm.c_str())) return &apps_[i];
    }
    return nullptr;
}

const AppEntry *AppAssociations::find_for_mime(const char *mime) const {
    if (!mime || !mime[0]) return nullptr;
    if (const AppEntry *ov = find_override(mime)) return ov;
    for (size_t i = 0; i < apps_.size(); i++) {
        if (apps_[i].handles_mime(mime)) return &apps_[i];
    }
    return nullptr;
}

const AppEntry *AppAssociations::find_for_file(const char *file_path, bool is_dir) const {
    if (!file_path || !file_path[0]) return nullptr;
    if (is_dir) {
        return find_for_mime("inode/directory");
    }
    struct stat st;
    if (stat(file_path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return find_for_mime("inode/directory");
    }

    ui::String ext = file_extension_of(file_path);
    if (!ext.empty()) {
        ui::String dotted = ui::String::format(".%s", ext.c_str());
        if (const AppEntry *ov = find_override(dotted.c_str())) {
            return ov;
        }
        if (const AppEntry *ov = find_override(ext.c_str())) {
            return ov;
        }
        const char *mime = mime_for_extension(ext.c_str());
        if (mime) {
            if (const AppEntry *ov = find_override(mime)) {
                return ov;
            }
        }
        if (const AppEntry *by_ext = find_for_extension(ext.c_str())) {
            return by_ext;
        }
        if (mime) {
            if (const AppEntry *by_mime = find_for_mime(mime)) {
                return by_mime;
            }
        }
    }
    return nullptr;
}

bool AppAssociations::spawn_command(const char *cmd, const char *cwd, ui::String *out_err) {
    if (!cmd || !cmd[0]) {
        if (out_err) *out_err = "Empty command";
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    if (pid == 0) {
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);
        setsid();
        if (cwd && cwd[0]) {
            if (chdir(cwd) != 0) {
                /* Continue in inherited directory if chdir fails. */
            }
        }
        execl("/bin/sh", "sh", "-c", cmd, static_cast<char *>(nullptr));
        _exit(127);
    }
    return true;
}

bool AppAssociations::launch_file(const char *file_path, bool is_dir, ui::String *out_cmd,
                                  ui::String *out_err) const {
    const AppEntry *app = find_for_file(file_path, is_dir);
    if (!app) {
        if (out_err) *out_err = "No application associated with this file type";
        return false;
    }
    ui::String cmd = app->format_exec(file_path, true);
    if (out_cmd) {
        *out_cmd = cmd;
    }
    return spawn_command(cmd.c_str(), nullptr, out_err);
}

bool AppAssociations::launch_terminal(const char *dir_path, ui::String *out_err) const {
    const AppEntry *term = find_by_id("terminal");
    ui::String cmd;
    if (term) {
        cmd = term->format_exec(nullptr, false);
    } else if (access("/bin/bterm", X_OK) == 0) {
        cmd = "/bin/bterm";
    } else if (access("/bin/havoc", X_OK) == 0) {
        cmd = "/bin/havoc /bin/sh";
    } else {
        if (out_err) *out_err = "No terminal emulator installed";
        return false;
    }
    return spawn_command(cmd.c_str(), dir_path, out_err);
}

} // namespace explorer
