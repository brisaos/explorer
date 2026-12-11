#include "file_ops.hpp"

#include "font_manager.hpp"
#include "fs_model.hpp"
#include "i18n.hpp"
#include "theme.hpp"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace explorer {

namespace {

bool is_valid_entry_name(const char *name) {
    if (!name || !name[0]) return false;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return false;
    return strchr(name, '/') == nullptr;
}

bool exists_lstat(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0;
}

ui::String base_of(const char *path) {
    ui::String norm = normalize_path(path);
    const char *s = norm.c_str();
    const char *slash = strrchr(s, '/');
    if (!slash) return norm;
    return ui::String(slash + 1);
}

bool is_es() {
    return strncmp(ui::i18n().current_locale(), "es", 2) == 0;
}

const char *op_title(OpKind kind) {
    bool es = is_es();
    switch (kind) {
    case OpKind::Copy:
        return es ? "Copiando archivos..." : "Copying files...";
    case OpKind::Move:
        return es ? "Moviendo archivos..." : "Moving files...";
    case OpKind::Delete:
        return es ? "Eliminando archivos..." : "Deleting files...";
    case OpKind::Trash:
        return es ? "Moviendo a la papelera..." : "Moving to Trash...";
    default:
        return es ? "Procesando..." : "Working...";
    }
}

} // namespace

bool is_subpath_of(const char *candidate, const char *dir) {
    if (!candidate || !dir || !dir[0]) return false;
    ui::String nc = normalize_path(candidate);
    ui::String nd = normalize_path(dir);
    if (nc == nd) return true;
    if (nd == "/") return nc.size() > 0 && nc[0] == '/';
    ui::String prefix = nd;
    prefix.push_back('/');
    return nc.starts_with(prefix.c_str());
}

ui::String unique_dest_path(const char *dst_dir, const char *base_name) {
    ui::String first = join_path(dst_dir, base_name);
    if (!exists_lstat(first.c_str())) {
        return first;
    }

    const char *dot = strrchr(base_name, '.');
    bool has_ext = (dot && dot != base_name && dot[1] != '\0');
    ui::String stem = has_ext
                          ? ui::String(base_name, static_cast<size_t>(dot - base_name))
                          : ui::String(base_name);
    ui::String ext = has_ext ? ui::String(dot) : ui::String();

    for (unsigned idx = 1; idx < 10000; idx++) {
        ui::String name = (idx == 1)
                              ? ui::String::format("%s (copy)%s", stem.c_str(), ext.c_str())
                              : ui::String::format("%s (copy %u)%s", stem.c_str(), idx,
                                                   ext.c_str());
        ui::String cand = join_path(dst_dir, name.c_str());
        if (!exists_lstat(cand.c_str())) {
            return cand;
        }
    }
    return first;
}

