#include "file_pane.hpp"

#include "drives.hpp"
#include "font_manager.hpp"
#include "icons.hpp"
#include "nav_chrome.hpp"
#include "theme.hpp"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>

namespace explorer {

namespace {

bool pt_in_r(gfx::Rect r, int32_t x, int32_t y) {
    return r.w > 0 && r.h > 0 && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

char lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

const char *basename_ptr(const char *path) {
    if (!path || !path[0]) return "";
    const char *slash = strrchr(path, '/');
    return slash ? (slash + 1) : path;
}

ui::String parent_rel_dir(const char *rel_path) {
    if (!rel_path || !rel_path[0]) return ui::String(".");
    const char *slash = strrchr(rel_path, '/');
    if (!slash) return ui::String(".");
    return ui::String(rel_path, static_cast<size_t>(slash - rel_path));
}

void format_type_label(const FileEntry &e, char *buf, size_t sz) {
    if (!buf || sz == 0) return;
    if (e.is_dir) {
        snprintf(buf, sz, "%s", loc_str("Folder", "Carpeta"));
        return;
    }
    if (e.is_symlink) {
        snprintf(buf, sz, "%s", loc_str("Link", "Enlace"));
        return;
    }
    if (!e.ext.empty()) {
        size_t n = e.ext.size();
        if (n >= sz) n = sz - 1;
        for (size_t i = 0; i < n; i++) {
            char c = e.ext[i];
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
            buf[i] = c;
        }
        buf[n] = '\0';
        return;
    }
    snprintf(buf, sz, "%s", loc_str("File", "Archivo"));
}

ui::Button *make_tool_btn(const char *label, const char *icon, ui::ButtonVariant variant,
                          int32_t fixed_w = 0) {
    ui::Button *b = new ui::Button(label, variant);
    if (icon && icon[0]) {
        b->set_icon_name(icon);
    }
    b->set_fixed_height(28);
    if (fixed_w > 0) {
        b->set_fixed_width(fixed_w);
        b->set_padding(ui::Insets::symmetric(2, 6));
    } else {
        b->set_padding(ui::Insets::symmetric(2, 10));
    }
    return b;
}

} // namespace

/* ---------------- ActionToolbar ---------------- */

ActionToolbar::ActionToolbar() : view_mode_(ViewMode::Details), show_hidden_(false) {
    set_fixed_height(HEIGHT);
    set_gap(4);
    set_padding(ui::Insets::symmetric(4, 6));
    set_cross_align(ui::Align::Center);

    btn_new_folder_ = make_tool_btn("", "plus", ui::ButtonVariant::Standard);
    btn_new_folder_->on_click = [this]() {
        if (on_new_folder) on_new_folder();
    };
    add_child(btn_new_folder_);

    btn_copy_ = make_tool_btn("", "copy", ui::ButtonVariant::Subtle, 30);
    btn_copy_->on_click = [this]() {
        if (on_copy) on_copy();
    };
    add_child(btn_copy_);

    btn_cut_ = make_tool_btn("", "cut", ui::ButtonVariant::Subtle, 30);
    btn_cut_->on_click = [this]() {
        if (on_cut) on_cut();
    };
    add_child(btn_cut_);

    btn_paste_ = make_tool_btn("", "paste", ui::ButtonVariant::Subtle, 30);
    btn_paste_->on_click = [this]() {
        if (on_paste) on_paste();
    };
    add_child(btn_paste_);

    btn_rename_ = make_tool_btn("", "", ui::ButtonVariant::Subtle);
    btn_rename_->on_click = [this]() {
        if (on_rename) on_rename();
    };
    add_child(btn_rename_);

    btn_trash_ = make_tool_btn("", "close", ui::ButtonVariant::Subtle);
    btn_trash_->on_click = [this]() {
        if (on_trash) on_trash();
    };
    add_child(btn_trash_);

    btn_restore_ = make_tool_btn("", "undo", ui::ButtonVariant::Accent);
    btn_restore_->on_click = [this]() {
        if (on_restore) on_restore();
    };
    btn_restore_->set_visible(false);
    add_child(btn_restore_);

    btn_delete_perm_ = make_tool_btn("", "close", ui::ButtonVariant::Subtle);
    btn_delete_perm_->on_click = [this]() {
        if (on_delete_perm) on_delete_perm();
    };
    btn_delete_perm_->set_visible(false);
    add_child(btn_delete_perm_);

    btn_empty_trash_ = make_tool_btn("", "warning", ui::ButtonVariant::Standard);
    btn_empty_trash_->on_click = [this]() {
        if (on_empty_trash) on_empty_trash();
    };
    btn_empty_trash_->set_visible(false);
    add_child(btn_empty_trash_);

    btn_copy_other_ = make_tool_btn("", "copy", ui::ButtonVariant::Standard);
    btn_copy_other_->on_click = [this]() {
        if (on_copy_other) on_copy_other();
    };
    btn_copy_other_->set_visible(false);
    add_child(btn_copy_other_);

    btn_move_other_ = make_tool_btn("", "cut", ui::ButtonVariant::Standard);
    btn_move_other_->on_click = [this]() {
        if (on_move_other) on_move_other();
    };
    btn_move_other_->set_visible(false);
    add_child(btn_move_other_);

    ui::Widget *sp = new ui::Widget();
    sp->set_flex(1.0f);
    add_child(sp);

    btn_view_ = make_tool_btn("", "apps", ui::ButtonVariant::Subtle);
    btn_view_->on_click = [this]() {
        if (on_toggle_view) on_toggle_view();
    };
    add_child(btn_view_);

    btn_hidden_ = make_tool_btn("", "", ui::ButtonVariant::Subtle);
    btn_hidden_->on_click = [this]() {
        if (on_toggle_hidden) on_toggle_hidden();
    };
    add_child(btn_hidden_);

    refresh_labels();
}

void ActionToolbar::refresh_labels() {
    btn_new_folder_->set_label(loc_str("New", "Nueva"));
    btn_new_folder_->set_accessible_name(loc_str("New Folder", "Nueva carpeta"));
    btn_copy_->set_accessible_name(loc_str("Copy", "Copiar"));
    btn_cut_->set_accessible_name(loc_str("Cut", "Cortar"));
    btn_paste_->set_accessible_name(loc_str("Paste", "Pegar"));
    btn_rename_->set_label(loc_str("Rename", "Renombrar"));
    btn_trash_->set_label(loc_str("Delete", "Eliminar"));

    btn_restore_->set_label(loc_str("Restore", "Restaurar"));
    btn_delete_perm_->set_label(loc_str("Delete", "Eliminar"));
    btn_empty_trash_->set_label(loc_str("Empty Trash", "Vaciar"));

    btn_copy_other_->set_label(loc_str("Copy ->", "Copiar ->"));
    btn_move_other_->set_label(loc_str("Move ->", "Mover ->"));

    if (view_mode_ == ViewMode::Details) {
        btn_view_->set_icon_name("apps");
        btn_view_->set_label(loc_str("Icons", "Iconos"));
    } else {
        btn_view_->set_icon_name("menu");
        btn_view_->set_label(loc_str("Details", "Detalles"));
    }
    btn_hidden_->set_label(loc_str("Hidden", "Ocultos"));
    btn_hidden_->set_variant(show_hidden_ ? ui::ButtonVariant::Accent : ui::ButtonVariant::Subtle);
}

void ActionToolbar::sync_state(bool is_trash, bool has_selection, bool can_paste, bool dual_pane,
                               ViewMode view, bool show_hidden, size_t trash_items) {
    view_mode_ = view;
    show_hidden_ = show_hidden;

    btn_new_folder_->set_visible(!is_trash);
    btn_copy_->set_visible(!is_trash);
    btn_copy_->set_enabled(has_selection);
    btn_cut_->set_visible(!is_trash);
    btn_cut_->set_enabled(has_selection);
    btn_paste_->set_visible(!is_trash);
    btn_paste_->set_enabled(can_paste);
    btn_rename_->set_visible(!is_trash);
    btn_rename_->set_enabled(has_selection);
    btn_trash_->set_visible(!is_trash);
    btn_trash_->set_enabled(has_selection);

    btn_restore_->set_visible(is_trash);
    btn_restore_->set_enabled(has_selection);
    btn_delete_perm_->set_visible(is_trash);
    btn_delete_perm_->set_enabled(has_selection);
    btn_empty_trash_->set_visible(is_trash);
    btn_empty_trash_->set_enabled(trash_items > 0);

    btn_copy_other_->set_visible(dual_pane && !is_trash);
    btn_copy_other_->set_enabled(has_selection);
    btn_move_other_->set_visible(dual_pane && !is_trash);
    btn_move_other_->set_enabled(has_selection);

    refresh_labels();
    invalidate_layout();
    invalidate();
}

void ActionToolbar::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rounded_rect(bounds_, th.radius_card, th.card_bg);
    ctx.stroke_rounded_rect(bounds_, th.radius_card, th.border_width, th.ctrl_border);
    paint_children(ctx);
}

/* ---------------- FilePane ---------------- */

FilePane::FilePane()
    : mode_(PaneMode::Directory),
      view_mode_(ViewMode::Details),
      sort_field_(SortField::Name),
      sort_order_(SortOrder::Ascending),
      show_hidden_(false),
      active_pane_(true),
      dual_pane_mode_(false),
      current_path_("/"),
      disk_valid_(false),
      disk_free_(0),
      disk_total_(0),
      cursor_idx_(-1),
      anchor_idx_(-1),
      hovered_idx_(-1),
      hovered_col_(-1),
      scroll_y_(0),
      vscroll_(nullptr),
      quick_time_(0) {
    focusable_ = true;

    vscroll_ = new ui::ScrollBar(ui::Orientation::Vertical);
    vscroll_->set_visible(false);
    vscroll_->on_scroll = [this](int32_t pos) {
        if (pos != scroll_y_) {
            scroll_y_ = pos;
            invalidate();
        }
    };
    add_child(vscroll_);

    search_.on_batch = [this](size_t) {
        if (mode_ != PaneMode::Search) return;
        size_t n = search_.results().size();
        while (selected_.size() < n) {
            selected_.push_back(0);
        }
        sync_scrollbar();
        invalidate();
        if (on_state_changed) on_state_changed();
    };
    search_.on_done = [this](bool) {
        if (mode_ != PaneMode::Search) return;
        size_t n = search_.results().size();
        while (selected_.size() < n) {
            selected_.push_back(0);
        }
        sync_scrollbar();
        invalidate();
        if (on_state_changed) on_state_changed();
    };
}

FilePane::~FilePane() {
    search_.cancel();
}

void FilePane::push_current_history() {
    HistoryLoc loc;
    loc.path = current_path_;
    loc.is_trash = (mode_ == PaneMode::Trash);
    back_stack_.push_back(ui::move(loc));
    forward_stack_.clear();
}

bool FilePane::navigate(const char *path, bool push_history) {
    ui::String norm = normalize_path(path);
    search_.cancel();

    bool changed = (mode_ != PaneMode::Directory) || (norm != current_path_);
    if (push_history && changed && (!current_path_.empty() || mode_ == PaneMode::Trash)) {
        push_current_history();
    }

    mode_ = PaneMode::Directory;
    current_path_ = ui::move(norm);
    filter_query_.clear();
    quick_buf_.clear();
    cursor_idx_ = -1;
    anchor_idx_ = -1;
    bool ok = load_directory();

    scroll_y_ = 0;
    rebuild_visible();
    if (on_state_changed) on_state_changed();
    return ok;
}

bool FilePane::navigate_trash(const TrashManager &trash, bool push_history) {
    search_.cancel();
    if (push_history && mode_ != PaneMode::Trash) {
        push_current_history();
    }

    mode_ = PaneMode::Trash;
    filter_query_.clear();
    cursor_idx_ = -1;
    anchor_idx_ = -1;
    error_text_.clear();
    trash_items_.clear();
    trash.list_items(&trash_items_);

    scroll_y_ = 0;
    rebuild_visible();
    if (on_state_changed) on_state_changed();
    return true;
}

bool FilePane::refresh(const TrashManager *trash) {
    if (mode_ == PaneMode::Trash) {
        if (!trash) return false;
        trash_items_.clear();
        trash->list_items(&trash_items_);
        error_text_.clear();
        rebuild_visible();
        if (on_state_changed) on_state_changed();
        return true;
    }

    if (mode_ == PaneMode::Search) {
        search_.cancel();
        mode_ = PaneMode::Directory;
    }

    bool ok = load_directory();
    rebuild_visible();
    if (on_state_changed) on_state_changed();
    return ok;
}

bool FilePane::go_back(const TrashManager *trash) {
    if (back_stack_.empty()) return false;
    HistoryLoc cur;
    cur.path = current_path_;
    cur.is_trash = (mode_ == PaneMode::Trash);
    forward_stack_.push_back(ui::move(cur));

    HistoryLoc target = ui::move(back_stack_.back());
    back_stack_.pop_back();
    if (target.is_trash && trash) {
        return navigate_trash(*trash, false);
    }
    return navigate(target.path.c_str(), false);
}

bool FilePane::go_forward(const TrashManager *trash) {
    if (forward_stack_.empty()) return false;
    HistoryLoc cur;
    cur.path = current_path_;
    cur.is_trash = (mode_ == PaneMode::Trash);
    back_stack_.push_back(ui::move(cur));

    HistoryLoc target = ui::move(forward_stack_.back());
    forward_stack_.pop_back();
    if (target.is_trash && trash) {
        return navigate_trash(*trash, false);
    }
    return navigate(target.path.c_str(), false);
}

bool FilePane::can_up() const {
    if (mode_ == PaneMode::Trash) return false;
    if (mode_ == PaneMode::Search) return true;
    return current_path_ != "/";
}

bool FilePane::go_up() {
    if (mode_ == PaneMode::Trash) return false;
    if (mode_ == PaneMode::Search) {
        stop_search();
        return true;
    }
    if (current_path_ == "/") return false;
    ui::String child(basename_ptr(current_path_.c_str()));
    ui::String p = parent_path(current_path_.c_str());
    if (!navigate(p.c_str(), true)) return false;
    for (size_t i = 0; i < visible_indices_.size(); i++) {
        if (all_entries_[visible_indices_[i]].name == child) {
            select_single(static_cast<int32_t>(i));
            break;
        }
    }
    return true;
}

void FilePane::set_filter_query(const char *query) {
    search_.cancel();
    if (mode_ == PaneMode::Search) {
        mode_ = PaneMode::Directory;
    }
    filter_query_ = query ? query : "";
    scroll_y_ = 0;
    rebuild_visible();
    if (on_state_changed) on_state_changed();
}

bool FilePane::start_recursive_search(const char *query, ui::EventLoop *loop) {
    if (!query || !query[0]) {
        stop_search();
        return false;
    }
    if (mode_ == PaneMode::Trash) {
        set_filter_query(query);
        return true;
    }
    filter_query_ = query;
    mode_ = PaneMode::Search;
    error_text_.clear();
    scroll_y_ = 0;
    resize_selection(0);
    bool ok = search_.start(current_path_.c_str(), query, show_hidden_, loop);
    if (!ok) {
        error_text_ = loc_str("Unable to search folder", "No se pudo buscar en la carpeta");
    }
    sync_scrollbar();
    invalidate();
    if (on_state_changed) on_state_changed();
    return ok;
}

void FilePane::stop_search() {
    search_.cancel();
    filter_query_.clear();
    if (mode_ == PaneMode::Search) {
        mode_ = PaneMode::Directory;
    }
    scroll_y_ = 0;
    rebuild_visible();
    if (on_state_changed) on_state_changed();
}

void FilePane::set_view_mode(ViewMode mode) {
    if (view_mode_ != mode) {
        view_mode_ = mode;
        scroll_y_ = 0;
        sync_scrollbar();
        invalidate();
        if (on_state_changed) on_state_changed();
    }
}

void FilePane::set_sort(SortField field, SortOrder order) {
    sort_field_ = field;
    sort_order_ = order;
    if (mode_ == PaneMode::Directory) {
        sort_with_parent_row();
        rebuild_visible();
        if (on_state_changed) on_state_changed();
    } else {
        invalidate();
    }
}

void FilePane::toggle_sort(SortField field) {
    if (sort_field_ == field) {
        set_sort(field, sort_order_ == SortOrder::Ascending ? SortOrder::Descending
                                                            : SortOrder::Ascending);
    } else {
        set_sort(field, SortOrder::Ascending);
    }
}

void FilePane::set_show_hidden(bool show, const TrashManager *trash) {
    if (show_hidden_ == show) return;
    show_hidden_ = show;
    if (mode_ == PaneMode::Directory) {
        refresh(trash);
    } else if (on_state_changed) {
        on_state_changed();
    }
}

void FilePane::set_active_pane(bool active, bool dual_pane_mode) {
    if (active_pane_ != active || dual_pane_mode_ != dual_pane_mode) {
        active_pane_ = active;
        dual_pane_mode_ = dual_pane_mode;
        sync_scrollbar();
        invalidate();
    }
}

/* Reads current_path_, sorts it and prepends the synthetic ".." row (except at "/"). */
bool FilePane::load_directory() {
    error_text_.clear();
    all_entries_.clear();
    ui::String err;
    bool ok = read_directory(current_path_.c_str(), show_hidden_, &all_entries_, &err);
    if (!ok) {
        error_text_ = ui::move(err);
    }
    if (current_path_ != "/") {
        FileEntry up;
        up.name = "..";
        up.full_path = parent_path(current_path_.c_str());
        up.is_dir = true;
        up.is_parent = true;
        all_entries_.insert(0, ui::move(up));
    }
    sort_with_parent_row();
    refresh_disk_space();
    return ok;
}

void FilePane::refresh_disk_space() {
    disk_valid_ = query_disk_space(current_path_.c_str(), &disk_total_, &disk_free_);
}

/* Sorts the real entries while keeping the ".." row pinned at the top. */
void FilePane::sort_with_parent_row() {
    if (all_entries_.empty() || !all_entries_[0].is_parent) {
        sort_entries(all_entries_, sort_field_, sort_order_);
        return;
    }
    FileEntry up = ui::move(all_entries_[0]);
    all_entries_.erase(0);
    sort_entries(all_entries_, sort_field_, sort_order_);
    all_entries_.insert(0, ui::move(up));
}

void FilePane::rebuild_visible() {
    if (mode_ == PaneMode::Directory) {
        filter_entry_indices(all_entries_, filter_query_.c_str(), &visible_indices_);
        resize_selection(visible_indices_.size());
    } else if (mode_ == PaneMode::Trash) {
        trash_visible_.clear();
        for (size_t i = 0; i < trash_items_.size(); i++) {
            const char *bn = basename_ptr(trash_items_[i].original_path.c_str());
            if (filter_query_.empty() || match_name_query(bn, filter_query_.c_str()) ||
                match_name_query(trash_items_[i].original_path.c_str(), filter_query_.c_str())) {
                trash_visible_.push_back(i);
            }
        }
        resize_selection(trash_visible_.size());
    } else {
        resize_selection(search_.results().size());
    }
    sync_scrollbar();
    invalidate();
}

void FilePane::resize_selection(size_t count) {
    selected_.clear();
    selected_.reserve(count);
    for (size_t i = 0; i < count; i++) {
        selected_.push_back(0);
    }
    if (count == 0) {
        cursor_idx_ = -1;
        anchor_idx_ = -1;
    } else {
        if (cursor_idx_ < 0) {
            cursor_idx_ = 0;
        } else if (cursor_idx_ >= static_cast<int32_t>(count)) {
            cursor_idx_ = static_cast<int32_t>(count) - 1;
        }
        if (anchor_idx_ >= static_cast<int32_t>(count)) {
            anchor_idx_ = cursor_idx_;
        }
    }
    hovered_idx_ = -1;
}

void FilePane::clear_selection() {
    for (size_t i = 0; i < selected_.size(); i++) {
        selected_[i] = 0;
    }
    invalidate();
    if (on_state_changed) on_state_changed();
}

void FilePane::select_all() {
    size_t n = visible_count();
    if (selected_.size() != n) resize_selection(n);
    for (size_t i = 0; i < selected_.size(); i++) {
        selected_[i] = 1;
    }
    if (n > 0 && cursor_idx_ < 0) {
        cursor_idx_ = 0;
        anchor_idx_ = 0;
    }
    invalidate();
    if (on_state_changed) on_state_changed();
}

/* Moves the cursor to idx and clears all marks, so idx becomes the only target. */
void FilePane::select_single(int32_t idx) {
    size_t n = visible_count();
    if (selected_.size() != n) resize_selection(n);
    for (size_t i = 0; i < selected_.size(); i++) {
        selected_[i] = 0;
    }
    if (idx >= 0 && static_cast<size_t>(idx) < n) {
        cursor_idx_ = idx;
        anchor_idx_ = idx;
        ensure_index_visible(idx);
    }
    invalidate();
    if (on_state_changed) on_state_changed();
}

void FilePane::toggle_mark(int32_t idx) {
    size_t n = visible_count();
    if (selected_.size() != n) resize_selection(n);
    if (idx < 0 || static_cast<size_t>(idx) >= n) return;
    selected_[static_cast<size_t>(idx)] ^= 1;
    invalidate();
    if (on_state_changed) on_state_changed();
}

void FilePane::invert_marks() {
    size_t n = visible_count();
    if (selected_.size() != n) resize_selection(n);
    for (size_t i = 0; i < n; i++) {
        selected_[i] ^= 1;
    }
    invalidate();
    if (on_state_changed) on_state_changed();
}

bool FilePane::is_selected(size_t idx) const {
    return idx < selected_.size() && selected_[idx] != 0 && !row_is_parent(idx);
}

size_t FilePane::marked_count() const {
    size_t c = 0;
    for (size_t i = 0; i < selected_.size(); i++) {
        if (is_selected(i)) c++;
    }
    return c;
}

bool FilePane::is_target(size_t idx, bool any_marked) const {
    if (any_marked) return is_selected(idx);
    return cursor_idx_ >= 0 && idx == static_cast<size_t>(cursor_idx_) && !row_is_parent(idx);
}

size_t FilePane::selected_count() const {
    size_t marks = marked_count();
    if (marks > 0) return marks;
    return (cursor_idx_ >= 0 && static_cast<size_t>(cursor_idx_) < visible_count() &&
            !row_is_parent(static_cast<size_t>(cursor_idx_)))
               ? 1
               : 0;
}

/* Moves the cursor; with extend_marks every item passed over (inclusive) gets marked. */
void FilePane::move_cursor(int32_t target, bool extend_marks) {
    size_t n = visible_count();
    if (n == 0 || target < 0 || static_cast<size_t>(target) >= n) return;
    if (selected_.size() != n) resize_selection(n);
    if (extend_marks) {
        int32_t from = (cursor_idx_ < 0) ? target : cursor_idx_;
        int32_t lo = ui::min(from, target);
        int32_t hi = ui::max(from, target);
        for (int32_t i = lo; i <= hi; i++) selected_[static_cast<size_t>(i)] = 1;
    }
    cursor_idx_ = target;
    ensure_index_visible(target);
    invalidate();
    if (on_state_changed) on_state_changed();
}

uint64_t FilePane::selected_bytes() const {
    uint64_t total = 0;
    size_t n = visible_count();
    bool any = marked_count() > 0;
    for (size_t i = 0; i < n; i++) {
        if (!is_target(i, any)) continue;
        if (mode_ == PaneMode::Directory) {
            const FileEntry &e = all_entries_[visible_indices_[i]];
            if (!e.is_dir) total += e.size;
        } else if (mode_ == PaneMode::Search) {
            const FileEntry &e = search_.results()[i].entry;
            if (!e.is_dir) total += e.size;
        } else {
            const TrashItem &t = trash_items_[trash_visible_[i]];
            if (!t.is_dir) total += t.size;
        }
    }
    return total;
}

void FilePane::selected_paths(ui::Vec<ui::String> *out) const {
    if (!out) return;
    out->clear();
    size_t n = visible_count();
    bool any = marked_count() > 0;
    for (size_t i = 0; i < n; i++) {
        if (!is_target(i, any)) continue;
        if (mode_ == PaneMode::Directory) {
            out->push_back(all_entries_[visible_indices_[i]].full_path);
        } else if (mode_ == PaneMode::Search) {
            out->push_back(search_.results()[i].entry.full_path);
        } else {
            out->push_back(trash_items_[trash_visible_[i]].files_path);
        }
    }
}

void FilePane::selected_trash_ids(ui::Vec<ui::String> *out) const {
    if (!out) return;
    out->clear();
    if (mode_ != PaneMode::Trash) return;
    size_t n = trash_visible_.size();
    bool any = marked_count() > 0;
    for (size_t i = 0; i < n; i++) {
        if (is_target(i, any)) {
            out->push_back(trash_items_[trash_visible_[i]].trash_id);
        }
    }
}

ui::String FilePane::first_selected_path() const {
    size_t n = visible_count();
    bool any = marked_count() > 0;
    for (size_t i = 0; i < n; i++) {
        if (!is_target(i, any)) continue;
        if (mode_ == PaneMode::Directory) return all_entries_[visible_indices_[i]].full_path;
        if (mode_ == PaneMode::Search) return search_.results()[i].entry.full_path;
        return trash_items_[trash_visible_[i]].files_path;
    }
    return ui::String();
}

ui::String FilePane::first_selected_name() const {
    size_t n = visible_count();
    bool any = marked_count() > 0;
    for (size_t i = 0; i < n; i++) {
        if (!is_target(i, any)) continue;
        if (mode_ == PaneMode::Directory) return all_entries_[visible_indices_[i]].name;
        if (mode_ == PaneMode::Search) return search_.results()[i].entry.name;
        return ui::String(basename_ptr(trash_items_[trash_visible_[i]].original_path.c_str()));
    }
    return ui::String();
}

bool FilePane::first_selected_is_dir() const {
    size_t n = visible_count();
    bool any = marked_count() > 0;
    for (size_t i = 0; i < n; i++) {
        if (!is_target(i, any)) continue;
        if (mode_ == PaneMode::Directory) return all_entries_[visible_indices_[i]].is_dir;
        if (mode_ == PaneMode::Search) return search_.results()[i].entry.is_dir;
        return trash_items_[trash_visible_[i]].is_dir;
    }
    return false;
}

size_t FilePane::visible_count() const {
    if (mode_ == PaneMode::Directory) return visible_indices_.size();
    if (mode_ == PaneMode::Search) return search_.results().size();
    return trash_visible_.size();
}

bool FilePane::row_is_parent(size_t idx) const {
    return mode_ == PaneMode::Directory && idx < visible_indices_.size() &&
           all_entries_[visible_indices_[idx]].is_parent;
}

size_t FilePane::item_count() const {
    size_t n = visible_count();
    return (n > 0 && row_is_parent(0)) ? n - 1 : n;
}

size_t FilePane::total_count() const {
    if (mode_ == PaneMode::Directory) return all_entries_.size();
    if (mode_ == PaneMode::Search) return search_.results().size();
    return trash_items_.size();
}

ui::String FilePane::tab_label() const {
    if (mode_ == PaneMode::Trash) {
        return ui::String(loc_str("Trash", "Papelera"));
    }
    if (mode_ == PaneMode::Search) {
        return ui::String::format("%s: %s", loc_str("Search", "Buscar"), filter_query_.c_str());
    }
    if (current_path_ == "/") return ui::String("/");
    const char *bn = basename_ptr(current_path_.c_str());
    return bn[0] ? ui::String(bn) : current_path_;
}

ui::String FilePane::footer_text() const {
    size_t dirs = 0, files = 0;
    uint64_t total = 0;
    size_t n = visible_count();
    for (size_t i = 0; i < n; i++) {
        if (row_is_parent(i)) continue;
        bool is_dir = false;
        uint64_t size = 0;
        if (mode_ == PaneMode::Directory) {
            const FileEntry &e = all_entries_[visible_indices_[i]];
            is_dir = e.is_dir;
            size = e.size;
        } else if (mode_ == PaneMode::Search) {
            const FileEntry &e = search_.results()[i].entry;
            is_dir = e.is_dir;
            size = e.size;
        } else {
            const TrashItem &t = trash_items_[trash_visible_[i]];
            is_dir = t.is_dir;
            size = t.size;
        }
        if (is_dir) {
            dirs++;
        } else {
            files++;
            total += size;
        }
    }
    ui::String total_s = format_size(total, false);
    size_t marks = marked_count();
    if (marks > 0) {
        ui::String marked_s = format_size(selected_bytes(), false);
        return ui::String::format("%zu %s %zu %s  ·  %s %s %s", marks, loc_str("of", "de"),
                                  dirs + files, loc_str("marked", "marcados"), marked_s.c_str(),
                                  loc_str("of", "de"), total_s.c_str());
    }
    return ui::String::format("%zu %s  ·  %zu %s  ·  %s", dirs,
                              dirs == 1 ? loc_str("folder", "carpeta")
                                        : loc_str("folders", "carpetas"),
                              files,
                              files == 1 ? loc_str("file", "archivo")
                                         : loc_str("files", "archivos"),
                              total_s.c_str());
}

gfx::Rect FilePane::dual_bar_rect() const {
    if (!dual_pane_mode_) return gfx::Rect{bounds_.x, bounds_.y, 0, 0};
    return gfx::Rect{bounds_.x + 1, bounds_.y + 1, ui::max(0, bounds_.w - 2), DUAL_BAR_HEIGHT};
}

gfx::Rect FilePane::footer_rect() const {
    return gfx::Rect{bounds_.x + 1, bounds_.y + bounds_.h - 1 - FOOTER_HEIGHT,
                     ui::max(0, bounds_.w - 2), FOOTER_HEIGHT};
}

/* Top of the column header (Details) or of the item viewport (Icons). */
int32_t FilePane::list_top() const {
    return bounds_.y + 1 + (dual_pane_mode_ ? DUAL_BAR_HEIGHT : 0);
}

int32_t FilePane::list_bottom() const {
    return bounds_.y + bounds_.h - 1 - FOOTER_HEIGHT;
}

gfx::Rect FilePane::header_rect() const {
    if (view_mode_ != ViewMode::Details) return gfx::Rect{bounds_.x, bounds_.y, 0, 0};
    int32_t sb_w = (vscroll_ && vscroll_->visible()) ? SCROLLBAR_W : 0;
    return gfx::Rect{bounds_.x + 1, list_top(), ui::max(0, bounds_.w - 2 - sb_w), HEADER_HEIGHT};
}

gfx::Rect FilePane::viewport_rect() const {
    int32_t top = list_top() + (view_mode_ == ViewMode::Details ? HEADER_HEIGHT : 0);
    int32_t sb_w = (vscroll_ && vscroll_->visible()) ? SCROLLBAR_W : 0;
    int32_t w = ui::max(0, bounds_.w - 2 - sb_w);
    int32_t h = ui::max(0, list_bottom() - top);
    return gfx::Rect{bounds_.x + 1, top, w, h};
}

FilePane::ColumnLayout FilePane::compute_columns(int32_t x, int32_t y, int32_t w,
                                                 int32_t h) const {
    ColumnLayout cl;
    cl.show_date = (w >= 400);
    int32_t size_w = ui::min(80, w / 4);
    int32_t type_w = cl.show_date ? 84 : ui::min(84, w / 4);
    int32_t date_w = cl.show_date ? 124 : 0;
    int32_t name_w = ui::max(80, w - size_w - type_w - date_w);

    int32_t cx = x;
    cl.name_r = gfx::Rect{cx, y, name_w, h};
    cx += name_w;
    if (cl.show_date) {
        cl.date_r = gfx::Rect{cx, y, date_w, h};
        cx += date_w;
    } else {
        cl.date_r = gfx::Rect{0, 0, 0, 0};
    }
    cl.type_r = gfx::Rect{cx, y, type_w, h};
    cx += type_w;
    cl.size_r = gfx::Rect{cx, y, ui::max(0, (x + w) - cx), h};
    return cl;
}

int32_t FilePane::grid_columns(int32_t viewport_w) const {
    int32_t usable = ui::max(TILE_W, viewport_w - 2 * TILE_PAD);
    return ui::max(1, (usable + TILE_GAP) / (TILE_W + TILE_GAP));
}

int32_t FilePane::content_height(int32_t viewport_w) const {
    size_t n = visible_count();
    if (n == 0) return 0;
    if (view_mode_ == ViewMode::Details) {
        return static_cast<int32_t>(n) * ROW_HEIGHT + 8;
    }
    int32_t cols = grid_columns(viewport_w);
    int32_t rows = static_cast<int32_t>((n + static_cast<size_t>(cols) - 1) /
                                        static_cast<size_t>(cols));
    return TILE_PAD * 2 + rows * (TILE_H + TILE_GAP);
}

void FilePane::sync_scrollbar() {
    if (!vscroll_) return;
    int32_t top = list_top() + (view_mode_ == ViewMode::Details ? HEADER_HEIGHT : 0);
    int32_t vp_h = ui::max(1, list_bottom() - top);
    int32_t full_w = ui::max(1, bounds_.w - 2);
    int32_t ch = content_height(full_w);
    bool need_sb = (ch > vp_h);
    if (need_sb) {
        ch = content_height(ui::max(1, full_w - SCROLLBAR_W));
    }
    int32_t max_s = ui::max(0, ch - vp_h);
    scroll_y_ = ui::clamp(scroll_y_, 0, max_s);

    vscroll_->set_visible(need_sb);
    if (need_sb) {
        vscroll_->arrange(gfx::Rect{bounds_.x + bounds_.w - 1 - SCROLLBAR_W, top, SCROLLBAR_W,
                                    vp_h});
        vscroll_->set_metrics(ch, vp_h, scroll_y_);
    }
}

void FilePane::ensure_index_visible(int32_t idx) {
    if (idx < 0) return;
    gfx::Rect vp = viewport_rect();
    if (vp.h <= 0) return;

    int32_t item_top = 0;
    int32_t item_bot = 0;
    if (view_mode_ == ViewMode::Details) {
        item_top = idx * ROW_HEIGHT;
        item_bot = item_top + ROW_HEIGHT;
    } else {
        int32_t cols = grid_columns(vp.w);
        int32_t row = idx / cols;
        item_top = TILE_PAD + row * (TILE_H + TILE_GAP);
        item_bot = item_top + TILE_H;
    }

    if (item_top < scroll_y_) {
        scroll_y_ = item_top;
        sync_scrollbar();
    } else if (item_bot > scroll_y_ + vp.h) {
        scroll_y_ = item_bot - vp.h;
        sync_scrollbar();
    }
}

int32_t FilePane::item_at_point(int32_t x, int32_t y) const {
    gfx::Rect vp = viewport_rect();
    if (!pt_in_r(vp, x, y)) return -1;
    size_t n = visible_count();
    if (n == 0) return -1;

    if (view_mode_ == ViewMode::Details) {
        int32_t rel_y = (y - vp.y) + scroll_y_ - 4;
        if (rel_y < 0) return -1;
        int32_t idx = rel_y / ROW_HEIGHT;
        return (idx >= 0 && static_cast<size_t>(idx) < n) ? idx : -1;
    }

    int32_t cols = grid_columns(vp.w);
    int32_t rel_x = (x - vp.x) - TILE_PAD;
    int32_t rel_y = (y - vp.y) + scroll_y_ - TILE_PAD;
    if (rel_x < 0 || rel_y < 0) return -1;
    int32_t stride_x = TILE_W + TILE_GAP;
    int32_t stride_y = TILE_H + TILE_GAP;
    int32_t col = rel_x / stride_x;
    int32_t row = rel_y / stride_y;
    if (col >= cols) return -1;
    if ((rel_x % stride_x) >= TILE_W || (rel_y % stride_y) >= TILE_H) return -1;
    int32_t idx = row * cols + col;
    return (idx >= 0 && static_cast<size_t>(idx) < n) ? idx : -1;
}

int32_t FilePane::header_col_at_point(int32_t x, int32_t y) const {
    gfx::Rect hr = header_rect();
    if (!pt_in_r(hr, x, y)) return -1;
    ColumnLayout cl = compute_columns(hr.x, hr.y, hr.w, hr.h);
    if (pt_in_r(cl.name_r, x, y)) return 0;
    if (cl.show_date && pt_in_r(cl.date_r, x, y)) return 1;
    if (pt_in_r(cl.type_r, x, y)) return 2;
    if (pt_in_r(cl.size_r, x, y)) return 3;
    return -1;
}

const char *FilePane::icon_for_entry(bool is_dir, const char *ext, uint32_t mode) const {
    if (is_dir) return "folder";
    if (ext && ext[0]) {
        if (strcmp(ext, "sh") == 0) return "terminal";
        if (strcmp(ext, "conf") == 0 || strcmp(ext, "cfg") == 0 || strcmp(ext, "ini") == 0 ||
            strcmp(ext, "json") == 0 || strcmp(ext, "app") == 0) {
            return "settings";
        }
        if (strcmp(ext, "html") == 0 || strcmp(ext, "htm") == 0 || strcmp(ext, "css") == 0) {
            return "globe";
        }
        if (strcmp(ext, "wav") == 0 || strcmp(ext, "mp3") == 0 || strcmp(ext, "ogg") == 0 ||
            strcmp(ext, "flac") == 0) {
            return "volume";
        }
    }
    if ((mode & 0111u) != 0) return "terminal";
    return "file";
}

bool FilePane::cursor_entry(ui::String *path, bool *is_dir) const {
    if (cursor_idx_ < 0 || static_cast<size_t>(cursor_idx_) >= visible_count()) return false;
    size_t i = static_cast<size_t>(cursor_idx_);
    if (mode_ == PaneMode::Directory) {
        const FileEntry &e = all_entries_[visible_indices_[i]];
        *path = e.full_path;
        *is_dir = e.is_dir;
    } else if (mode_ == PaneMode::Search) {
        *path = search_.results()[i].entry.full_path;
        *is_dir = search_.results()[i].entry.is_dir;
    } else {
        return false;
    }
    return true;
}

void FilePane::activate_cursor() {
    activate_index(cursor_idx_);
}

const char *FilePane::row_name(size_t idx) const {
    if (mode_ == PaneMode::Directory) return all_entries_[visible_indices_[idx]].name.c_str();
    if (mode_ == PaneMode::Search) return search_.results()[idx].entry.name.c_str();
    return basename_ptr(trash_items_[trash_visible_[idx]].original_path.c_str());
}

/* Total Commander quick search: printable keys build a prefix (reset after 1 s idle)
 * and move the cursor to the first name starting with it, case-insensitively. */
bool FilePane::quick_search_key(const ui::KeyEvent &ev) {
    if (ev.utf8_len == 0 || static_cast<unsigned char>(ev.utf8[0]) < 0x21 || ev.utf8[0] == 0x7f) {
        return false;
    }
    if (ev.time_ms - quick_time_ > 1000u) quick_buf_.clear();
    quick_time_ = ev.time_ms;
    ui::String next = quick_buf_;
    next.append(ev.utf8, ev.utf8_len);

    size_t n = visible_count();
    for (size_t i = 0; i < n; i++) {
        if (row_is_parent(i)) continue;
        const char *name = row_name(i);
        size_t k = 0;
        while (k < next.size() && name[k] &&
               lower_ascii(name[k]) == lower_ascii(next[k])) {
            k++;
        }
        if (k == next.size()) {
            quick_buf_ = ui::move(next);
            move_cursor(static_cast<int32_t>(i), false);
            return true;
        }
    }
    invalidate(); /* no match: keep the previous prefix */
    return true;
}

void FilePane::activate_index(int32_t idx) {
    if (idx < 0 || static_cast<size_t>(idx) >= visible_count()) return;
    if (mode_ == PaneMode::Trash) {
        return; /* Trash items are restored or deleted via toolbar/context menu. */
    }
    const FileEntry &e = (mode_ == PaneMode::Directory)
                             ? all_entries_[visible_indices_[static_cast<size_t>(idx)]]
                             : search_.results()[static_cast<size_t>(idx)].entry;
    if (e.is_parent) {
        go_up();
    } else if (e.is_dir) {
        navigate(e.full_path.c_str(), true);
    } else if (on_open_file) {
        on_open_file(e.full_path.c_str(), false);
    }
}

ui::Size FilePane::measure(ui::Size available) {
    measured_size_ = apply_constraints(ui::Size{ui::max(220, available.w), ui::max(160, available.h)});
    return measured_size_;
}

void FilePane::arrange(gfx::Rect bounds) {
    Widget::arrange(bounds);
    sync_scrollbar();
}

ui::Widget *FilePane::hit_test(int32_t x, int32_t y) {
    if (!visible_ || !pt_in_r(bounds_, x, y)) return nullptr;
    if (vscroll_ && vscroll_->visible() && pt_in_r(vscroll_->bounds(), x, y)) {
        return vscroll_;
    }
    return this;
}

void FilePane::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    gfx::Color border_col = (dual_pane_mode_ && active_pane_) ? th.accent : th.ctrl_border;
    ctx.fill_rounded_rect(bounds_, th.radius_card, th.card_bg);
    ctx.stroke_rounded_rect(bounds_, th.radius_card, th.border_width, border_col);

    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    const gfx::Font *fb = ui::fonts().get_style(ui::TextStyle::Body, ctx.scale_120());
    int32_t lh_c = fc ? ui::phys_to_logical(fc->line_height(), ctx.scale_120()) : 14;
    int32_t lh_b = fb ? ui::phys_to_logical(fb->line_height(), ctx.scale_120()) : 16;

