#include "a11y.hpp"
#include "app.hpp"
#include "assoc.hpp"
#include "drives.hpp"
#include "file_ops.hpp"
#include "file_pane.hpp"
#include "fkey_bar.hpp"
#include "font_manager.hpp"
#include "fs_model.hpp"
#include "i18n.hpp"
#include "nav_chrome.hpp"
#include "sidebar.hpp"
#include "status_bar.hpp"
#include "theme.hpp"
#include "trash.hpp"
#include "widgets.hpp"

#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

struct Options {
    bool has_theme = false;
    ui::ThemeMode theme = ui::ThemeMode::Light;
    bool has_accent = false;
    gfx::Color accent = ui::DEFAULT_ACCENT_LIGHT;
    const char *lang = nullptr;
    float text_scale = 1.0f;
    int32_t width = 920;
    int32_t height = 600;
    bool maximized = false;
    bool no_anim = false;
    bool dual_pane = true;
    explorer::ViewMode view = explorer::ViewMode::Details;
    bool verbose = false;
    const char *start_path = nullptr;
};

bool read_trimmed_line(const char *path, char *buf, size_t sz) {
    if (!path || !buf || sz == 0) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = (fgets(buf, static_cast<int>(sz), f) != nullptr);
    fclose(f);
    if (!ok) {
        buf[0] = '\0';
        return false;
    }
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }
    return len > 0;
}

bool parse_hex_color(const char *s, gfx::Color *out) {
    if (!s || !out) return false;
    if (s[0] == '#') s++;
    if (strlen(s) != 6) return false;
    char *end = nullptr;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end != '\0') return false;
    *out = gfx::Color::rgb(static_cast<uint8_t>((v >> 16) & 0xffu),
                           static_cast<uint8_t>((v >> 8) & 0xffu),
                           static_cast<uint8_t>(v & 0xffu));
    return true;
}

bool parse_theme_mode(const char *s, ui::ThemeMode *out) {
    if (!s || !out) return false;
    if (strcmp(s, "light") == 0) {
        *out = ui::ThemeMode::Light;
        return true;
    }
    if (strcmp(s, "dark") == 0) {
        *out = ui::ThemeMode::Dark;
        return true;
    }
    if (strcmp(s, "hc") == 0 || strcmp(s, "high-contrast") == 0) {
        *out = ui::ThemeMode::HighContrast;
        return true;
    }
    return false;
}

const char *theme_mode_name(ui::ThemeMode m) {
    switch (m) {
    case ui::ThemeMode::Dark:
        return "dark";
    case ui::ThemeMode::HighContrast:
        return "hc";
    default:
        return "light";
    }
}

void usage() {
    printf("Usage: explorer [--theme light|dark|hc] [--lang en|es] [--accent RRGGBB]\n"
           "                [--text-scale F] [--width W] [--height H] [--maximized]\n"
           "                [--single|--dual] [--view details|icons] [--no-anim] [-v] [PATH]\n");
}

ui::String default_start_dir() {
    const char *h = getenv("HOME");
    if (h && h[0] == '/' && access(h, R_OK | X_OK) == 0) {
        return explorer::normalize_path(h);
    }
    return ui::String("/");
}

enum class ClipboardMode : uint8_t {
    None = 0,
    Copy = 1,
    Cut = 2,
};

enum class PromptAction : uint8_t {
    None = 0,
    NewFolder = 1,
    Rename = 2,
    CopyTo = 3,
    MoveTo = 4,
};

enum class ConfirmAction : uint8_t {
    None = 0,
    PermanentDelete = 1,
    TrashDeletePerm = 2,
    EmptyTrash = 3,
};

struct TabState {
    explorer::FilePane *left = nullptr;
    explorer::FilePane *right = nullptr;
    bool active_right = false;
    bool right_initialized = false;
};

struct ExplorerController {
    Options opts;
    ui::App app;
    ui::Window *win = nullptr;
    ui::WidgetHost host;

    explorer::TrashManager trash;
    explorer::AppAssociations assoc;
    explorer::FileOpQueue op_queue;

    explorer::MicaRoot *root = nullptr;
    explorer::ExplorerTabBar *tab_bar = nullptr;
    explorer::NavSearchBar *nav_bar = nullptr;
    explorer::ActionToolbar *toolbar = nullptr;
    explorer::SidebarView *sidebar = nullptr;
    ui::Row *panes_row = nullptr;
    explorer::FunctionKeyBar *fkey_bar = nullptr;
    explorer::StatusBar *status_bar = nullptr;

    explorer::OpProgressDialog op_dialog;
    explorer::NamePromptDialog prompt_dialog;
    ui::Dialog confirm_dialog;
    ui::ContextMenu ctx_menu;

    ui::Vec<TabState> tabs;
    int32_t active_tab = -1;
    bool dual_pane = true;
    explorer::ViewMode view_mode = explorer::ViewMode::Details;
    bool show_hidden = false;
    bool ready_printed = false;

    ClipboardMode clip_mode = ClipboardMode::None;
    ui::Vec<ui::String> clip_paths;
    bool pending_clip_clear = false;

    PromptAction prompt_action = PromptAction::None;
    ui::String prompt_target;
    ui::Vec<ui::String> prompt_sources;

    ConfirmAction confirm_action = ConfirmAction::None;
    ui::Vec<ui::String> confirm_targets;

    size_t trash_item_count = 0;