bool create_folder(const char *parent_dir, const char *name, ui::String *out_path,
                   ui::String *out_err) {
    if (!parent_dir || !parent_dir[0] || !is_valid_entry_name(name)) {
        if (out_err) *out_err = "Invalid folder name";
        return false;
    }
    ui::String full = join_path(parent_dir, name);
    if (mkdir(full.c_str(), 0755) != 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    if (out_path) *out_path = ui::move(full);
    return true;
}

bool rename_entry(const char *src_path, const char *new_name, ui::String *out_path,
                  ui::String *out_err) {
    if (!src_path || !src_path[0] || !is_valid_entry_name(new_name)) {
        if (out_err) *out_err = "Invalid name";
        return false;
    }
    ui::String src = normalize_path(src_path);
    if (src == "/") {
        if (out_err) *out_err = "Cannot rename root directory";
        return false;
    }
    ui::String parent = parent_path(src.c_str());
    ui::String dst = join_path(parent.c_str(), new_name);
    if (dst == src) {
        if (out_path) *out_path = ui::move(dst);
        return true;
    }
    if (exists_lstat(dst.c_str())) {
        if (out_err) *out_err = strerror(EEXIST);
        return false;
    }
    if (rename(src.c_str(), dst.c_str()) != 0) {
        if (out_err) *out_err = strerror(errno);
        return false;
    }
    if (out_path) *out_path = ui::move(dst);
    return true;
}

/* ---------------- FileOpQueue ---------------- */

FileOpQueue::FileOpQueue()
    : loop_(nullptr),
      trash_(nullptr),
      chunk_bytes_(DEFAULT_CHUNK_BYTES),
      force_chunked_move_(false),
      generation_(0),
      step_idx_(0),
      in_fd_(-1),
      out_fd_(-1) {}

FileOpQueue::~FileOpQueue() {
    cancel();
}

void FileOpQueue::close_active_fds(bool unlink_partial) {
    if (in_fd_ >= 0) {
        close(in_fd_);
        in_fd_ = -1;
    }
    if (out_fd_ >= 0) {
        close(out_fd_);
        out_fd_ = -1;
    }
    if (unlink_partial && !active_dst_.empty()) {
        unlink(active_dst_.c_str());
    }
    active_dst_.clear();
}

bool FileOpQueue::plan_recursive_copy(const char *src, const char *dst, bool remove_src_after,
                                      ui::Vec<Step> *cleanup_steps) {
    struct stat lst;
    if (lstat(src, &lst) != 0) {
        progress_.error = strerror(errno);
        return false;
    }
    if (S_ISLNK(lst.st_mode)) {
        Step st;
        st.kind = StepKind::CopySymlink;
        st.src = src;
        st.dst = dst;
        steps_.push_back(ui::move(st));
        if (remove_src_after && cleanup_steps) {
            Step rm;
            rm.kind = StepKind::RemoveFile;
            rm.src = src;
            cleanup_steps->push_back(ui::move(rm));
        }
        return true;
    }
    if (S_ISREG(lst.st_mode)) {
        uint64_t fsz = static_cast<uint64_t>(lst.st_size >= 0 ? lst.st_size : 0);
        Step st;
        st.kind = StepKind::CopyFile;
        st.src = src;
        st.dst = dst;
        st.mode = static_cast<uint32_t>(lst.st_mode & 0777u);
        st.size = fsz;
        progress_.bytes_total += fsz;
        steps_.push_back(ui::move(st));
        if (remove_src_after && cleanup_steps) {
            Step rm;
            rm.kind = StepKind::RemoveFile;
            rm.src = src;
            cleanup_steps->push_back(ui::move(rm));
        }
        return true;
    }
    if (S_ISDIR(lst.st_mode)) {
        Step mk;
        mk.kind = StepKind::Mkdir;
        mk.src = src;
        mk.dst = dst;
        mk.mode = static_cast<uint32_t>(lst.st_mode & 0777u);
        steps_.push_back(ui::move(mk));

        DIR *d = opendir(src);
        if (!d) {
            progress_.error = strerror(errno);
            return false;
        }
        struct dirent *ent = nullptr;
        while ((ent = readdir(d)) != nullptr) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
                continue;
            }
            ui::String sub_src = join_path(src, ent->d_name);
            ui::String sub_dst = join_path(dst, ent->d_name);
            if (!plan_recursive_copy(sub_src.c_str(), sub_dst.c_str(), remove_src_after,
                                     cleanup_steps)) {
                closedir(d);
                return false;
            }
        }
        closedir(d);

        if (remove_src_after && cleanup_steps) {
            Step rm;
            rm.kind = StepKind::RemoveDir;
            rm.src = src;
            cleanup_steps->push_back(ui::move(rm));
        }
        return true;
    }
    progress_.error = "Unsupported file type";
    return false;
}