    /* Dual-pane header: location icon, path and a free-space pill. */
    if (dual_pane_mode_) {
        gfx::Rect dr = dual_bar_rect();
        ctx.fill_rect(dr, active_pane_ ? th.accent_subtle : th.card_bg_secondary);
        if (active_pane_) {
            ctx.fill_rect(gfx::Rect{dr.x + 8, dr.y, ui::max(0, dr.w - 16), 2}, th.accent);
        }
        ctx.fill_rect(gfx::Rect{dr.x, dr.y + dr.h - 1, dr.w, 1}, th.divider);
        gfx::Color fg = active_pane_ ? th.accent : th.text_secondary;
        const char *ico = (mode_ == PaneMode::Trash)    ? "warning"
                          : (mode_ == PaneMode::Search) ? "search"
                                                        : "folder";
        ui::icons().draw(ctx, ico, dr.x + 10, dr.y + (dr.h - 14) / 2, 14, fg);

        int32_t pill_x = dr.x + dr.w;
        if (fc && fc->valid() && disk_valid_ && mode_ != PaneMode::Trash) {
            ui::String free_s = ui::String::format(
                "%s %s", format_size(disk_free_, false).c_str(), loc_str("free", "libres"));
            gfx::TextMetrics fm = ui::fonts().measure_style(ui::TextStyle::Caption, free_s.c_str());
            gfx::Rect pill{dr.x + dr.w - fm.width - 26, dr.y + 5, fm.width + 18, dr.h - 10};
            if (pill.x > dr.x + 120) {
                ctx.fill_rounded_rect(pill, pill.h / 2, th.card_bg);
                ctx.stroke_rounded_rect(pill, pill.h / 2, 1, th.ctrl_border);
                ctx.draw_text(*fc, pill.x + 9, dr.y + (dr.h - lh_c) / 2, free_s.c_str(),
                              th.text_secondary);
                pill_x = pill.x;
            }
        }
        if (fc && fc->valid() &&
            ctx.push_clip(gfx::Rect{dr.x + 30, dr.y, ui::max(0, pill_x - dr.x - 38), dr.h})) {
            const char *lbl = (mode_ == PaneMode::Trash) ? loc_str("Trash", "Papelera")
                                                         : current_path_.c_str();
            ctx.draw_text(*fc, dr.x + 30, dr.y + (dr.h - lh_c) / 2, lbl, fg);
            ctx.pop_clip();
        }
    }

