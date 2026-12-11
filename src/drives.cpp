#include "drives.hpp"

#include "fs_model.hpp"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace explorer {

namespace {

bool is_octal(char c) {
    return c >= '0' && c <= '7';
}

bool is_pseudo_fs(const char *fs) {
    if (!fs || !fs[0]) return true;
    static const char *PSEUDO[] = {
        "proc",      "sysfs",     "devtmpfs",  "devpts",   "tmpfs",    "cgroup",
        "cgroup2",   "securityfs","efivarfs",  "tracefs",  "debugfs",  "pstore",
        "mqueue",    "hugetlbfs", "bpf",       "configfs", "fusectl",  "autofs",
        "rpc_pipefs","nsfs",      "ramfs",     "rootfs",   "sockfs",   "pipefs",
        "binfmt_misc",
    };
    for (size_t i = 0; i < sizeof(PSEUDO) / sizeof(PSEUDO[0]); i++) {
        if (strcmp(fs, PSEUDO[i]) == 0) {
            return true;
        }
    }
    return false;
}

bool has_mount_option(const char *opts, const char *flag) {
    if (!opts || !flag) return false;
    size_t flen = strlen(flag);
    const char *p = opts;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? static_cast<size_t>(comma - p) : strlen(p);
        if (len == flen && strncmp(p, flag, flen) == 0) {
            return true;
        }
        if (!comma) break;
        p = comma + 1;
    }
    return false;
}

bool is_strictly_under(const char *path, const char *dir) {
    if (!path || !dir || !dir[0]) return false;
    ui::String np = normalize_path(path);
    ui::String nd = normalize_path(dir);
    if (np == nd) return false;
    if (nd == "/") return np.size() > 1 && np[0] == '/';
    ui::String prefix = nd;
    prefix.push_back('/');
    return np.starts_with(prefix.c_str()) && np.size() > prefix.size();
}

ui::String mount_display_name(const char *mp, bool removable) {
    if (!mp || strcmp(mp, "/") == 0) {
        return ui::String("BrisaOS (/)");
    }
    const char *slash = strrchr(mp, '/');
    if (slash && slash[1] != '\0') {
        return ui::String(slash + 1);
    }
    return ui::String(removable ? "Removable Drive" : mp);
}

bool parse_mount_line(const char *line, ui::String *dev, ui::String *mp, ui::String *fs,
                      ui::String *opts) {
    if (!line) return false;
    char f0[512], f1[512], f2[128], f3[512];
    if (sscanf(line, "%511s %511s %127s %511s", f0, f1, f2, f3) != 4) {
        return false;
    }
    if (dev) *dev = unescape_mount_field(f0);
    if (mp) *mp = normalize_path(unescape_mount_field(f1).c_str());
    if (fs) *fs = unescape_mount_field(f2);
    if (opts) *opts = ui::String(f3);
    return true;
}

} // namespace

ui::String unescape_mount_field(const char *raw) {
    if (!raw) return ui::String();
    ui::String out;
    for (size_t i = 0; raw[i]; i++) {
        if (raw[i] == '\\' && is_octal(raw[i + 1]) && is_octal(raw[i + 2]) &&
            is_octal(raw[i + 3])) {
            unsigned val = static_cast<unsigned>((raw[i + 1] - '0') * 64 +
                                                 (raw[i + 2] - '0') * 8 + (raw[i + 3] - '0'));
            out.push_back(static_cast<char>(val & 0xffu));
            i += 3;
            continue;
        }
        out.push_back(raw[i]);
    }
    return out;
}

bool query_disk_space(const char *path, uint64_t *out_total, uint64_t *out_free,
                      uint64_t *out_used) {
    if (!path || !path[0]) return false;
    struct statvfs sv;
    if (statvfs(path, &sv) != 0) {
        return false;
    }
    uint64_t unit = sv.f_frsize ? static_cast<uint64_t>(sv.f_frsize)
                                : static_cast<uint64_t>(sv.f_bsize);
    uint64_t total = static_cast<uint64_t>(sv.f_blocks) * unit;
    uint64_t free_avail = static_cast<uint64_t>(sv.f_bavail) * unit;
    uint64_t free_all = static_cast<uint64_t>(sv.f_bfree) * unit;
    uint64_t used = (total >= free_all) ? (total - free_all) : 0;

    if (out_total) *out_total = total;
    if (out_free) *out_free = free_avail;
    if (out_used) *out_used = used;
    return true;
}

bool list_drives(ui::Vec<DriveInfo> *out, const char *mounts_path, const char *media_dir,
                 bool query_statvfs) {
    if (!out) return false;
    out->clear();
    if (!mounts_path || !mounts_path[0]) mounts_path = "/proc/mounts";
    if (!media_dir || !media_dir[0]) media_dir = "/media";

    FILE *f = fopen(mounts_path, "r");
    if (!f) {
        return false;
    }

    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        ui::String dev, mp, fs, opts;
        if (!parse_mount_line(line, &dev, &mp, &fs, &opts)) {
            continue;
        }

        bool is_root = (mp == "/");
        bool is_media = is_strictly_under(mp.c_str(), media_dir);
        bool is_mnt = is_strictly_under(mp.c_str(), "/mnt");
        bool pseudo = is_pseudo_fs(fs.c_str());

        if (!is_root && !is_media) {
            if (pseudo) continue;
            if (!is_mnt && !dev.starts_with("/dev/")) continue;
        }

        DriveInfo info;
        info.name = mount_display_name(mp.c_str(), is_media);
        info.device = ui::move(dev);
        info.mount_point = mp;
        info.fs_type = ui::move(fs);
        info.removable = is_media;
        info.read_only = has_mount_option(opts.c_str(), "ro");
        if (query_statvfs) {
            query_disk_space(info.mount_point.c_str(), &info.total_bytes, &info.free_bytes,
                             &info.used_bytes);
        }

        /* Deduplicate by mount_point: later entry overrides earlier (e.g. ext4 over rootfs). */
        bool replaced = false;
        for (size_t i = 0; i < out->size(); i++) {
            if ((*out)[i].mount_point == info.mount_point) {
                (*out)[i] = ui::move(info);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            out->push_back(ui::move(info));
        }
    }
    fclose(f);
    return true;
}

bool unmount_drive(const char *mount_point, ui::String *out_err, const char *media_dir) {
    if (!mount_point || !mount_point[0]) {
        if (out_err) *out_err = "Invalid mount point";
        return false;
    }
    if (!media_dir || !media_dir[0]) media_dir = "/media";
    ui::String norm = normalize_path(mount_point);
    if (!is_strictly_under(norm.c_str(), media_dir)) {
        if (out_err) *out_err = "Refusing to unmount non-removable system mount";
        return false;
    }
    sync();
    if (umount2(norm.c_str(), 0) != 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    rmdir(norm.c_str());
    return true;
}

} // namespace explorer