bool FileOpQueue::plan_recursive_delete(const char *path) {
    struct stat lst;
    if (lstat(path, &lst) != 0) {
        progress_.error = strerror(errno);
        return false;
    }
    if (!S_ISDIR(lst.st_mode)) {
        Step rm;
        rm.kind = StepKind::RemoveFile;
        rm.src = path;
        steps_.push_back(ui::move(rm));
        return true;
    }
    DIR *d = opendir(path);
    if (!d) {
        progress_.error = strerror(errno);
        return false;
    }
    struct dirent *ent = nullptr;
    while ((ent = readdir(d)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        ui::String child = join_path(path, ent->d_name);
        if (!plan_recursive_delete(child.c_str())) {
            closedir(d);
            return false;
        }
    }
    closedir(d);
    Step rm;
    rm.kind = StepKind::RemoveDir;
    rm.src = path;
    steps_.push_back(ui::move(rm));
    return true;
}

bool FileOpQueue::plan_copy_or_move(const ui::Vec<ui::String> &sources, const char *dst_dir,
                                    bool is_move) {
    if (!dst_dir || !dst_dir[0]) {
        progress_.error = "Missing destination directory";
        return false;
    }
    ui::String norm_dst_dir = normalize_path(dst_dir);
    struct stat dst_st;
    if (stat(norm_dst_dir.c_str(), &dst_st) != 0 || !S_ISDIR(dst_st.st_mode)) {
        progress_.error = "Destination is not a directory";
        return false;
    }

    ui::Vec<Step> cleanup_steps;
    for (size_t i = 0; i < sources.size(); i++) {
        ui::String src = normalize_path(sources[i].c_str());
        if (src == "/") {
            progress_.error = "Cannot copy or move root directory";
            return false;
        }
        struct stat src_st;
        if (lstat(src.c_str(), &src_st) != 0) {
            progress_.error = strerror(errno);
            return false;
        }
        if (S_ISDIR(src_st.st_mode) && is_subpath_of(norm_dst_dir.c_str(), src.c_str())) {
            progress_.error = "Cannot copy or move a folder into itself";
            return false;
        }

        ui::String base = base_of(src.c_str());
        ui::String dst = is_move ? join_path(norm_dst_dir.c_str(), base.c_str())
                                 : unique_dest_path(norm_dst_dir.c_str(), base.c_str());
        if (is_move && dst == src) {
            continue;
        }
        if (is_move && exists_lstat(dst.c_str())) {
            dst = unique_dest_path(norm_dst_dir.c_str(), base.c_str());
        }

        if (is_move && !force_chunked_move_ && src_st.st_dev == dst_st.st_dev) {
            Step mv;
            mv.kind = StepKind::FastRename;
            mv.src = ui::move(src);
            mv.dst = ui::move(dst);
            steps_.push_back(ui::move(mv));
        } else {
            if (!plan_recursive_copy(src.c_str(), dst.c_str(), is_move, &cleanup_steps)) {
                return false;
            }
        }
    }

    for (size_t i = 0; i < cleanup_steps.size(); i++) {
        steps_.push_back(ui::move(cleanup_steps[i]));
    }
    return true;
}

bool FileOpQueue::start(OpKind kind, const ui::Vec<ui::String> &sources, const char *dst_dir,
                        const TrashManager *trash, ui::EventLoop *loop) {
    if (progress_.active) {
        cancel();
    }
    close_active_fds(true);
    steps_.clear();
    step_idx_ = 0;
    loop_ = loop;
    trash_ = trash;

    progress_ = OpProgress{};
    progress_.kind = kind;

    if (sources.empty()) {
        return false;
    }

    bool planned = false;
    if (kind == OpKind::Copy) {
        planned = plan_copy_or_move(sources, dst_dir, false);
    } else if (kind == OpKind::Move) {
        planned = plan_copy_or_move(sources, dst_dir, true);
    } else if (kind == OpKind::Delete) {
        planned = true;
        for (size_t i = 0; i < sources.size(); i++) {
            ui::String s = normalize_path(sources[i].c_str());
            if (s == "/") {
                progress_.error = "Refusing to delete root directory";
                planned = false;
                break;
            }
            if (!plan_recursive_delete(s.c_str())) {
                planned = false;
                break;
            }
        }
    } else if (kind == OpKind::Trash) {
        if (!trash_) {
            progress_.error = "Trash manager not configured";
            planned = false;
        } else {
            planned = true;
            for (size_t i = 0; i < sources.size(); i++) {
                Step tr;
                tr.kind = StepKind::TrashOne;
                tr.src = normalize_path(sources[i].c_str());
                steps_.push_back(ui::move(tr));
            }
        }
    }

    if (!planned) {
        progress_.failed = true;
        if (on_finished) on_finished(progress_);
        return false;
    }

    progress_.items_total = steps_.size();
    progress_.active = true;
    generation_++;

    if (steps_.empty()) {
        finish(false, nullptr);
        return true;
    }
    if (on_progress) {
        on_progress(progress_);
    }
    if (loop_) {
        schedule_next();
    }
    return true;
}

void FileOpQueue::cancel() {
    if (!progress_.active) return;
    close_active_fds(true);
    finish(true, nullptr);
}

void FileOpQueue::finish(bool cancelled, const char *err_msg) {
    close_active_fds(cancelled || err_msg != nullptr);
    progress_.active = false;
    progress_.cancelled = cancelled;
    progress_.failed = (err_msg != nullptr && err_msg[0] != '\0');
    if (progress_.failed) {
        progress_.error = err_msg;
    }
    generation_++;
    loop_ = nullptr;
    steps_.clear();
    if (on_finished) {
        on_finished(progress_);
    }
}

void FileOpQueue::schedule_next() {
    if (!loop_ || !progress_.active) return;
    uint64_t gen = generation_;
    loop_->post_idle([this, gen]() {
        if (!progress_.active || generation_ != gen) return;
        if (step_chunk()) {
            schedule_next();
        }
    });
}

bool FileOpQueue::step_chunk() {
    if (!progress_.active) {
        return false;
    }
    if (step_idx_ >= steps_.size()) {
        finish(false, nullptr);
        return false;
    }

    const Step &st = steps_[step_idx_];
    progress_.current_item = base_of(st.src.c_str());

    switch (st.kind) {
    case StepKind::Mkdir: {
        if (mkdir(st.dst.c_str(), static_cast<mode_t>(st.mode)) != 0 && errno != EEXIST) {
            finish(false, strerror(errno));
            return false;
        }
        step_idx_++;
        progress_.items_done++;
        break;
    }
    case StepKind::CopySymlink: {
        char link_buf[PATH_MAX];
        ssize_t n = readlink(st.src.c_str(), link_buf, sizeof(link_buf) - 1);
        if (n < 0) {
            finish(false, strerror(errno));
            return false;
        }
        link_buf[n] = '\0';
        if (symlink(link_buf, st.dst.c_str()) != 0) {
            finish(false, strerror(errno));
            return false;
        }
        step_idx_++;
        progress_.items_done++;
        break;
    }
    case StepKind::CopyFile: {
        if (in_fd_ < 0) {
            in_fd_ = open(st.src.c_str(), O_RDONLY);
            if (in_fd_ < 0) {
                finish(false, strerror(errno));
                return false;
            }
            out_fd_ = open(st.dst.c_str(), O_CREAT | O_WRONLY | O_TRUNC,
                           static_cast<mode_t>(st.mode));
            if (out_fd_ < 0) {
                int e = errno;
                close_active_fds(false);
                finish(false, strerror(e));
                return false;
            }
            active_dst_ = st.dst;
        }

        char *buf = static_cast<char *>(malloc(chunk_bytes_));
        if (!buf) {
            finish(false, "Out of memory");
            return false;
        }
        ssize_t n = read(in_fd_, buf, chunk_bytes_);
        if (n < 0) {
            int e = errno;
            free(buf);
            if (e == EINTR) return true;
            finish(false, strerror(e));
            return false;
        }
        if (n == 0) {
            free(buf);
            int close_rc = close(out_fd_);
            out_fd_ = -1;
            close(in_fd_);
            in_fd_ = -1;
            active_dst_.clear();
            if (close_rc != 0) {
                finish(false, strerror(errno));
                return false;
            }
            step_idx_++;
            progress_.items_done++;
        } else {
            ssize_t off = 0;
            while (off < n) {
                ssize_t w = write(out_fd_, buf + off, static_cast<size_t>(n - off));
                if (w < 0) {
                    if (errno == EINTR) continue;
                    int e = errno;
                    free(buf);
                    finish(false, strerror(e));
                    return false;
                }
                off += w;
            }
            free(buf);
            progress_.bytes_done += static_cast<uint64_t>(n);
        }
        break;
    }
    case StepKind::FastRename: {
        if (rename(st.src.c_str(), st.dst.c_str()) != 0) {
            if (errno == EXDEV) {
                ui::String err;
                if (!move_path(st.src.c_str(), st.dst.c_str(), &err)) {
                    finish(false, err.c_str());
                    return false;
                }
            } else {
                finish(false, strerror(errno));
                return false;
            }
        }
        step_idx_++;
        progress_.items_done++;
        break;
    }
    case StepKind::RemoveFile: {
        if (unlink(st.src.c_str()) != 0 && errno != ENOENT) {
            finish(false, strerror(errno));
            return false;
        }
        step_idx_++;
        progress_.items_done++;
        break;
    }
    case StepKind::RemoveDir: {
        if (rmdir(st.src.c_str()) != 0 && errno != ENOENT) {
            finish(false, strerror(errno));
            return false;
        }
        step_idx_++;
        progress_.items_done++;
        break;
    }
    case StepKind::TrashOne: {
        ui::String err;
        if (!trash_->move_to_trash(st.src.c_str(), nullptr, &err)) {
            finish(false, err.c_str());
            return false;
        }
        step_idx_++;
        progress_.items_done++;
        break;
    }
    }

    if (on_progress) {
        on_progress(progress_);
    }
    if (step_idx_ >= steps_.size()) {
        finish(false, nullptr);
        return false;
    }
    return true;
}

/* ---------------- OpProgressDialog ---------------- */

OpProgressDialog::OpProgressDialog()
    : open_host_(nullptr),
      open_(false),
      card_rect_{0, 0, 0, 0},
      bar_(new ui::ProgressBar(0.0f, false)),
      cancel_btn_(new ui::Button(ui::tr("common.cancel"), ui::ButtonVariant::Standard)) {
    add_child(bar_);
    add_child(cancel_btn_);
    cancel_btn_->on_click = [this]() {
        if (on_cancel) on_cancel();
    };
}

OpProgressDialog::~OpProgressDialog() {
    hide();
}

void OpProgressDialog::show(ui::WidgetHost *host) {
    if (!host) return;
    open_host_ = host;
    open_ = true;
    set_visible(true);
    host->push_overlay(this, true);
    host->set_focus(cancel_btn_, false);
}

void OpProgressDialog::hide() {
    if (open_ && open_host_) {
        ui::WidgetHost *h = open_host_;
        open_ = false;
        open_host_ = nullptr;
        h->remove_overlay(this);
    }
}

void OpProgressDialog::update(const OpProgress &p) {
    title_ = op_title(p.kind);
    item_text_ = p.current_item;
    if (p.bytes_total > 0) {
        ui::String done_s = format_size(p.bytes_done, false);
        ui::String tot_s = format_size(p.bytes_total, false);
        detail_text_ = ui::String::format("%zu / %zu  |  %s / %s", p.items_done, p.items_total,
                                          done_s.c_str(), tot_s.c_str());
    } else {
        detail_text_ = ui::String::format("%zu / %zu", p.items_done, p.items_total);
    }
    bar_->set_value(p.fraction());
    invalidate();
}

ui::Size OpProgressDialog::measure(ui::Size available) {
    return available;
}

void OpProgressDialog::arrange(gfx::Rect bounds) {
    Widget::arrange(bounds);
    int32_t cw = ui::clamp(bounds.w - 48, 300, 420);
    int32_t ch = 164;
    card_rect_ = gfx::Rect{bounds.x + (bounds.w - cw) / 2, bounds.y + (bounds.h - ch) / 2, cw, ch};
    bar_->arrange(gfx::Rect{card_rect_.x + 20, card_rect_.y + 84, cw - 40, 8});
    cancel_btn_->arrange(gfx::Rect{card_rect_.x + cw - 108, card_rect_.y + ch - 44, 88, 30});
}

void OpProgressDialog::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rect(bounds_, th.dialog_scrim);

    gfx::Rect phys_card = ctx.to_phys_rect(card_rect_);
    ui::draw_elevation_shadow(ctx.canvas(), phys_card, ctx.to_phys(th.radius_overlay), 3);
    ui::draw_acrylic_surface(ctx.canvas(), phys_card, ctx.to_phys(th.radius_overlay), th);

    const gfx::Font *ft = ui::fonts().get_style(ui::TextStyle::Subtitle, ctx.scale_120());
    const gfx::Font *fb = ui::fonts().get_style(ui::TextStyle::Body, ctx.scale_120());
    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());

    if (ft && ft->valid()) {
        ctx.draw_text(*ft, card_rect_.x + 20, card_rect_.y + 16, title_.c_str(), th.text_primary);
    }
    if (fb && fb->valid() && !item_text_.empty()) {
        if (ctx.push_clip(gfx::Rect{card_rect_.x + 20, card_rect_.y + 46, card_rect_.w - 40, 24})) {
            ctx.draw_text(*fb, card_rect_.x + 20, card_rect_.y + 48, item_text_.c_str(),
                          th.text_primary);
            ctx.pop_clip();
        }
    }
    if (fc && fc->valid() && !detail_text_.empty()) {
        ctx.draw_text(*fc, card_rect_.x + 20, card_rect_.y + 100, detail_text_.c_str(),
                      th.text_secondary);
    }

    paint_children(ctx);
}

ui::Widget *OpProgressDialog::hit_test(int32_t x, int32_t y) {
    if (!visible_) return nullptr;
    if (ui::Widget *ch = hit_test_children(x, y)) return ch;
    return this;
}

bool OpProgressDialog::on_pointer(const ui::PointerEvent &) {
    return true; /* Modal backdrop consumes pointer events. */
}

bool OpProgressDialog::on_key(const ui::KeyEvent &ev) {
    if (ev.kind == ui::KeyEventKind::Down && ev.keycode == KEY_ESC) {
        if (on_cancel) on_cancel();
        return true;
    }
    return false;
}

} // namespace explorer