    /* Footer: folder/file counts and sizes, or the marked summary. */
    {
        gfx::Rect fr = footer_rect();
        ctx.fill_rect(fr, th.card_bg_secondary);
        ctx.fill_rect(gfx::Rect{fr.x, fr.y, fr.w, 1}, th.divider);
        if (fc && fc->valid() && ctx.push_clip(gfx::Rect{fr.x + 10, fr.y, ui::max(0, fr.w - 20), fr.h})) {
            ui::String ft = footer_text();
            ctx.draw_text(*fc, fr.x + 10, fr.y + (fr.h - lh_c) / 2, ft.c_str(),
                          marked_count() > 0 ? th.accent : th.text_secondary);
            ctx.pop_clip();
        }
        if (!quick_buf_.empty() && fc && fc->valid()) {
            ui::String qs = ui::String::format("%s %s", loc_str("Go to", "Ir a"), quick_buf_.c_str());
            gfx::TextMetrics qm = ui::fonts().measure_style(ui::TextStyle::Caption, qs.c_str());
            gfx::Rect pill{fr.x + fr.w - qm.width - 28, fr.y + 3, qm.width + 18, fr.h - 6};
            ctx.fill_rounded_rect(pill, pill.h / 2, th.accent);
            ctx.draw_text(*fc, pill.x + 9, fr.y + (fr.h - lh_c) / 2, qs.c_str(), th.text_on_accent);
        }
        /* Header and footer fills cover the card's rounded border: trace it again. */
        ctx.stroke_rounded_rect(bounds_, th.radius_card, th.border_width, border_col);
    }