    explorer::FilePane *active_pane() const {
        if (active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return nullptr;
        const TabState &t = tabs[static_cast<size_t>(active_tab)];
        return (dual_pane && t.active_right) ? t.right : t.left;
    }

    explorer::FilePane *other_pane() const {
        if (active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return nullptr;
        const TabState &t = tabs[static_cast<size_t>(active_tab)];
        return t.active_right ? t.left : t.right;
    }

    bool text_input_focused() const {
        if (!nav_bar) return false;
        if (nav_bar->breadcrumbs() && nav_bar->breadcrumbs()->is_editing()) return true;
        return host.focused() == nav_bar->search_box();
    }

    void wire_pane(explorer::FilePane *pane, bool is_right) {
        pane->set_view_mode(view_mode);
        pane->set_show_hidden(show_hidden);
        pane->set_flex(1.0f);

        pane->on_activate_pane = [this, is_right]() {
            if (active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return;
            TabState &t = tabs[static_cast<size_t>(active_tab)];
            if (t.active_right != is_right) {
                t.active_right = is_right;
                sync_ui();
            }
            if (explorer::FilePane *p = active_pane()) {
                host.set_focus(p, false);
            }
        };
        pane->on_state_changed = [this]() {
            if (status_bar) status_bar->clear_notice();
            sync_ui();
        };
        pane->on_open_file = [this](const char *path, bool is_dir) {
            if (is_dir) {
                if (explorer::FilePane *p = active_pane()) p->navigate(path, true);
                return;
            }
            ui::String err;
            if (!assoc.launch_file(path, false, nullptr, &err)) {
                if (status_bar) {
                    status_bar->set_notice(
                        err.empty() ? explorer::loc_str("No associated app", "Sin aplicación asociada")
                                    : err.c_str(),
                        true);
                }
            } else if (status_bar) {
                status_bar->set_notice(explorer::loc_str("Opened file", "Archivo abierto"), false);
            }
        };
        pane->on_context_menu = [this](int32_t x, int32_t y) { open_context_menu(x, y); };
        pane->on_request_delete = [this](bool permanent) {
            if (permanent) {
                request_permanent_delete();
            } else {
                request_trash_or_delete();
            }
        };
        pane->on_request_rename = [this]() { request_rename(); };
    }

    void detach_mounted_panes() {
        if (!panes_row) return;
        while (!panes_row->children().empty()) {
            panes_row->remove_child(panes_row->children()[0]);
        }
    }

    void mount_active_tab() {
        detach_mounted_panes();
        if (active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return;
        TabState &t = tabs[static_cast<size_t>(active_tab)];
        t.left->set_visible(true);
        panes_row->add_child(t.left);
        t.right->set_visible(dual_pane);
        panes_row->add_child(t.right);
        panes_row->invalidate_layout();
    }

    void new_tab(const char *path = nullptr) {
        ui::String target = (path && path[0]) ? explorer::normalize_path(path) : default_start_dir();
        TabState t;
        t.left = new explorer::FilePane();
        t.right = new explorer::FilePane();
        wire_pane(t.left, false);
        wire_pane(t.right, true);
        t.left->navigate(target.c_str(), false);
        if (dual_pane) {
            t.right->navigate(target.c_str(), false);
            t.right_initialized = true;
        }
        tabs.push_back(t);
        select_tab(static_cast<int32_t>(tabs.size()) - 1);
    }

    void select_tab(int32_t idx) {
        if (idx < 0 || static_cast<size_t>(idx) >= tabs.size()) return;
        if (idx == active_tab && !panes_row->children().empty()) return;
        active_tab = idx;
        mount_active_tab();
        sync_ui();
        if (explorer::FilePane *p = active_pane()) {
            host.set_focus(p, false);
        }
    }

    void close_tab(int32_t idx) {
        if (idx < 0 || static_cast<size_t>(idx) >= tabs.size()) return;
        if (tabs.size() <= 1) {
            app.quit(0);
            return;
        }
        if (idx == active_tab) {
            detach_mounted_panes();
        }
        TabState dead = tabs[static_cast<size_t>(idx)];
        tabs.erase(static_cast<size_t>(idx));
        delete dead.left;
        delete dead.right;

        if (active_tab >= static_cast<int32_t>(tabs.size())) {
            active_tab = static_cast<int32_t>(tabs.size()) - 1;
        }
        mount_active_tab();
        sync_ui();
        if (explorer::FilePane *p = active_pane()) {
            host.set_focus(p, false);
        }
    }

    void toggle_dual_pane() {
        dual_pane = !dual_pane;
        if (active_tab >= 0 && static_cast<size_t>(active_tab) < tabs.size()) {
            TabState &t = tabs[static_cast<size_t>(active_tab)];
            if (dual_pane && !t.right_initialized) {
                t.right->navigate(t.left->current_path().c_str(), false);
                t.right_initialized = true;
            }
            if (!dual_pane) {
                t.active_right = false;
            }
            t.right->set_visible(dual_pane);
            panes_row->invalidate_layout();
        }
        sync_ui();
        if (explorer::FilePane *p = active_pane()) {
            host.set_focus(p, false);
        }
    }

    void switch_active_pane(bool via_keyboard) {
        if (!dual_pane || active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return;
        TabState &t = tabs[static_cast<size_t>(active_tab)];
        t.active_right = !t.active_right;
        sync_ui();
        if (explorer::FilePane *p = active_pane()) {
            host.set_focus(p, via_keyboard);
        }
    }

    /* Ctrl+U: exchanges the left and right panels (folders and histories). */
    void swap_panels() {
        if (!dual_pane || active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return;
        TabState &t = tabs[static_cast<size_t>(active_tab)];
        explorer::FilePane *tmp = t.left;
        t.left = t.right;
        t.right = tmp;
        wire_pane(t.left, false);
        wire_pane(t.right, true);
        mount_active_tab();
        sync_ui();
        if (explorer::FilePane *p = active_pane()) host.set_focus(p, false);
    }

    /* Ctrl+Left/Right: shows the folder under the cursor (or the current folder)
     * in the left or right panel. */
    void open_in_side(bool right) {
        if (!dual_pane || active_tab < 0 || static_cast<size_t>(active_tab) >= tabs.size()) return;
        explorer::FilePane *src = active_pane();
        if (!src || src->is_trash_view()) return;
        TabState &t = tabs[static_cast<size_t>(active_tab)];
        ui::String path;
        bool is_dir = false;
        if (!src->cursor_entry(&path, &is_dir) || !is_dir) path = src->current_path();
        (right ? t.right : t.left)->navigate(path.c_str(), true);
    }

    void toggle_view_mode() {
        view_mode = (view_mode == explorer::ViewMode::Details) ? explorer::ViewMode::Icons
                                                               : explorer::ViewMode::Details;
        for (size_t i = 0; i < tabs.size(); i++) {
            tabs[i].left->set_view_mode(view_mode);
            tabs[i].right->set_view_mode(view_mode);
        }
        sync_ui();
    }

    void toggle_hidden() {
        show_hidden = !show_hidden;
        for (size_t i = 0; i < tabs.size(); i++) {
            tabs[i].left->set_show_hidden(show_hidden, &trash);
            tabs[i].right->set_show_hidden(show_hidden, &trash);
        }
        sync_ui();
    }

    void refresh_sidebar_data() {
        ui::Vec<explorer::TrashItem> ti;
        trash.list_items(&ti);
        trash_item_count = ti.size();
        ui::Vec<explorer::DriveInfo> drives;
        explorer::list_drives(&drives);
        if (sidebar) {
            sidebar->set_trash_count(trash_item_count);
            sidebar->set_drives(drives);
        }
    }

    void refresh_all() {
        refresh_sidebar_data();
        if (active_tab >= 0 && static_cast<size_t>(active_tab) < tabs.size()) {
            TabState &t = tabs[static_cast<size_t>(active_tab)];
            t.left->refresh(&trash);
            if (dual_pane && t.right_initialized) {
                t.right->refresh(&trash);
            }
        }
        sync_ui();
    }

    void sync_ui() {
        explorer::FilePane *p = active_pane();
        if (!p) return;

        if (active_tab >= 0 && static_cast<size_t>(active_tab) < tabs.size()) {
            TabState &t = tabs[static_cast<size_t>(active_tab)];
            t.left->set_active_pane(!t.active_right || !dual_pane, dual_pane);
            t.right->set_active_pane(dual_pane && t.active_right, dual_pane);
        }

        if (tab_bar) {
            ui::Vec<explorer::TabBadge> badges;
            badges.reserve(tabs.size());
            for (size_t i = 0; i < tabs.size(); i++) {
                const TabState &t = tabs[i];
                explorer::FilePane *tp = (dual_pane && t.active_right) ? t.right : t.left;
                explorer::TabBadge b;
                b.title = tp->tab_label();
                b.icon = tp->is_trash_view() ? "warning" : "folder";
                badges.push_back(ui::move(b));
            }
            tab_bar->set_dual_pane(dual_pane);
            tab_bar->set_show_hidden(show_hidden);
            tab_bar->sync_tabs(badges, active_tab);
        }

        if (nav_bar) {
            nav_bar->set_nav_enabled(p->can_back(), p->can_forward(), p->can_up());
            nav_bar->set_path(p->current_path().c_str(), p->is_trash_view());
            if (!text_input_focused() && nav_bar->search_text() != p->filter_query()) {
                if (p->filter_query().empty()) {
                    nav_bar->clear_search(false);
                }
            }
        }

        if (sidebar) {
            sidebar->set_active_path(p->current_path().c_str(), p->is_trash_view());
        }

        if (toolbar) {
            toolbar->sync_state(p->is_trash_view(), p->selected_count() > 0,
                                clip_mode != ClipboardMode::None && !clip_paths.empty(), dual_pane,
                                view_mode, show_hidden, trash_item_count);
        }

        if (fkey_bar) {
            bool files = !p->is_trash_view();
            bool targets = p->selected_count() > 0;
            fkey_bar->set_enabled(explorer::FnCommand::View, files && targets);
            fkey_bar->set_enabled(explorer::FnCommand::Edit, files && targets);
            fkey_bar->set_enabled(explorer::FnCommand::Copy, files && targets);
            fkey_bar->set_enabled(explorer::FnCommand::Move, files && targets);
            fkey_bar->set_enabled(explorer::FnCommand::NewFolder, files);
            fkey_bar->set_enabled(explorer::FnCommand::Delete, targets);
        }

        if (status_bar) {
            size_t marks = p->marked_count();
            status_bar->set_counts(p->item_count(), marks, marks > 0 ? p->selected_bytes() : 0);
            status_bar->set_search_status(p->is_search_mode(), p->is_search_running(),
                                          p->visible_count(), p->search_scanned(),
                                          p->search_truncated());
            status_bar->set_mode_hint(dual_pane, view_mode == explorer::ViewMode::Icons);
            if (!p->is_trash_view()) {
                uint64_t tot = 0, avail = 0;
                bool ok = explorer::query_disk_space(p->current_path().c_str(), &tot, &avail);
                status_bar->set_disk_space(ok, avail, tot);
            } else {
                status_bar->set_disk_space(false, 0, 0);
            }
        }

        if (win) {
            ui::String title = ui::String::format("%s — Brisa Files", p->tab_label().c_str());
            win->set_title(title.c_str());
        }
    }

    void copy_to_clipboard(bool cut) {
        explorer::FilePane *p = active_pane();
        if (!p || p->is_trash_view()) return;
        ui::Vec<ui::String> paths;
        p->selected_paths(&paths);
        if (paths.empty()) return;
        clip_mode = cut ? ClipboardMode::Cut : ClipboardMode::Copy;
        clip_paths = ui::move(paths);
        if (status_bar) {
            ui::String msg = ui::String::format(
                "%s %zu %s",
                cut ? explorer::loc_str("Cut", "Cortados")
                    : explorer::loc_str("Copied", "Copiados"),
                clip_paths.size(),
                clip_paths.size() == 1 ? explorer::loc_str("item", "elemento")
                                       : explorer::loc_str("items", "elementos"));
            status_bar->set_notice(msg.c_str(), false);
        }
        sync_ui();
    }

    void start_file_op(explorer::OpKind kind, const ui::Vec<ui::String> &sources,
                       const char *dst_dir, bool clear_clip_on_done) {
        if (sources.empty()) return;
        if (op_queue.active()) {
            if (status_bar) {
                status_bar->set_notice(explorer::loc_str("Operation already in progress",
                                                         "Operación ya en curso"),
                                       true);
            }
            return;
        }
        pending_clip_clear = clear_clip_on_done;
        if (!op_queue.start(kind, sources, dst_dir, &trash, &app.loop())) {
            const ui::String &err = op_queue.progress().error;
            if (status_bar) {
                status_bar->set_notice(
                    err.empty() ? explorer::loc_str("Operation failed", "Error en la operación")
                                : err.c_str(),
                    true);
            }
            pending_clip_clear = false;
            return;
        }
        op_dialog.update(op_queue.progress());
        if (op_queue.active()) {
            op_dialog.show(&host);
        }
    }

    void paste_clipboard() {
        explorer::FilePane *p = active_pane();
        if (!p || p->is_trash_view() || clip_mode == ClipboardMode::None || clip_paths.empty()) {
            return;
        }
        explorer::OpKind k =
            (clip_mode == ClipboardMode::Cut) ? explorer::OpKind::Move : explorer::OpKind::Copy;
        start_file_op(k, clip_paths, p->current_path().c_str(), clip_mode == ClipboardMode::Cut);
    }

    /* F5/F6: asks for the target folder (the other pane's folder by default, editable)
     * before copying or moving the targets, like Total Commander. */
    void copy_or_move_other_pane(bool move) {
        explorer::FilePane *src = active_pane();
        if (!src || src->is_trash_view()) return;
        ui::Vec<ui::String> paths;
        src->selected_paths(&paths);
        if (paths.empty()) return;
        explorer::FilePane *dst = dual_pane ? other_pane() : nullptr;
        ui::String target =
            (dst && !dst->is_trash_view()) ? dst->current_path() : src->current_path();

        prompt_action = move ? PromptAction::MoveTo : PromptAction::CopyTo;
        prompt_target = src->current_path();
        ui::String title;
        if (paths.size() == 1) {
            ui::String name = src->first_selected_name();
            title = ui::String::format(
                "%s \"%s\" %s", move ? explorer::loc_str("Move", "Mover")
                                     : explorer::loc_str("Copy", "Copiar"),
                name.c_str(), explorer::loc_str("to:", "a:"));
        } else {
            title = ui::String::format(
                "%s %zu %s", move ? explorer::loc_str("Move", "Mover")
                                  : explorer::loc_str("Copy", "Copiar"),
                paths.size(), explorer::loc_str("items to:", "elementos a:"));
        }
        prompt_sources = ui::move(paths);
        prompt_dialog.show(&host, title.c_str(), target.c_str(),
                           move ? explorer::loc_str("Move", "Mover")
                                : explorer::loc_str("Copy", "Copiar"));
    }

    /* Runs the confirmed F5/F6 operation; relative targets resolve against base_dir. */
    bool copy_move_to(bool move, const char *base_dir, const char *target, ui::String *err) {
        ui::String dir = (target && target[0] == '/') ? explorer::normalize_path(target)
                                                     : explorer::join_path(base_dir, target);
        dir = explorer::normalize_path(dir.c_str());
        struct stat st;
        if (stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
            *err = ui::String::format("%s: %s",
                                      explorer::loc_str("Target folder does not exist",
                                                        "La carpeta de destino no existe"),
                                      dir.c_str());
            return false;
        }
        start_file_op(move ? explorer::OpKind::Move : explorer::OpKind::Copy, prompt_sources,
                      dir.c_str(), false);
        return true;
    }

    void request_new_folder() {
        explorer::FilePane *p = active_pane();
        if (!p || p->is_trash_view()) return;
        prompt_action = PromptAction::NewFolder;
        prompt_target = p->current_path();
        prompt_dialog.show(&host, explorer::loc_str("New Folder", "Nueva carpeta"),
                           explorer::loc_str("New Folder", "Nueva carpeta"),
                           explorer::loc_str("Create", "Crear"));
    }

    void request_rename() {
        explorer::FilePane *p = active_pane();
        if (!p || p->is_trash_view() || p->selected_count() == 0) return;
        prompt_action = PromptAction::Rename;
        prompt_target = p->first_selected_path();
        ui::String cur_name = p->first_selected_name();
        prompt_dialog.show(&host, explorer::loc_str("Rename", "Renombrar"), cur_name.c_str(),
                           explorer::loc_str("Rename", "Renombrar"));
    }

    void request_trash_or_delete() {
        explorer::FilePane *p = active_pane();
        if (!p || p->selected_count() == 0) return;
        if (p->is_trash_view()) {
            request_permanent_delete();
            return;
        }
        ui::Vec<ui::String> paths;
        p->selected_paths(&paths);
        start_file_op(explorer::OpKind::Trash, paths, nullptr, false);
    }

    void request_permanent_delete() {
        explorer::FilePane *p = active_pane();
        if (!p || p->selected_count() == 0) return;

        confirm_targets.clear();
        if (p->is_trash_view()) {
            p->selected_trash_ids(&confirm_targets);
            confirm_action = ConfirmAction::TrashDeletePerm;
        } else {
            p->selected_paths(&confirm_targets);
            confirm_action = ConfirmAction::PermanentDelete;
        }
        if (confirm_targets.empty()) return;

        ui::String msg = ui::String::format(
            "%s (%zu %s)",
            explorer::loc_str("Permanently delete selected items? This cannot be undone.",
                              "¿Eliminar permanentemente los elementos seleccionados? No se puede deshacer."),
            confirm_targets.size(),
            confirm_targets.size() == 1 ? explorer::loc_str("item", "elemento")
                                        : explorer::loc_str("items", "elementos"));
        confirm_dialog.set_title(explorer::loc_str("Delete Permanently", "Eliminar permanentemente"));
        confirm_dialog.set_message(msg.c_str());
        confirm_dialog.set_buttons(explorer::loc_str("Delete", "Eliminar"),
                                   explorer::loc_str("Cancel", "Cancelar"));
        confirm_dialog.show(&host);
    }

    void request_restore_trash() {
        explorer::FilePane *p = active_pane();
        if (!p || !p->is_trash_view()) return;
        ui::Vec<ui::String> ids;
        p->selected_trash_ids(&ids);
        if (ids.empty()) return;

        size_t ok_n = 0;
        ui::String last_err;
        for (size_t i = 0; i < ids.size(); i++) {
            ui::String err;
            if (trash.restore_item(ids[i].c_str(), nullptr, &err)) {
                ok_n++;
            } else {
                last_err = err;
            }
        }
        refresh_all();
        if (status_bar) {
            if (!last_err.empty()) {
                status_bar->set_notice(last_err.c_str(), true);
            } else {
                ui::String msg = ui::String::format("%s: %zu",
                                                    explorer::loc_str("Restored", "Restaurados"),
                                                    ok_n);
                status_bar->set_notice(msg.c_str(), false);
            }
        }
    }

    void request_empty_trash() {
        if (trash_item_count == 0) return;
        confirm_action = ConfirmAction::EmptyTrash;
        confirm_targets.clear();
        confirm_dialog.set_title(explorer::loc_str("Empty Trash", "Vaciar papelera"));
        confirm_dialog.set_message(
            explorer::loc_str("Permanently delete all items in Trash?",
                              "¿Eliminar permanentemente todos los elementos de la papelera?"));
        confirm_dialog.set_buttons(explorer::loc_str("Empty Trash", "Vaciar"),
                                   explorer::loc_str("Cancel", "Cancelar"));
        confirm_dialog.show(&host);
    }

    /* F3/F4: opens the target file with its app, or with the "editor" app for F4.
     * F3 on a folder enters it. */
    void view_or_edit(bool edit) {
        explorer::FilePane *p = active_pane();
        if (!p || p->is_trash_view() || p->selected_count() == 0) return;
        ui::String path = p->first_selected_path();
        if (p->first_selected_is_dir()) {
            if (!edit) p->navigate(path.c_str(), true);
            return;
        }
        ui::String err;
        const explorer::AppEntry *ed = edit ? assoc.find_by_id("editor") : nullptr;
        bool ok = ed ? explorer::AppAssociations::spawn_command(
                           ed->format_exec(path.c_str(), true).c_str(), p->current_path().c_str(),
                           &err)
                     : assoc.launch_file(path.c_str(), false, nullptr, &err);
        if (!ok && status_bar) {
            status_bar->set_notice(
                err.empty() ? explorer::loc_str("No associated app", "Sin aplicación asociada")
                            : err.c_str(),
                true);
        }
    }

    void run_fn_command(explorer::FnCommand cmd) {
        switch (cmd) {
        case explorer::FnCommand::View:
            view_or_edit(false);
            break;
        case explorer::FnCommand::Edit:
            view_or_edit(true);
            break;
        case explorer::FnCommand::Copy:
            copy_or_move_other_pane(false);
            break;
        case explorer::FnCommand::Move:
            copy_or_move_other_pane(true);
            break;
        case explorer::FnCommand::NewFolder:
            request_new_folder();
            break;
        case explorer::FnCommand::Delete:
            request_trash_or_delete();
            break;
        case explorer::FnCommand::Exit:
            app.quit(0);
            break;
        }
    }

    void open_terminal_here() {
        explorer::FilePane *p = active_pane();
        ui::String dir = "/";
        if (p && !p->is_trash_view()) {
            if (p->selected_count() == 1 && p->first_selected_is_dir()) {
                dir = p->first_selected_path();
            } else {
                dir = p->current_path();
            }
        }
        ui::String err;
        if (!assoc.launch_terminal(dir.c_str(), &err) && status_bar) {
            status_bar->set_notice(
                err.empty() ? explorer::loc_str("Failed to launch terminal",
                                                "No se pudo abrir la terminal")
                            : err.c_str(),
                true);
        }
    }

    void apply_theme(ui::ThemeMode mode) {
        if (mode == ui::ThemeMode::HighContrast) {
            ui::a11y().set_high_contrast(true);
        } else {
            if (ui::a11y().high_contrast()) {
                ui::a11y().set_high_contrast(false);
            }
            if (opts.has_accent) {
                ui::set_theme(mode, opts.accent);
            } else {
                ui::set_theme(mode);
            }
        }
        host.invalidate_all();
    }

    void toggle_light_dark() {
        ui::ThemeMode cur = ui::active_theme_mode();
        apply_theme(cur == ui::ThemeMode::Dark ? ui::ThemeMode::Light : ui::ThemeMode::Dark);
    }

    void toggle_language() {
        explorer::set_explorer_locale(explorer::is_spanish_locale() ? "en" : "es");
        if (nav_bar) nav_bar->refresh_labels();
        if (toolbar) toolbar->refresh_labels();
        if (sidebar) sidebar->rebuild_items();
        sync_ui();
        host.invalidate_all();
    }

    void open_context_menu(int32_t x, int32_t y) {
        explorer::FilePane *p = active_pane();
        if (!p) return;
        ctx_menu.close();
        ctx_menu.clear_items();

        bool has_sel = p->selected_count() > 0;
        if (p->is_trash_view()) {
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Restore", "Restaurar"), [this]() { request_restore_trash(); },
                "", has_sel));
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Delete Permanently", "Eliminar permanentemente"),
                [this]() { request_permanent_delete(); }, "Shift+Del", has_sel));
            ctx_menu.add_item(ui::MenuItem::sep());
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Empty Trash", "Vaciar papelera"),
                [this]() { request_empty_trash(); }, "", trash_item_count > 0));
        } else {
            if (p->selected_count() == 1) {
                ui::String sel_path = p->first_selected_path();
                bool sel_dir = p->first_selected_is_dir();
                ctx_menu.add_item(ui::MenuItem::action(
                    explorer::loc_str("Open", "Abrir"),
                    [this, sel_path, sel_dir]() {
                        if (sel_dir) {
                            if (explorer::FilePane *ap = active_pane()) {
                                ap->navigate(sel_path.c_str(), true);
                            }
                        } else {
                            ui::String err;
                            if (!assoc.launch_file(sel_path.c_str(), false, nullptr, &err) &&
                                status_bar) {
                                status_bar->set_notice(err.c_str(), true);
                            }
                        }
                    },
                    "Enter", true));
            }
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Open in Terminal", "Abrir en Terminal"),
                [this]() { open_terminal_here(); }));
            ctx_menu.add_item(ui::MenuItem::sep());

