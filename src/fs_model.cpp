#include "fs_model.hpp"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

namespace explorer {

namespace {

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

int ascii_casecmp(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    while (*a && *b) {
        unsigned char ca = static_cast<unsigned char>(ascii_lower(*a));
        unsigned char cb = static_cast<unsigned char>(ascii_lower(*b));
        if (ca != cb) {
            return static_cast<int>(ca) - static_cast<int>(cb);
        }
        a++;
        b++;
    }
    return static_cast<int>(static_cast<unsigned char>(ascii_lower(*a))) -
           static_cast<int>(static_cast<unsigned char>(ascii_lower(*b)));
}

ui::String extract_extension(const char *name, bool is_dir) {
    if (!name || is_dir) {
        return ui::String();
    }
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name || dot[1] == '\0') {
        return ui::String();
    }
    ui::String ext;
    for (const char *p = dot + 1; *p; p++) {
        ext.push_back(ascii_lower(*p));
    }
    return ext;
}

bool entry_less(const FileEntry &a, const FileEntry &b, SortField field, SortOrder order) {
    if (a.is_dir != b.is_dir) {
        return a.is_dir;
    }

    int cmp = 0;
    switch (field) {
    case SortField::Size:
        if (a.size < b.size) cmp = -1;
        else if (a.size > b.size) cmp = 1;
        else cmp = ascii_casecmp(a.name.c_str(), b.name.c_str());
        break;
    case SortField::Type:
        cmp = ascii_casecmp(a.ext.c_str(), b.ext.c_str());
        if (cmp == 0) {
            cmp = ascii_casecmp(a.name.c_str(), b.name.c_str());
        }
        break;
    case SortField::Modified:
        if (a.mtime < b.mtime) cmp = -1;
        else if (a.mtime > b.mtime) cmp = 1;
        else cmp = ascii_casecmp(a.name.c_str(), b.name.c_str());
        break;
    case SortField::Name:
    default:
        cmp = ascii_casecmp(a.name.c_str(), b.name.c_str());
        if (cmp == 0) {
            cmp = strcmp(a.name.c_str(), b.name.c_str());
        }
        break;
    }

    if (order == SortOrder::Descending) {
        return cmp > 0;
    }
    return cmp < 0;
}

} // namespace

bool read_directory(const char *path, bool show_hidden, ui::Vec<FileEntry> *out,
                    ui::String *out_err) {
    if (!out) {
        return false;
    }
    out->clear();
    if (out_err) {
        out_err->clear();
    }

    ui::String norm = normalize_path(path);
    DIR *dir = opendir(norm.c_str());
    if (!dir) {
        if (out_err) {
            *out_err = strerror(errno);
        }
        return false;
    }

    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        const char *name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            continue;
        }
        bool hidden = (name[0] == '.');
        if (!show_hidden && hidden) {
            continue;
        }

        ui::String full = join_path(norm.c_str(), name);
        struct stat lst;
        if (lstat(full.c_str(), &lst) != 0) {
            continue;
        }

        bool is_sym = S_ISLNK(lst.st_mode);
        bool is_dir = S_ISDIR(lst.st_mode);
        uint64_t fsize = static_cast<uint64_t>(lst.st_size >= 0 ? lst.st_size : 0);
        int64_t mtime = static_cast<int64_t>(lst.st_mtime);
        uint32_t mode = static_cast<uint32_t>(lst.st_mode);

        if (is_sym) {
            struct stat st;
            if (stat(full.c_str(), &st) == 0) {
                is_dir = S_ISDIR(st.st_mode);
                if (!is_dir && st.st_size >= 0) {
                    fsize = static_cast<uint64_t>(st.st_size);
                }
            }
        }

        FileEntry fe;
        fe.name = name;
        fe.full_path = ui::move(full);
        fe.ext = extract_extension(name, is_dir);
        fe.is_dir = is_dir;
        fe.is_symlink = is_sym;
        fe.is_hidden = hidden;
        fe.size = is_dir ? 0 : fsize;
        fe.mtime = mtime;
        fe.mode = mode;
        out->push_back(ui::move(fe));
    }

    closedir(dir);
    return true;
}