    gfx::Rect vp = viewport_rect();

    if (view_mode_ == ViewMode::Details) {
        paint_details(ctx, vp);
    } else {
        paint_icons(ctx, vp);
    }

    /* Error or empty placeholder centered inside viewport. */
    if (!error_text_.empty() || visible_count() == 0) {
        if (fb && fb->valid() && ctx.push_clip(vp)) {
            const char *msg = nullptr;
            gfx::Color col = th.text_secondary;
            if (!error_text_.empty()) {
                msg = error_text_.c_str();
                col = th.danger;
            } else if (mode_ == PaneMode::Search && search_.running()) {
                msg = loc_str("Searching...", "Buscando...");
            } else if (!filter_query_.empty() || mode_ == PaneMode::Search) {
                msg = loc_str("No matching items", "No hay coincidencias");
            } else if (mode_ == PaneMode::Trash) {
                msg = loc_str("Trash is empty", "La papelera está vacía");
            } else {
                msg = loc_str("This folder is empty", "Esta carpeta está vacía");
            }
            gfx::TextMetrics tm = ui::fonts().measure_style(ui::TextStyle::Body, msg);
            int32_t tx = vp.x + ui::max(8, (vp.w - tm.width) / 2);
            int32_t ty = vp.y + ui::max(12, (vp.h - lh_b) / 2);
            ctx.draw_text(*fb, tx, ty, msg, col);
            ctx.pop_clip();
        }
    }