            ctx_menu.add_item(ui::MenuItem::action(explorer::loc_str("Copy", "Copiar"),
                                                   [this]() { copy_to_clipboard(false); },
                                                   "Ctrl+C", has_sel));
            ctx_menu.add_item(ui::MenuItem::action(explorer::loc_str("Cut", "Cortar"),
                                                   [this]() { copy_to_clipboard(true); }, "Ctrl+X",
                                                   has_sel));
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Paste", "Pegar"), [this]() { paste_clipboard(); }, "Ctrl+V",
                clip_mode != ClipboardMode::None && !clip_paths.empty()));

            if (dual_pane) {
                ctx_menu.add_item(ui::MenuItem::action(
                    explorer::loc_str("Copy to other pane", "Copiar al otro panel"),
                    [this]() { copy_or_move_other_pane(false); }, "F5", has_sel));
                ctx_menu.add_item(ui::MenuItem::action(
                    explorer::loc_str("Move to other pane", "Mover al otro panel"),
                    [this]() { copy_or_move_other_pane(true); }, "F6", has_sel));
            }

            ctx_menu.add_item(ui::MenuItem::sep());
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("New Folder", "Nueva carpeta"),
                [this]() { request_new_folder(); }, "F7"));
            ctx_menu.add_item(ui::MenuItem::action(explorer::loc_str("Rename", "Renombrar"),
                                                   [this]() { request_rename(); }, "F2", has_sel));
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Move to Trash", "Mover a la papelera"),
                [this]() { request_trash_or_delete(); }, "Del", has_sel));
            ctx_menu.add_item(ui::MenuItem::action(
                explorer::loc_str("Delete Permanently", "Eliminar permanentemente"),
                [this]() { request_permanent_delete(); }, "Shift+Del", has_sel));
        }

        ctx_menu.add_item(ui::MenuItem::sep());
        ctx_menu.add_item(ui::MenuItem::action(
            show_hidden ? explorer::loc_str("Hide Hidden Files", "Ocultar archivos ocultos")
                        : explorer::loc_str("Show Hidden Files", "Mostrar archivos ocultos"),
            [this]() { toggle_hidden(); }, "Ctrl+H"));
        ctx_menu.add_item(ui::MenuItem::action(
            view_mode == explorer::ViewMode::Details
                ? explorer::loc_str("Switch to Icons", "Cambiar a Iconos")
                : explorer::loc_str("Switch to Details", "Cambiar a Detalles"),
            [this]() { toggle_view_mode(); }));
        ctx_menu.add_item(ui::MenuItem::action(
            ui::active_theme_mode() == ui::ThemeMode::HighContrast
                ? explorer::loc_str("Theme: Light", "Tema: Claro")
                : explorer::loc_str("Theme: High Contrast", "Tema: Alto contraste"),
            [this]() {
                apply_theme(ui::active_theme_mode() == ui::ThemeMode::HighContrast
                                ? ui::ThemeMode::Light
                                : ui::ThemeMode::HighContrast);
            }));
        ctx_menu.add_item(ui::MenuItem::action(
            explorer::is_spanish_locale() ? "Language: English" : "Idioma: Español",
            [this]() { toggle_language(); }));

        ctx_menu.show_at(&host, x, y);
    }

    bool handle_global_shortcut(const ui::KeyEvent &ev) {
        if (ev.kind != ui::KeyEventKind::Down) return false;

        bool ctrl = (ev.modifiers & ui::MOD_CTRL) != 0;
        bool shift = (ev.modifiers & ui::MOD_SHIFT) != 0;
        bool alt = (ev.modifiers & ui::MOD_ALT) != 0;

        if (alt && ev.keycode == KEY_F4) {
            app.quit(0);
            return true;
        }

        if (host.has_modal_overlay() || ctx_menu.is_open()) {
            return false;
        }

        if (ctrl && !alt && ev.keycode == KEY_T) {
            explorer::FilePane *p = active_pane();
            new_tab((p && !p->is_trash_view()) ? p->current_path().c_str() : nullptr);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_W) {
            close_tab(active_tab);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_TAB && tabs.size() > 1) {
            int32_t n = static_cast<int32_t>(tabs.size());
            int32_t next = (active_tab + (shift ? n - 1 : 1)) % n;
            select_tab(next);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_L) {
            if (nav_bar) nav_bar->focus_path_edit();
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_F) {
            if (nav_bar) nav_bar->focus_search();
            return true;
        }
        if (alt && !ctrl && ev.keycode == KEY_F7) {
            if (nav_bar) {
                nav_bar->set_recursive_mode(true);
                nav_bar->focus_search();
            }
            return true;
        }
        if (ctrl && shift && !alt && ev.keycode == KEY_D) {
            toggle_dual_pane();
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_H) {
            toggle_hidden();
            return true;
        }
        if (ctrl && shift && !alt && ev.keycode == KEY_N) {
            request_new_folder();
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_R) {
            refresh_all();
            return true;
        }
        if (alt && !ctrl && ev.keycode == KEY_LEFT) {
            if (explorer::FilePane *p = active_pane()) p->go_back(&trash);
            return true;
        }
        if (alt && !ctrl && ev.keycode == KEY_RIGHT) {
            if (explorer::FilePane *p = active_pane()) p->go_forward(&trash);
            return true;
        }
        if (alt && !ctrl && ev.keycode == KEY_UP) {
            if (explorer::FilePane *p = active_pane()) p->go_up();
            return true;
        }

        if (!ctrl && !alt && !shift && ev.keycode == KEY_ESC) {
            if (nav_bar && nav_bar->breadcrumbs() && nav_bar->breadcrumbs()->is_editing()) {
                nav_bar->breadcrumbs()->end_edit();
                if (explorer::FilePane *ap = active_pane()) host.set_focus(ap, false);
                return true;
            }
            if (nav_bar && host.focused() == nav_bar->search_box()) {
                nav_bar->clear_search(false);
                if (explorer::FilePane *ap = active_pane()) {
                    ap->stop_search();
                    host.set_focus(ap, false);
                }
                return true;
            }
        }

        if (text_input_focused()) {
            return false;
        }

        /* Total Commander panel commands. */
        if (ctrl && !alt && !shift && ev.keycode == KEY_U) {
            swap_panels();
            return true;
        }
        if (ctrl && !alt && !shift && (ev.keycode == KEY_LEFT || ev.keycode == KEY_RIGHT)) {
            open_in_side(ev.keycode == KEY_RIGHT);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_BACKSLASH) {
            if (explorer::FilePane *p = active_pane()) p->navigate("/", true);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_PAGEUP) {
            if (explorer::FilePane *p = active_pane()) p->go_up();
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_PAGEDOWN) {
            explorer::FilePane *p = active_pane();
            ui::String path;
            bool is_dir = false;
            if (p && p->cursor_entry(&path, &is_dir) && is_dir) p->activate_cursor();
            return true;
        }

        if (!ctrl && !alt && !shift && ev.keycode == KEY_TAB && dual_pane) {
            explorer::FilePane *ap = active_pane();
            if (host.focused() == nullptr || host.focused() == ap) {
                switch_active_pane(true);
                return true;
            }
        }
        /* Total Commander function keys. */
        if (!ctrl && !alt && !shift) {
            switch (ev.keycode) {
            case KEY_F3:
                run_fn_command(explorer::FnCommand::View);
                return true;
            case KEY_F4:
                run_fn_command(explorer::FnCommand::Edit);
                return true;
            case KEY_F5:
                run_fn_command(explorer::FnCommand::Copy);
                return true;
            case KEY_F6:
                run_fn_command(explorer::FnCommand::Move);
                return true;
            case KEY_F7:
                run_fn_command(explorer::FnCommand::NewFolder);
                return true;
            case KEY_F8:
                run_fn_command(explorer::FnCommand::Delete);
                return true;
            default:
                break;
            }
        }
        if (shift && !ctrl && !alt && ev.keycode == KEY_F6) {
            request_rename();
            return true;
        }
        if (shift && !ctrl && !alt && ev.keycode == KEY_F8) {
            request_permanent_delete();
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_C) {
            copy_to_clipboard(false);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_X) {
            copy_to_clipboard(true);
            return true;
        }
        if (ctrl && !alt && ev.keycode == KEY_V) {
            paste_clipboard();
            return true;
        }
        if (!ctrl && !alt && !shift && ev.keycode == KEY_ESC) {
            explorer::FilePane *p = active_pane();
            if (p && (p->is_search_mode() || !p->filter_query().empty())) {
                p->stop_search();
                if (nav_bar) nav_bar->clear_search(false);
                return true;
            }
        }

        return false;
    }

    void cleanup() {
        op_queue.cancel();
        ctx_menu.close();
        prompt_dialog.close(false);
        confirm_dialog.close(ui::DialogResult::Cancel);
        op_dialog.hide();
        detach_mounted_panes();
        for (size_t i = 0; i < tabs.size(); i++) {
            delete tabs[i].left;
            delete tabs[i].right;
        }
        tabs.clear();
        active_tab = -1;
        ui::a11y().unregister_host(&host);
        host.attach_window(nullptr);
        if (win) {
            app.destroy_window(win);
            win = nullptr;
        }
    }
};

} // namespace