void sort_entries(ui::Vec<FileEntry> &entries, SortField field, SortOrder order) {
    size_t n = entries.size();
    for (size_t gap = n / 2; gap > 0; gap /= 2) {
        for (size_t i = gap; i < n; i++) {
            FileEntry tmp = ui::move(entries[i]);
            size_t j = i;
            while (j >= gap && entry_less(tmp, entries[j - gap], field, order)) {
                entries[j] = ui::move(entries[j - gap]);
                j -= gap;
            }
            entries[j] = ui::move(tmp);
        }
    }
}

ui::String format_size(uint64_t bytes, bool is_dir) {
    if (is_dir) {
        return ui::String("--");
    }
    if (bytes < 1024ull) {
        return ui::String::format("%llu B", static_cast<unsigned long long>(bytes));
    }
    static const char *UNITS[] = {"KiB", "MiB", "GiB", "TiB"};
    double v = static_cast<double>(bytes) / 1024.0;
    size_t u = 0;
    while (v >= 1024.0 && u + 1 < sizeof(UNITS) / sizeof(UNITS[0])) {
        v /= 1024.0;
        u++;
    }
    return ui::String::format("%.1f %s", v, UNITS[u]);
}

ui::String format_mtime(int64_t mtime) {
    time_t t = static_cast<time_t>(mtime);
    struct tm tm_buf;
    if (!localtime_r(&t, &tm_buf)) {
        return ui::String("-");
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", tm_buf.tm_year + 1900,
             tm_buf.tm_mon + 1, tm_buf.tm_mday, tm_buf.tm_hour, tm_buf.tm_min);
    return ui::String(buf);
}

ui::String normalize_path(const char *path) {
    if (!path || !path[0]) {
        return ui::String("/");
    }
    bool abs = (path[0] == '/');
    ui::Vec<ui::String> parts;

    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/') p++;
        size_t len = static_cast<size_t>(p - start);
        if (len == 1 && start[0] == '.') {
            continue;
        }
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (!parts.empty() && parts.back() != "..") {
                parts.pop_back();
            } else if (!abs) {
                parts.push_back(ui::String(".."));
            }
            continue;
        }
        parts.push_back(ui::String(start, len));
    }

    if (parts.empty()) {
        return ui::String(abs ? "/" : ".");
    }
    ui::String out;
    if (abs) {
        out.push_back('/');
    }
    for (size_t i = 0; i < parts.size(); i++) {
        if (i > 0) out.push_back('/');
        out.append(parts[i]);
    }
    return out;
}

ui::String join_path(const char *dir, const char *name) {
    if (!dir || !dir[0]) return ui::String(name ? name : "");
    if (!name || !name[0]) return normalize_path(dir);
    if (name[0] == '/') return normalize_path(name);

    ui::String raw(dir);
    if (raw.size() > 0 && raw[raw.size() - 1] != '/') {
        raw.push_back('/');
    }
    raw.append(name);
    return normalize_path(raw.c_str());
}

ui::String parent_path(const char *path) {
    ui::String norm = normalize_path(path);
    if (norm == "/") {
        return norm;
    }
    const char *s = norm.c_str();
    const char *slash = strrchr(s, '/');
    if (!slash) {
        return ui::String(".");
    }
    if (slash == s) {
        return ui::String("/");
    }
    return ui::String(s, static_cast<size_t>(slash - s));
}

void split_breadcrumbs(const char *path, ui::Vec<BreadcrumbPart> *out) {
    if (!out) return;
    out->clear();
    ui::String norm = normalize_path(path);
    const char *s = norm.c_str();
    if (s[0] == '/') {
        out->push_back(BreadcrumbPart{ui::String("/"), ui::String("/")});
        s++;
    }

    ui::String accum = (norm[0] == '/') ? ui::String("") : ui::String("");
    while (*s) {
        const char *start = s;
        while (*s && *s != '/') s++;
        size_t len = static_cast<size_t>(s - start);
        if (len > 0) {
            ui::String label(start, len);
            if (norm[0] == '/') {
                accum.push_back('/');
                accum.append(label);
            } else {
                if (!accum.empty()) accum.push_back('/');
                accum.append(label);
            }
            out->push_back(BreadcrumbPart{ui::move(label), accum});
        }
        if (*s == '/') s++;
    }
}

} // namespace explorer