    paint_children(ctx);

    if (focused_ && focus_visible_) {
        ui::draw_focus_indicator(ctx, bounds_, th.radius_card);
    }
}

void FilePane::paint_details(ui::PaintContext &ctx, gfx::Rect vp) {
    const ui::ThemeTokens &th = ui::active_theme();
    const gfx::Font *fb = ui::fonts().get_style(ui::TextStyle::Body, ctx.scale_120());
    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    int32_t lh_b = fb ? ui::phys_to_logical(fb->line_height(), ctx.scale_120()) : 16;
    int32_t lh_c = fc ? ui::phys_to_logical(fc->line_height(), ctx.scale_120()) : 14;

    /* Column headers */
    gfx::Rect hr = header_rect();
    ColumnLayout hc = compute_columns(hr.x, hr.y, hr.w, hr.h);
    ctx.fill_rect(hr, th.card_bg_secondary);
    ctx.fill_rect(gfx::Rect{hr.x, hr.y + hr.h - 1, hr.w, 1}, th.divider);

    auto draw_col_hdr = [&](int32_t col_idx, gfx::Rect r, const char *label, SortField sf,
                            bool sortable) {
        if (r.w <= 0) return;
        if (hovered_col_ == col_idx && sortable) {
            ctx.fill_rect(r, th.ctrl_hover);
        }
        bool is_sorted = sortable && (sort_field_ == sf);
        char hbuf[48];
        if (is_sorted) {
            snprintf(hbuf, sizeof(hbuf), "%s %s", label,
                     sort_order_ == SortOrder::Ascending ? "^" : "v");
        } else {
            snprintf(hbuf, sizeof(hbuf), "%s", label);
        }
        if (fc && fc->valid() && ctx.push_clip(gfx::Rect{r.x + 8, r.y, ui::max(0, r.w - 12), r.h})) {
            ctx.draw_text(*fc, r.x + 8, r.y + (r.h - lh_c) / 2, hbuf,
                          is_sorted ? th.accent : th.text_secondary);
            ctx.pop_clip();
        }
        if (col_idx > 0) {
            ctx.fill_rect(gfx::Rect{r.x, r.y + 6, 1, ui::max(0, r.h - 12)}, th.divider);
        }
    };

    bool sortable = (mode_ == PaneMode::Directory);
    draw_col_hdr(0, hc.name_r, loc_str("Name", "Nombre"), SortField::Name, sortable);
    if (hc.show_date) {
        draw_col_hdr(1, hc.date_r,
                     mode_ == PaneMode::Trash ? loc_str("Deleted", "Eliminado")
                                              : loc_str("Modified", "Modificado"),
                     SortField::Modified, sortable);
    }
    const char *type_hdr = (mode_ == PaneMode::Trash)
                               ? loc_str("Original path", "Ruta original")
                               : ((mode_ == PaneMode::Search) ? loc_str("Location", "Ubicación")
                                                              : loc_str("Type", "Tipo"));
    draw_col_hdr(2, hc.type_r, type_hdr, SortField::Type, sortable);
    draw_col_hdr(3, hc.size_r, loc_str("Size", "Tamaño"), SortField::Size, sortable);

    /* Virtualized rows */
    size_t n = visible_count();
    if (n == 0 || vp.w <= 0 || vp.h <= 0) return;

    int32_t first = ui::max(0, (scroll_y_ - 4) / ROW_HEIGHT);
    int32_t last = ui::min(static_cast<int32_t>(n) - 1, (scroll_y_ + vp.h) / ROW_HEIGHT + 1);

    if (!ctx.push_clip(vp)) return;

    for (int32_t i = first; i <= last; i++) {
        size_t ui_idx = static_cast<size_t>(i);
        int32_t ry = vp.y + 4 + i * ROW_HEIGHT - scroll_y_;
        gfx::Rect row_r{vp.x + 4, ry + 1, ui::max(0, vp.w - 8), ROW_HEIGHT - 2};

        bool sel = is_selected(ui_idx);
        bool hov = (i == hovered_idx_);
        bool cur = (i == cursor_idx_);
        if (sel) {
            ctx.fill_rounded_rect(row_r, th.radius_control, th.selection_bg);
            ctx.fill_rounded_rect(gfx::Rect{row_r.x + 1, row_r.y + 5, 3, row_r.h - 10}, 2,
                                  th.accent);
        } else if (cur && active_pane_) {
            ctx.fill_rounded_rect(row_r, th.radius_control, th.accent_subtle);
        } else if (hov) {
            ctx.fill_rounded_rect(row_r, th.radius_control, th.ctrl_hover);
        }
        if (cur) {
            ctx.stroke_rounded_rect(row_r, th.radius_control, 1,
                                    active_pane_ ? th.accent : th.ctrl_border_strong);
        }

        ColumnLayout rc = compute_columns(vp.x, ry, vp.w, ROW_HEIGHT);

        const char *name_s = "";
        bool is_dir = false;
        bool is_hidden = false;
        const char *ext_s = "";
        uint32_t mode_bits = 0;
        ui::String date_s;
        ui::String type_s;
        ui::String size_s;

        if (mode_ == PaneMode::Directory) {
            const FileEntry &e = all_entries_[visible_indices_[ui_idx]];
            name_s = e.name.c_str();
            is_dir = e.is_dir;
            is_hidden = e.is_hidden;
            ext_s = e.ext.c_str();
            mode_bits = e.mode;
            if (!e.is_parent) {
                if (hc.show_date) date_s = format_mtime(e.mtime);
                char tbuf[32];
                format_type_label(e, tbuf, sizeof(tbuf));
                type_s = tbuf;
                size_s = format_size(e.size, e.is_dir);
            }
        } else if (mode_ == PaneMode::Search) {
            const SearchResult &sr = search_.results()[ui_idx];
            name_s = sr.entry.name.c_str();
            is_dir = sr.entry.is_dir;
            is_hidden = sr.entry.is_hidden;
            ext_s = sr.entry.ext.c_str();
            mode_bits = sr.entry.mode;
            if (hc.show_date) date_s = format_mtime(sr.entry.mtime);
            type_s = parent_rel_dir(sr.rel_path.c_str());
            size_s = format_size(sr.entry.size, sr.entry.is_dir);
        } else {
            const TrashItem &ti = trash_items_[trash_visible_[ui_idx]];
            name_s = basename_ptr(ti.original_path.c_str());
            is_dir = ti.is_dir;
            if (hc.show_date) date_s = ti.deletion_date;
            type_s = ti.original_path;
            size_s = format_size(ti.size, ti.is_dir);
        }

        const char *ico = row_is_parent(ui_idx) ? "undo" : icon_for_entry(is_dir, ext_s, mode_bits);
        gfx::Color ico_col = is_dir ? th.accent : (is_hidden ? th.text_disabled : th.text_secondary);
        gfx::Color name_col = sel ? th.accent : (is_hidden ? th.text_secondary : th.text_primary);

        ui::icons().draw(ctx, ico, rc.name_r.x + 12, ry + (ROW_HEIGHT - 16) / 2, 16, ico_col);

        if (fb && fb->valid() &&
            ctx.push_clip(gfx::Rect{rc.name_r.x + 34, ry, ui::max(0, rc.name_r.w - 40),
                                    ROW_HEIGHT})) {
            ctx.draw_text(*fb, rc.name_r.x + 34, ry + (ROW_HEIGHT - lh_b) / 2, name_s, name_col);
            ctx.pop_clip();
        }

        if (fc && fc->valid()) {
            if (rc.show_date &&
                ctx.push_clip(gfx::Rect{rc.date_r.x + 8, ry, ui::max(0, rc.date_r.w - 12),
                                        ROW_HEIGHT})) {
                ctx.draw_text(*fc, rc.date_r.x + 8, ry + (ROW_HEIGHT - lh_c) / 2, date_s.c_str(),
                              th.text_secondary);
                ctx.pop_clip();
            }
            if (ctx.push_clip(gfx::Rect{rc.type_r.x + 8, ry, ui::max(0, rc.type_r.w - 12),
                                        ROW_HEIGHT})) {
                ctx.draw_text(*fc, rc.type_r.x + 8, ry + (ROW_HEIGHT - lh_c) / 2, type_s.c_str(),
                              th.text_secondary);
                ctx.pop_clip();
            }
            if (ctx.push_clip(gfx::Rect{rc.size_r.x + 4, ry, ui::max(0, rc.size_r.w - 12),
                                        ROW_HEIGHT})) {
                gfx::TextMetrics sm = ui::fonts().measure_style(ui::TextStyle::Caption, size_s.c_str());
                int32_t sx = rc.size_r.x + ui::max(4, rc.size_r.w - 12 - sm.width);
                ctx.draw_text(*fc, sx, ry + (ROW_HEIGHT - lh_c) / 2, size_s.c_str(),
                              th.text_secondary);
                ctx.pop_clip();
            }
        }

        if (focused_ && focus_visible_ && i == cursor_idx_) {
            ui::draw_focus_indicator(ctx, row_r, th.radius_control);
        }
    }

    ctx.pop_clip();
}

