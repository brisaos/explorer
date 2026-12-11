#include "trash.hpp"

#include "fs_model.hpp"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace explorer {

namespace {

bool path_exists_lstat(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0;
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool is_unreserved_uri(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
}

ui::String base_name_of(const char *path) {
    ui::String norm = normalize_path(path);
    const char *s = norm.c_str();
    const char *slash = strrchr(s, '/');
    if (!slash) return norm;
    if (slash[1] == '\0') return ui::String();
    return ui::String(slash + 1);
}

bool copy_single_file(const char *src, const char *dst, mode_t mode, ui::String *out_err) {
    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    int out_fd = open(dst, O_CREAT | O_WRONLY | O_TRUNC, mode & 0777u);
    if (out_fd < 0) {
        int e = errno;
        close(in_fd);
        if (out_err) *out_err = strerror(e);
        return false;
    }

    char buf[16384];
    ssize_t n = 0;
    while ((n = read(in_fd, buf, sizeof(buf))) > 0) {
        ssize_t written = 0;
        while (written < n) {
            ssize_t w = write(out_fd, buf + written, static_cast<size_t>(n - written));
            if (w < 0) {
                if (errno == EINTR) continue;
                int e = errno;
                close(in_fd);
                close(out_fd);
                unlink(dst);
                if (out_err) *out_err = strerror(e);
                return false;
            }
            written += w;
        }
    }
    if (n < 0) {
        int e = errno;
        close(in_fd);
        close(out_fd);
        unlink(dst);
        if (out_err) *out_err = strerror(e);
        return false;
    }

    close(in_fd);
    if (close(out_fd) != 0) {
        int e = errno;
        unlink(dst);
        if (out_err) *out_err = strerror(e);
        return false;
    }
    return true;
}

ui::String non_clobbering_restore_path(const char *target) {
    if (!path_exists_lstat(target)) {
        return ui::String(target);
    }
    ui::String dir = parent_path(target);
    ui::String base = base_name_of(target);
    const char *dot = strrchr(base.c_str(), '.');
    bool has_ext = (dot && dot != base.c_str() && dot[1] != '\0');
    ui::String stem = has_ext ? ui::String(base.c_str(), static_cast<size_t>(dot - base.c_str()))
                              : base;
    ui::String ext = has_ext ? ui::String(dot) : ui::String();

    for (unsigned idx = 1; idx < 10000; idx++) {
        ui::String cand_name = (idx == 1)
                                   ? ui::String::format("%s.restored%s", stem.c_str(), ext.c_str())
                                   : ui::String::format("%s.restored.%u%s", stem.c_str(), idx,
                                                        ext.c_str());
        ui::String cand = join_path(dir.c_str(), cand_name.c_str());
        if (!path_exists_lstat(cand.c_str())) {
            return cand;
        }
    }
    return ui::String(target);
}

ui::String format_iso_now() {
    time_t now = time(nullptr);
    struct tm tm_buf;
    if (!localtime_r(&now, &tm_buf)) {
        return ui::String("1970-01-01T00:00:00");
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d", tm_buf.tm_year + 1900,
             tm_buf.tm_mon + 1, tm_buf.tm_mday, tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    return ui::String(buf);
}

} // namespace

bool mkdir_p(const char *path, uint32_t mode, ui::String *out_err) {
    if (!path || !path[0]) {
        if (out_err) *out_err = "Empty path";
        return false;
    }
    ui::String norm = normalize_path(path);
    struct stat st;
    if (stat(norm.c_str(), &st) == 0) {
        if (S_ISDIR(st.st_mode)) return true;
        if (out_err) *out_err = strerror(ENOTDIR);
        return false;
    }

    ui::String cur;
    const char *s = norm.c_str();
    if (s[0] == '/') {
        cur.push_back('/');
        s++;
    }
    while (*s) {
        const char *start = s;
        while (*s && *s != '/') s++;
        if (s > start) {
            if (cur.size() > 0 && cur[cur.size() - 1] != '/') {
                cur.push_back('/');
            }
            cur.append(start, static_cast<size_t>(s - start));
            if (mkdir(cur.c_str(), static_cast<mode_t>(mode)) != 0 && errno != EEXIST) {
                if (out_err) *out_err = strerror(errno);
                return false;
            }
        }
        if (*s == '/') s++;
    }
    return true;
}

bool copy_recursive(const char *src, const char *dst, ui::String *out_err) {
    struct stat lst;
    if (lstat(src, &lst) != 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    if (S_ISLNK(lst.st_mode)) {
        char link_buf[PATH_MAX];
        ssize_t n = readlink(src, link_buf, sizeof(link_buf) - 1);
        if (n < 0) {
            if (out_err) *out_err = strerror(errno);
            return false;
        }
        link_buf[n] = '\0';
        if (symlink(link_buf, dst) != 0) {
            if (out_err) *out_err = strerror(errno);
            return false;
        }
        return true;
    }
    if (S_ISREG(lst.st_mode)) {
        return copy_single_file(src, dst, lst.st_mode, out_err);
    }
    if (S_ISDIR(lst.st_mode)) {
        if (mkdir(dst, lst.st_mode & 0777u) != 0 && errno != EEXIST) {
            if (out_err) *out_err = strerror(errno);
            return false;
        }
        DIR *d = opendir(src);
        if (!d) {
            if (out_err) *out_err = strerror(errno);
            return false;
        }
        struct dirent *ent = nullptr;
        while ((ent = readdir(d)) != nullptr) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
                continue;
            }
            ui::String sub_src = join_path(src, ent->d_name);
            ui::String sub_dst = join_path(dst, ent->d_name);
            if (!copy_recursive(sub_src.c_str(), sub_dst.c_str(), out_err)) {
                closedir(d);
                return false;
            }
        }
        closedir(d);
        return true;
    }
    if (out_err) *out_err = "Unsupported file type";
    return false;
}

bool remove_recursive(const char *path, ui::String *out_err) {
    struct stat lst;
    if (lstat(path, &lst) != 0) {
        if (errno == ENOENT) return true;
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    if (!S_ISDIR(lst.st_mode)) {
        if (unlink(path) != 0) {
            if (out_err) *out_err = strerror(errno);
            return false;
        }
        return true;
    }
    DIR *d = opendir(path);
    if (!d) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    struct dirent *ent = nullptr;
    while ((ent = readdir(d)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        ui::String child = join_path(path, ent->d_name);
        if (!remove_recursive(child.c_str(), out_err)) {
            closedir(d);
            return false;
        }
    }
    closedir(d);
    if (rmdir(path) != 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    return true;
}

bool move_path(const char *src, const char *dst, ui::String *out_err) {
    if (rename(src, dst) == 0) {
        return true;
    }
    if (errno != EXDEV) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    if (!copy_recursive(src, dst, out_err)) {
        remove_recursive(dst, nullptr);
        return false;
    }
    if (!remove_recursive(src, out_err)) {
        return false;
    }
    return true;
}

ui::String trash_percent_encode(const char *path) {
    if (!path) return ui::String();
    ui::String out;
    static const char HEX[] = "0123456789ABCDEF";
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(path); *p; p++) {
        if (is_unreserved_uri(*p)) {
            out.push_back(static_cast<char>(*p));
        } else {
            out.push_back('%');
            out.push_back(HEX[(*p >> 4) & 0x0fu]);
            out.push_back(HEX[*p & 0x0fu]);
        }
    }
    return out;
}

ui::String trash_percent_decode(const char *encoded) {
    if (!encoded) return ui::String();
    ui::String out;
    for (size_t i = 0; encoded[i]; i++) {
        if (encoded[i] == '%' && encoded[i + 1] && encoded[i + 2]) {
            int hi = hex_val(encoded[i + 1]);
            int lo = hex_val(encoded[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(encoded[i]);
    }
    return out;
}

TrashManager::TrashManager(const char *override_root)
    : root_(override_root && override_root[0] ? normalize_path(override_root) : default_root()) {}

ui::String TrashManager::default_root() {
    const char *home = getenv("HOME");
    if (home && home[0] == '/') {
        ui::String candidate = join_path(home, ".local/share/Trash");
        if (mkdir_p(candidate.c_str(), 0700, nullptr)) {
            return candidate;
        }
    }
    return ui::String("/tmp/.brisa-trash");
}

ui::String TrashManager::files_dir() const {
    return join_path(root_.c_str(), "files");
}

ui::String TrashManager::info_dir() const {
    return join_path(root_.c_str(), "info");
}

bool TrashManager::ensure_dirs(ui::String *out_err) const {
    if (!mkdir_p(files_dir().c_str(), 0700, out_err)) {
        return false;
    }
    if (!mkdir_p(info_dir().c_str(), 0700, out_err)) {
        return false;
    }
    return true;
}

bool TrashManager::is_inside_trash(const char *path) const {
    if (!path || !path[0]) return false;
    ui::String norm = normalize_path(path);
    if (norm == root_) return true;
    ui::String prefix = root_;
    if (prefix.size() > 0 && prefix[prefix.size() - 1] != '/') {
        prefix.push_back('/');
    }
    return norm.starts_with(prefix.c_str());
}

ui::String TrashManager::allocate_trash_id(const char *base_name) const {
    ui::String base(base_name && base_name[0] ? base_name : "item");
    ui::String fdir = files_dir();
    ui::String idir = info_dir();

    for (unsigned idx = 1; idx < 100000; idx++) {
        ui::String id = (idx == 1) ? base : ui::String::format("%s.%u", base.c_str(), idx);
        ui::String fp = join_path(fdir.c_str(), id.c_str());
        ui::String ip_name = ui::String::format("%s.trashinfo", id.c_str());
        ui::String ip = join_path(idir.c_str(), ip_name.c_str());
        if (!path_exists_lstat(fp.c_str()) && !path_exists_lstat(ip.c_str())) {
            return id;
        }
    }
    return base;
}

bool TrashManager::move_to_trash(const char *src_path, ui::String *out_trash_id,
                                 ui::String *out_err) const {
    if (!src_path || !src_path[0]) {
        if (out_err) *out_err = "Invalid path";
        return false;
    }
    ui::String norm = normalize_path(src_path);
    if (norm == "/" || is_inside_trash(norm.c_str())) {
        if (out_err) *out_err = "Cannot move root or trash path into Trash";
        return false;
    }
    if (!path_exists_lstat(norm.c_str())) {
        if (out_err) *out_err = strerror(ENOENT);
        return false;
    }
    if (!ensure_dirs(out_err)) {
        return false;
    }

    ui::String base = base_name_of(norm.c_str());
    ui::String id = allocate_trash_id(base.c_str());
    ui::String dst_file = join_path(files_dir().c_str(), id.c_str());
    ui::String info_name = ui::String::format("%s.trashinfo", id.c_str());
    ui::String dst_info = join_path(info_dir().c_str(), info_name.c_str());

    FILE *f = fopen(dst_info.c_str(), "w");
    if (!f) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    ui::String encoded = trash_percent_encode(norm.c_str());
    ui::String iso = format_iso_now();
    fprintf(f, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", encoded.c_str(), iso.c_str());
    if (fclose(f) != 0) {
        int e = errno;
        unlink(dst_info.c_str());
        if (out_err) *out_err = strerror(e);
        return false;
    }

    if (!move_path(norm.c_str(), dst_file.c_str(), out_err)) {
        unlink(dst_info.c_str());
        return false;
    }

    if (out_trash_id) {
        *out_trash_id = ui::move(id);
    }
    return true;
}

bool TrashManager::read_trashinfo(const char *info_path, ui::String *out_orig_path,
                                  ui::String *out_date) const {
    FILE *f = fopen(info_path, "r");
    if (!f) return false;
    char line[4096];
    bool got_path = false;
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (strncmp(line, "Path=", 5) == 0) {
            if (out_orig_path) *out_orig_path = trash_percent_decode(line + 5);
            got_path = true;
        } else if (strncmp(line, "DeletionDate=", 13) == 0) {
            if (out_date) *out_date = ui::String(line + 13);
        }
    }
    fclose(f);
    return got_path;
}

bool TrashManager::list_items(ui::Vec<TrashItem> *out) const {
    if (!out) return false;
    out->clear();
    ui::String fdir = files_dir();
    ui::String idir = info_dir();
    DIR *d = opendir(fdir.c_str());
    if (!d) {
        return errno == ENOENT;
    }

    struct dirent *ent = nullptr;
    while ((ent = readdir(d)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        ui::String fp = join_path(fdir.c_str(), ent->d_name);
        struct stat lst;
        if (lstat(fp.c_str(), &lst) != 0) {
            continue;
        }
        ui::String info_name = ui::String::format("%s.trashinfo", ent->d_name);
        ui::String ip = join_path(idir.c_str(), info_name.c_str());

        TrashItem item;
        item.trash_id = ent->d_name;
        item.files_path = ui::move(fp);
        item.info_path = ip;
        item.is_dir = S_ISDIR(lst.st_mode);
        item.size = item.is_dir ? 0 : static_cast<uint64_t>(lst.st_size >= 0 ? lst.st_size : 0);
        if (!read_trashinfo(ip.c_str(), &item.original_path, &item.deletion_date)) {
            item.original_path = join_path("/", ent->d_name);
        }
        out->push_back(ui::move(item));
    }
    closedir(d);
    return true;
}

bool TrashManager::restore_item(const char *trash_id, ui::String *out_restored_path,
                                ui::String *out_err) const {
    if (!trash_id || !trash_id[0] || strchr(trash_id, '/') != nullptr) {
        if (out_err) *out_err = "Invalid trash id";
        return false;
    }
    ui::String src_file = join_path(files_dir().c_str(), trash_id);
    ui::String info_name = ui::String::format("%s.trashinfo", trash_id);
    ui::String src_info = join_path(info_dir().c_str(), info_name.c_str());

    if (!path_exists_lstat(src_file.c_str())) {
        if (out_err) *out_err = strerror(ENOENT);
        return false;
    }
    ui::String orig_path;
    ui::String del_date;
    if (!read_trashinfo(src_info.c_str(), &orig_path, &del_date) || orig_path.empty()) {
        if (out_err) *out_err = "Missing or invalid .trashinfo metadata";
        return false;
    }

    ui::String parent = parent_path(orig_path.c_str());
    if (!mkdir_p(parent.c_str(), 0755, out_err)) {
        return false;
    }
    ui::String dst = non_clobbering_restore_path(orig_path.c_str());
    if (!move_path(src_file.c_str(), dst.c_str(), out_err)) {
        return false;
    }
    unlink(src_info.c_str());
    if (out_restored_path) {
        *out_restored_path = ui::move(dst);
    }
    return true;
}

bool TrashManager::delete_permanently(const char *trash_id, ui::String *out_err) const {
    if (!trash_id || !trash_id[0] || strchr(trash_id, '/') != nullptr) {
        if (out_err) *out_err = "Invalid trash id";
        return false;
    }
    ui::String fp = join_path(files_dir().c_str(), trash_id);
    ui::String info_name = ui::String::format("%s.trashinfo", trash_id);
    ui::String ip = join_path(info_dir().c_str(), info_name.c_str());
    if (!remove_recursive(fp.c_str(), out_err)) {
        return false;
    }
    unlink(ip.c_str());
    return true;
}

bool TrashManager::empty_trash(ui::String *out_err) const {
    ui::Vec<TrashItem> items;
    if (!list_items(&items)) {
        return false;
    }
    for (size_t i = 0; i < items.size(); i++) {
        if (!delete_permanently(items[i].trash_id.c_str(), out_err)) {
            return false;
        }
    }
    /* Remove any orphaned .trashinfo files as well. */
    ui::String idir = info_dir();
    DIR *d = opendir(idir.c_str());
    if (d) {
        struct dirent *ent = nullptr;
        while ((ent = readdir(d)) != nullptr) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
                continue;
            }
            ui::String p = join_path(idir.c_str(), ent->d_name);
            unlink(p.c_str());
        }
        closedir(d);
    }
    return true;
}

} // namespace explorer