int main(int argc, char **argv) {
    Options opts;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            if (!parse_theme_mode(argv[++i], &opts.theme)) {
                printf("[ERR] explorer: invalid theme '%s'\n", argv[i]);
                return 1;
            }
            opts.has_theme = true;
        } else if (strcmp(argv[i], "--accent") == 0 && i + 1 < argc) {
            if (!parse_hex_color(argv[++i], &opts.accent)) {
                printf("[ERR] explorer: invalid accent '%s'\n", argv[i]);
                return 1;
            }
            opts.has_accent = true;
        } else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) {
            opts.lang = argv[++i];
        } else if (strcmp(argv[i], "--text-scale") == 0 && i + 1 < argc) {
            opts.text_scale = static_cast<float>(atof(argv[++i]));
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            int32_t w = atoi(argv[++i]);
            if (w >= 480 && w <= 4096) opts.width = w;
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            int32_t h = atoi(argv[++i]);
            if (h >= 320 && h <= 4096) opts.height = h;
        } else if (strcmp(argv[i], "--maximized") == 0) {
            opts.maximized = true;
        } else if (strcmp(argv[i], "--no-anim") == 0) {
            opts.no_anim = true;
        } else if (strcmp(argv[i], "--dual") == 0) {
            opts.dual_pane = true;
        } else if (strcmp(argv[i], "--single") == 0) {
            opts.dual_pane = false;
        } else if (strcmp(argv[i], "--view") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "icons") == 0) {
                opts.view = explorer::ViewMode::Icons;
            } else if (strcmp(v, "details") == 0) {
                opts.view = explorer::ViewMode::Details;
            } else {
                printf("[ERR] explorer: invalid view '%s'\n", v);
                return 1;
            }
        } else if (strcmp(argv[i], "-v") == 0) {
            opts.verbose = true;
        } else if (argv[i][0] != '-') {
            opts.start_path = argv[i];
        } else {
            usage();
            return 1;
        }
    }

    const char *rt = getenv("XDG_RUNTIME_DIR");
    const char *state_dir = (rt && rt[0]) ? rt : "/tmp";
    if (!opts.has_theme) {
        char buf[64] = {};
        ui::String p = ui::String::format("%s/theme.conf", state_dir);
        if (read_trimmed_line(p.c_str(), buf, sizeof(buf))) {
            parse_theme_mode(buf, &opts.theme);
        }
    }
    if (!opts.has_accent) {
        char buf[64] = {};
        ui::String p = ui::String::format("%s/accent.conf", state_dir);
        if (read_trimmed_line(p.c_str(), buf, sizeof(buf)) && parse_hex_color(buf, &opts.accent)) {
            opts.has_accent = true;
        }
    }
    if (!opts.lang) {
        char buf[64] = {};
        ui::String p = ui::String::format("%s/locale.conf", state_dir);
        if (read_trimmed_line(p.c_str(), buf, sizeof(buf))) {
            explorer::set_explorer_locale(buf);
        }
    } else if (opts.lang[0]) {
        explorer::set_explorer_locale(opts.lang);
    }

    if (opts.theme == ui::ThemeMode::HighContrast) {
        ui::a11y().set_high_contrast(true);
    } else if (opts.has_accent) {
        ui::set_theme(opts.theme, opts.accent);
    } else {
        ui::set_theme(opts.theme);
    }
    if (opts.text_scale > 0.0f) {
        ui::a11y().set_text_scale(opts.text_scale);
    }
    if (opts.no_anim) {
        ui::a11y().set_reduced_motion(true);
    }

    ExplorerController ctl;
    ctl.opts = opts;
    ctl.dual_pane = opts.dual_pane;
    ctl.view_mode = opts.view;
    ctl.assoc.load_defaults();

    if (!ctl.app.connect()) {
        printf("[ERR] explorer: failed to connect to Wayland compositor\n");
        return 1;
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    uint64_t sig_watch = 0;
    if (sig_fd >= 0) {
        sig_watch = ctl.app.loop().add_fd(sig_fd, POLLIN, [sig_fd, &ctl](short) {
            struct signalfd_siginfo si;
            while (read(sig_fd, &si, sizeof(si)) == static_cast<ssize_t>(sizeof(si))) {
                if (si.ssi_signo == SIGINT || si.ssi_signo == SIGTERM) {
                    ctl.app.quit(0);
                } else if (si.ssi_signo == SIGCHLD) {
                    while (waitpid(-1, nullptr, WNOHANG) > 0) {
                    }
                }
            }
        });
    }

    ui::WindowOptions wopts;
    wopts.title = "Brisa Files";
    wopts.app_id = "org.brisa.explorer";
    wopts.width = opts.width;
    wopts.height = opts.height;
    wopts.min_width = 520;
    wopts.min_height = 340;
    ctl.win = ctl.app.create_window(wopts);
    if (!ctl.win) {
        if (sig_fd >= 0) close(sig_fd);
        return 1;
    }
    if (opts.maximized) {
        ctl.win->set_maximized(true);
    }

    ctl.host.attach_window(ctl.win);
    ui::a11y().register_host(&ctl.host);

    ctl.root = new explorer::MicaRoot();
    ctl.root->set_gap(0);

    ctl.tab_bar = new explorer::ExplorerTabBar();
    ctl.tab_bar->on_select_tab = [&ctl](int32_t idx) { ctl.select_tab(idx); };
    ctl.tab_bar->on_close_tab = [&ctl](int32_t idx) { ctl.close_tab(idx); };
    ctl.tab_bar->on_new_tab = [&ctl]() {
        explorer::FilePane *p = ctl.active_pane();
        ctl.new_tab((p && !p->is_trash_view()) ? p->current_path().c_str() : nullptr);
    };
    ctl.tab_bar->on_toggle_dual = [&ctl]() { ctl.toggle_dual_pane(); };
    ctl.tab_bar->on_toggle_theme = [&ctl]() { ctl.toggle_light_dark(); };
    ctl.root->add_child(ctl.tab_bar);

    ctl.nav_bar = new explorer::NavSearchBar();
    ctl.nav_bar->on_back = [&ctl]() {
        if (explorer::FilePane *p = ctl.active_pane()) p->go_back(&ctl.trash);
    };
    ctl.nav_bar->on_forward = [&ctl]() {
        if (explorer::FilePane *p = ctl.active_pane()) p->go_forward(&ctl.trash);
    };
    ctl.nav_bar->on_up = [&ctl]() {
        if (explorer::FilePane *p = ctl.active_pane()) p->go_up();
    };
    ctl.nav_bar->on_refresh = [&ctl]() { ctl.refresh_all(); };
    ctl.nav_bar->on_navigate = [&ctl](const char *path) {
        if (explorer::FilePane *p = ctl.active_pane()) {
            p->navigate(path, true);
            ctl.host.set_focus(p, false);
        }
    };
    ctl.nav_bar->on_search_changed = [&ctl](const char *q, bool recursive) {
        explorer::FilePane *p = ctl.active_pane();
        if (!p) return;
        if (!q || !q[0]) {
            p->stop_search();
            return;
        }
        if (recursive) {
            p->start_recursive_search(q, &ctl.app.loop());
        } else {
            p->set_filter_query(q);
        }
    };
    ctl.nav_bar->on_search_submit = [&ctl](const char *q) {
        explorer::FilePane *p = ctl.active_pane();
        if (!p || !q || !q[0]) return;
        if (ctl.nav_bar->recursive_mode()) {
            p->start_recursive_search(q, &ctl.app.loop());
        } else {
            p->set_filter_query(q);
        }
        ctl.host.set_focus(p, false);
    };
    ctl.nav_bar->on_search_escape = [&ctl]() {
        if (explorer::FilePane *p = ctl.active_pane()) {
            p->stop_search();
            ctl.host.set_focus(p, false);
        }
    };
    ctl.root->add_child(ctl.nav_bar);

    ui::Column *body = new ui::Column();
    body->set_flex(1.0f);
    body->set_gap(6);
    body->set_padding(ui::Insets{4, 8, 6, 8});
    body->set_cross_align(ui::Align::Stretch);

    ctl.toolbar = new explorer::ActionToolbar();
    ctl.toolbar->on_new_folder = [&ctl]() { ctl.request_new_folder(); };
    ctl.toolbar->on_copy = [&ctl]() { ctl.copy_to_clipboard(false); };
    ctl.toolbar->on_cut = [&ctl]() { ctl.copy_to_clipboard(true); };
    ctl.toolbar->on_paste = [&ctl]() { ctl.paste_clipboard(); };
    ctl.toolbar->on_rename = [&ctl]() { ctl.request_rename(); };
    ctl.toolbar->on_trash = [&ctl]() { ctl.request_trash_or_delete(); };
    ctl.toolbar->on_restore = [&ctl]() { ctl.request_restore_trash(); };
    ctl.toolbar->on_delete_perm = [&ctl]() { ctl.request_permanent_delete(); };
    ctl.toolbar->on_empty_trash = [&ctl]() { ctl.request_empty_trash(); };
    ctl.toolbar->on_copy_other = [&ctl]() { ctl.copy_or_move_other_pane(false); };
    ctl.toolbar->on_move_other = [&ctl]() { ctl.copy_or_move_other_pane(true); };
    ctl.toolbar->on_toggle_view = [&ctl]() { ctl.toggle_view_mode(); };
    ctl.toolbar->on_toggle_hidden = [&ctl]() { ctl.toggle_hidden(); };
    body->add_child(ctl.toolbar);

    ui::Row *content_row = new ui::Row();
    content_row->set_flex(1.0f);
    content_row->set_gap(6);
    content_row->set_cross_align(ui::Align::Stretch);

    ctl.sidebar = new explorer::SidebarView();
    ctl.sidebar->on_select_location = [&ctl](const char *path, bool is_trash) {
        explorer::FilePane *p = ctl.active_pane();
        if (!p) return;
        if (is_trash) {
            p->navigate_trash(ctl.trash, true);
        } else {
            p->navigate(path, true);
        }
        ctl.host.set_focus(p, false);
    };
    ctl.sidebar->on_eject_drive = [&ctl](const char *mp) {
        ui::String err;
        if (explorer::unmount_drive(mp, &err)) {
            for (size_t i = 0; i < ctl.tabs.size(); i++) {
                if (ctl.tabs[i].left->current_path() == mp ||
                    explorer::is_subpath_of(ctl.tabs[i].left->current_path().c_str(), mp)) {
                    ctl.tabs[i].left->navigate("/", false);
                }
                if (ctl.tabs[i].right_initialized &&
                    (ctl.tabs[i].right->current_path() == mp ||
                     explorer::is_subpath_of(ctl.tabs[i].right->current_path().c_str(), mp))) {
                    ctl.tabs[i].right->navigate("/", false);
                }
            }
            ctl.refresh_sidebar_data();
            if (ctl.status_bar) {
                ui::String msg = ui::String::format("%s %s",
                                                    explorer::loc_str("Ejected", "Expulsado"), mp);
                ctl.status_bar->set_notice(msg.c_str(), false);
            }
        } else if (ctl.status_bar) {
            ctl.status_bar->set_notice(err.c_str(), true);
        }
    };
    content_row->add_child(ctl.sidebar);

    ctl.panes_row = new ui::Row();
    ctl.panes_row->set_flex(1.0f);
    ctl.panes_row->set_gap(6);
    ctl.panes_row->set_cross_align(ui::Align::Stretch);
    content_row->add_child(ctl.panes_row);

    body->add_child(content_row);
    ctl.root->add_child(body);

    ctl.fkey_bar = new explorer::FunctionKeyBar();
    ctl.fkey_bar->on_command = [&ctl](explorer::FnCommand cmd) { ctl.run_fn_command(cmd); };
    ctl.root->add_child(ctl.fkey_bar);

    ctl.status_bar = new explorer::StatusBar();
    ctl.root->add_child(ctl.status_bar);

    ctl.host.set_root(ctl.root, true);

    /* File operation progress callbacks */
    ctl.op_dialog.on_cancel = [&ctl]() { ctl.op_queue.cancel(); };
    ctl.op_queue.on_progress = [&ctl](const explorer::OpProgress &p) { ctl.op_dialog.update(p); };
    ctl.op_queue.on_finished = [&ctl](const explorer::OpProgress &p) {
        ctl.op_dialog.hide();
        if (!p.failed && !p.cancelled && ctl.pending_clip_clear) {
            ctl.clip_mode = ClipboardMode::None;
            ctl.clip_paths.clear();
        }
        ctl.pending_clip_clear = false;
        ctl.refresh_all();
        if (ctl.status_bar) {
            if (p.failed) {
                ctl.status_bar->set_notice(p.error.c_str(), true);
            } else if (p.cancelled) {
                ctl.status_bar->set_notice(
                    explorer::loc_str("Operation cancelled", "Operación cancelada"), false);
            } else {
                ctl.status_bar->set_notice(explorer::loc_str("Done", "Listo"), false);
            }
        }
        if (explorer::FilePane *ap = ctl.active_pane()) {
            ctl.host.set_focus(ap, false);
        }
    };

    /* Name prompt (New Folder / Rename) */
    ctl.prompt_dialog.on_submit = [&ctl](const ui::String &val) {
        ui::String err;
        bool ok = false;
        PromptAction act = ctl.prompt_action;
        ctl.prompt_action = PromptAction::None;
        if (act == PromptAction::CopyTo || act == PromptAction::MoveTo) {
            /* The file operation reports progress and refreshes when it finishes. */
            if (!ctl.copy_move_to(act == PromptAction::MoveTo, ctl.prompt_target.c_str(),
                                  val.c_str(), &err) &&
                ctl.status_bar) {
                ctl.status_bar->set_notice(err.c_str(), true);
            }
            ctl.prompt_sources.clear();
            ctl.prompt_target.clear();
            if (!ctl.op_queue.active()) {
                if (explorer::FilePane *ap = ctl.active_pane()) ctl.host.set_focus(ap, false);
            }
            return;
        }
        if (act == PromptAction::NewFolder) {
            ok = explorer::create_folder(ctl.prompt_target.c_str(), val.c_str(), nullptr, &err);
        } else if (act == PromptAction::Rename) {
            ok = explorer::rename_entry(ctl.prompt_target.c_str(), val.c_str(), nullptr, &err);
        }
        ctl.prompt_target.clear();
        ctl.refresh_all();
        if (ctl.status_bar) {
            if (!ok) {
                ctl.status_bar->set_notice(err.c_str(), true);
            } else {
                ctl.status_bar->set_notice(explorer::loc_str("Done", "Listo"), false);
            }
        }
        if (explorer::FilePane *ap = ctl.active_pane()) {
            ctl.host.set_focus(ap, false);
        }
    };
    ctl.prompt_dialog.on_cancel = [&ctl]() {
        ctl.prompt_action = PromptAction::None;
        ctl.prompt_target.clear();
        ctl.prompt_sources.clear();
        if (explorer::FilePane *ap = ctl.active_pane()) {
            ctl.host.set_focus(ap, false);
        }
    };

    /* Confirmation dialog (Permanent Delete / Empty Trash) */
    ctl.confirm_dialog.on_result = [&ctl](ui::DialogResult res) {
        ConfirmAction act = ctl.confirm_action;
        ui::Vec<ui::String> targets = ui::move(ctl.confirm_targets);
        ctl.confirm_action = ConfirmAction::None;
        ctl.confirm_targets.clear();

        if (res == ui::DialogResult::Primary) {
            if (act == ConfirmAction::PermanentDelete) {
                ctl.start_file_op(explorer::OpKind::Delete, targets, nullptr, false);
            } else if (act == ConfirmAction::TrashDeletePerm) {
                ui::String last_err;
                for (size_t i = 0; i < targets.size(); i++) {
                    ui::String err;
                    if (!ctl.trash.delete_permanently(targets[i].c_str(), &err)) {
                        last_err = err;
                    }
                }
                ctl.refresh_all();
                if (ctl.status_bar && !last_err.empty()) {
                    ctl.status_bar->set_notice(last_err.c_str(), true);
                }
            } else if (act == ConfirmAction::EmptyTrash) {
                ui::String err;
                bool ok = ctl.trash.empty_trash(&err);
                ctl.refresh_all();
                if (ctl.status_bar) {
                    if (!ok) {
                        ctl.status_bar->set_notice(err.c_str(), true);
                    } else {
                        ctl.status_bar->set_notice(
                            explorer::loc_str("Trash emptied", "Papelera vaciada"), false);
                    }
                }
            }
        }
        if (explorer::FilePane *ap = ctl.active_pane()) {
            ctl.host.set_focus(ap, false);
        }
    };

    ctl.win->on_key = [&ctl](const ui::KeyEvent &ev) {
        if (ctl.handle_global_shortcut(ev)) return;
        ctl.host.dispatch_key(ev);
    };
    ctl.win->on_close = [&ctl]() { ctl.app.quit(0); };
    ctl.win->on_frame = [&ctl]() {
        if (!ctl.ready_printed && ctl.win->configured()) {
            ctl.ready_printed = true;
            uint32_t sc = (ctl.win->scale_120() * 100u + 60u) / 120u;
            const char *cur_p = ctl.active_pane() ? ctl.active_pane()->current_path().c_str() : "/";
            printf("[READY] explorer theme=%s lang=%s size=%dx%d phys=%dx%d scale=%u%% dual=%d "
                   "path=%s\n",
                   theme_mode_name(ui::active_theme_mode()), explorer::explorer_locale(),
                   ctl.win->width(), ctl.win->height(), ctl.win->phys_width(),
                   ctl.win->phys_height(), static_cast<unsigned>(sc), ctl.dual_pane ? 1 : 0, cur_p);
            fflush(stdout);
        }
    };

    ctl.refresh_sidebar_data();
    ctl.new_tab(opts.start_path);

    if (opts.verbose) {
        printf("[OK] explorer: started (pid=%d)\n", static_cast<int>(getpid()));
        fflush(stdout);
    }

    int rc = ctl.app.run();

    if (sig_watch != 0) {
        ctl.app.loop().remove_fd(sig_watch);
    }
    if (sig_fd >= 0) {
        close(sig_fd);
    }
    ctl.cleanup();

    if (opts.verbose) {
        printf("[OK] explorer: exiting (rc=%d)\n", rc);
        fflush(stdout);
    }
    return rc;
}