void FilePane::paint_icons(ui::PaintContext &ctx, gfx::Rect vp) {
    const ui::ThemeTokens &th = ui::active_theme();
    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    int32_t lh_c = fc ? ui::phys_to_logical(fc->line_height(), ctx.scale_120()) : 14;

    size_t n = visible_count();
    if (n == 0 || vp.w <= 0 || vp.h <= 0) return;

    int32_t cols = grid_columns(vp.w);
    int32_t stride_x = TILE_W + TILE_GAP;
    int32_t stride_y = TILE_H + TILE_GAP;
    int32_t first_row = ui::max(0, (scroll_y_ - TILE_PAD) / stride_y);
    int32_t last_row = (scroll_y_ + vp.h) / stride_y + 1;

    if (!ctx.push_clip(vp)) return;

    for (int32_t r = first_row; r <= last_row; r++) {
        int32_t ty = vp.y + TILE_PAD + r * stride_y - scroll_y_;
        for (int32_t c = 0; c < cols; c++) {
            int32_t idx = r * cols + c;
            if (static_cast<size_t>(idx) >= n) break;
            size_t ui_idx = static_cast<size_t>(idx);
            int32_t tx = vp.x + TILE_PAD + c * stride_x;
            gfx::Rect tr{tx, ty, TILE_W, TILE_H};

            bool sel = is_selected(ui_idx);
            bool hov = (idx == hovered_idx_);
            bool cur = (idx == cursor_idx_);
            if (sel) {
                ctx.fill_rounded_rect(tr, th.radius_card, th.selection_bg);
            } else if (cur && active_pane_) {
                ctx.fill_rounded_rect(tr, th.radius_card, th.accent_subtle);
            } else if (hov) {
                ctx.fill_rounded_rect(tr, th.radius_card, th.ctrl_hover);
            }
            if (cur || sel) {
                ctx.stroke_rounded_rect(tr, th.radius_card, 1,
                                        (cur && !active_pane_) ? th.ctrl_border_strong : th.accent);
            }

            const char *name_s = "";
            bool is_dir = false;
            bool is_hidden = false;
            const char *ext_s = "";
            uint32_t mode_bits = 0;
            if (mode_ == PaneMode::Directory) {
                const FileEntry &e = all_entries_[visible_indices_[ui_idx]];
                name_s = e.name.c_str();
                is_dir = e.is_dir;
                is_hidden = e.is_hidden;
                ext_s = e.ext.c_str();
                mode_bits = e.mode;
            } else if (mode_ == PaneMode::Search) {
                const FileEntry &e = search_.results()[ui_idx].entry;
                name_s = e.name.c_str();
                is_dir = e.is_dir;
                is_hidden = e.is_hidden;
                ext_s = e.ext.c_str();
                mode_bits = e.mode;
            } else {
                const TrashItem &ti = trash_items_[trash_visible_[ui_idx]];
                name_s = basename_ptr(ti.original_path.c_str());
                is_dir = ti.is_dir;
            }

            const char *ico = row_is_parent(ui_idx) ? "undo" : icon_for_entry(is_dir, ext_s, mode_bits);
            gfx::Color ico_col =
                is_dir ? th.accent : (is_hidden ? th.text_disabled : th.text_secondary);
            ui::icons().draw(ctx, ico, tr.x + (tr.w - 32) / 2, tr.y + 12, 32, ico_col);

            if (fc && fc->valid()) {
                gfx::Rect lbl_r{tr.x + 4, tr.y + 50, tr.w - 8, tr.h - 54};
                if (ctx.push_clip(lbl_r)) {
                    gfx::TextMetrics tm = ui::fonts().measure_style(ui::TextStyle::Caption, name_s);
                    int32_t lx = lbl_r.x + ui::max(0, (lbl_r.w - tm.width) / 2);
                    int32_t ly = lbl_r.y + ui::max(0, (lbl_r.h - lh_c) / 2);
                    ctx.draw_text(*fc, lx, ly, name_s,
                                  sel ? th.accent
                                      : (is_hidden ? th.text_secondary : th.text_primary));
                    ctx.pop_clip();
                }
            }

            if (focused_ && focus_visible_ && idx == cursor_idx_) {
                ui::draw_focus_indicator(ctx, tr, th.radius_card);
            }
        }
    }

    ctx.pop_clip();
}

bool FilePane::on_pointer(const ui::PointerEvent &ev) {
    if (ev.kind == ui::PointerEventKind::Leave) {
        if (hovered_idx_ != -1 || hovered_col_ != -1) {
            hovered_idx_ = -1;
            hovered_col_ = -1;
            invalidate();
        }
        return false;
    }

    if (ev.kind == ui::PointerEventKind::Motion) {
        int32_t nc = header_col_at_point(ev.x, ev.y);
        int32_t ni = (nc >= 0) ? -1 : item_at_point(ev.x, ev.y);
        if (nc != hovered_col_ || ni != hovered_idx_) {
            hovered_col_ = nc;
            hovered_idx_ = ni;
            invalidate();
        }
        return true;
    }

    if (ev.kind == ui::PointerEventKind::Down) {
        if (on_activate_pane) on_activate_pane();

        if (ev.button == ui::MouseButton::Left) {
            int32_t hc = header_col_at_point(ev.x, ev.y);
            if (hc >= 0 && mode_ == PaneMode::Directory) {
                static const SortField kMap[4] = {SortField::Name, SortField::Modified,
                                                  SortField::Type, SortField::Size};
                toggle_sort(kMap[hc]);
                return true;
            }

            int32_t idx = item_at_point(ev.x, ev.y);
            if (idx < 0) {
                clear_selection();
                return true;
            }

            size_t n = visible_count();
            if (selected_.size() != n) resize_selection(n);

            bool ctrl = (ev.modifiers & ui::MOD_CTRL) != 0;
            bool shift = (ev.modifiers & ui::MOD_SHIFT) != 0;
            if (ctrl) {
                selected_[static_cast<size_t>(idx)] ^= 1;
                anchor_idx_ = idx;
            } else if (shift && anchor_idx_ >= 0 && static_cast<size_t>(anchor_idx_) < n) {
                int32_t lo = ui::min(anchor_idx_, idx);
                int32_t hi = ui::max(anchor_idx_, idx);
                for (int32_t i = lo; i <= hi; i++) {
                    selected_[static_cast<size_t>(i)] = 1;
                }
            } else {
                /* Plain click clears marks: the item under the cursor becomes the target. */
                for (size_t i = 0; i < n; i++) selected_[i] = 0;
                anchor_idx_ = idx;
            }
            cursor_idx_ = idx;
            invalidate();
            if (on_state_changed) on_state_changed();

            if (!ctrl && !shift && ev.click_count >= 2) {
                activate_index(idx);
            }
            return true;
        }

        if (ev.button == ui::MouseButton::Right) {
            int32_t idx = item_at_point(ev.x, ev.y);
            if (idx >= 0 && !is_selected(static_cast<size_t>(idx))) {
                select_single(idx);
            }
            if (on_context_menu) {
                on_context_menu(ev.x, ev.y);
            }
            return true;
        }
    }

    return false;
}

bool FilePane::on_wheel(const ui::WheelEvent &ev) {
    if (ev.dy == 0) return false;
    gfx::Rect vp = viewport_rect();
    int32_t ch = content_height(vp.w);
    int32_t max_s = ui::max(0, ch - vp.h);
    int32_t step = (view_mode_ == ViewMode::Details) ? (ROW_HEIGHT * 2) : ((TILE_H + TILE_GAP) / 2);
    int32_t next = ui::clamp(scroll_y_ + (ev.dy > 0 ? step : -step), 0, max_s);
    if (next != scroll_y_) {
        scroll_y_ = next;
        sync_scrollbar();
        invalidate();
    }
    return true;
}

bool FilePane::on_key(const ui::KeyEvent &ev) {
    if (ev.kind != ui::KeyEventKind::Down) return false;

    bool ctrl = (ev.modifiers & ui::MOD_CTRL) != 0;
    bool shift = (ev.modifiers & ui::MOD_SHIFT) != 0;

    if (ctrl && ev.keycode == KEY_A) {
        select_all();
        return true;
    }

    if (ev.keycode == KEY_BACKSPACE) {
        return go_up();
    }

    if (ev.keycode == KEY_DELETE) {
        if (selected_count() > 0 && on_request_delete) {
            on_request_delete(shift);
        }
        return true;
    }

    if (ev.keycode == KEY_F2) {
        if (selected_count() > 0 && on_request_rename) {
            on_request_rename();
        }
        return true;
    }

    if (ev.keycode == KEY_ENTER || ev.keycode == KEY_KPENTER) {
        if (cursor_idx_ >= 0) {
            activate_index(cursor_idx_);
            return true;
        }
        return false;
    }

    size_t n = visible_count();
    if (n == 0) return false;
    int32_t last = static_cast<int32_t>(n) - 1;
    int32_t cols = (view_mode_ == ViewMode::Icons) ? grid_columns(viewport_rect().w) : 1;
    int32_t page_items = ui::max(1, viewport_rect().h /
                                        ((view_mode_ == ViewMode::Details) ? ROW_HEIGHT
                                                                           : (TILE_H + TILE_GAP))) *
                         cols;

    int32_t target = -2;
    int32_t cur = (cursor_idx_ < 0) ? 0 : cursor_idx_;
    if (ev.keycode == KEY_DOWN) {
        target = (cursor_idx_ < 0) ? 0 : ui::min(last, cur + cols);
    } else if (ev.keycode == KEY_UP) {
        target = (cursor_idx_ < 0) ? 0 : ui::max(0, cur - cols);
    } else if (ev.keycode == KEY_RIGHT && view_mode_ == ViewMode::Icons) {
        target = (cursor_idx_ < 0) ? 0 : ui::min(last, cur + 1);
    } else if (ev.keycode == KEY_LEFT && view_mode_ == ViewMode::Icons) {
        target = (cursor_idx_ < 0) ? 0 : ui::max(0, cur - 1);
    } else if (ev.keycode == KEY_HOME) {
        target = 0;
    } else if (ev.keycode == KEY_END) {
        target = last;
    } else if (ev.keycode == KEY_PAGEUP) {
        target = ui::max(0, cur - page_items);
    } else if (ev.keycode == KEY_PAGEDOWN) {
        target = ui::min(last, cur + page_items);
    }

    if (target >= 0) {
        move_cursor(target, shift);
        return true;
    }

    if (ev.keycode == KEY_ESC && !quick_buf_.empty()) {
        quick_buf_.clear();
        invalidate();
        return true;
    }

    /* Total Commander marking keys. */
    if (ev.keycode == KEY_INSERT) {
        toggle_mark(cur);
        move_cursor(ui::min(last, cur + 1), false);
        return true;
    }
    if (ev.keycode == KEY_SPACE && !ctrl) {
        toggle_mark(cur);
        return true;
    }
    if (ev.keycode == KEY_KPPLUS) {
        select_all();
        return true;
    }
    if (ev.keycode == KEY_KPMINUS) {
        clear_selection();
        return true;
    }
    if (ev.keycode == KEY_KPASTERISK) {
        invert_marks();
        return true;
    }

    bool alt = (ev.modifiers & ui::MOD_ALT) != 0;
    if (!ctrl && !alt && quick_search_key(ev)) return true;

    return false;
}

void FilePane::on_hover_changed(bool hovered) {
    if (!hovered && (hovered_idx_ != -1 || hovered_col_ != -1)) {
        hovered_idx_ = -1;
        hovered_col_ = -1;
        invalidate();
    }
}

} // namespace explorer
