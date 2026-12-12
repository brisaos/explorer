#include "nav_chrome.hpp"

#include "font_manager.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "theme.hpp"

#include <linux/input-event-codes.h>
#include <string.h>

namespace explorer {

namespace {

bool g_has_locale_override = false;
bool g_override_spanish = false;

bool pt_in(gfx::Rect r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

} // namespace

void set_explorer_locale(const char *lang) {
    if (!lang || !lang[0]) return;
    ui::i18n().set_locale(lang);
    g_has_locale_override = true;
    g_override_spanish = (strncmp(lang, "es", 2) == 0 || strncmp(lang, "ES", 2) == 0);
}

const char *explorer_locale() {
    return is_spanish_locale() ? "es" : "en";
}

bool is_spanish_locale() {
    if (g_has_locale_override) return g_override_spanish;
    return strncmp(ui::i18n().current_locale(), "es", 2) == 0;
}

const char *loc_str(const char *en, const char *es) {
    return is_spanish_locale() ? es : en;
}

/* ---------------- MicaRoot ---------------- */

MicaRoot::MicaRoot() {
    set_cross_align(ui::Align::Stretch);
    set_gap(0);
}

void MicaRoot::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    gfx::Rect phys = ctx.to_phys_rect(bounds());
    ui::draw_mica_backdrop(ctx.canvas(), phys, th);
    paint_children(ctx);
}

/* ---------------- ExplorerTabBar ---------------- */

ExplorerTabBar::ExplorerTabBar()
    : active_idx_(0),
      dual_pane_(false),
      show_hidden_(false),
      add_rect_{0, 0, 0, 0},
      dual_rect_{0, 0, 0, 0},
      theme_rect_{0, 0, 0, 0},
      hovered_tab_(-1),
      hovered_close_(-1),
      hovered_add_(false),
      hovered_dual_(false),
      hovered_theme_(false) {
    set_fixed_height(HEIGHT);
}

void ExplorerTabBar::sync_tabs(const ui::Vec<TabBadge> &tabs, int32_t active_idx) {
    tabs_.clear();
    for (size_t i = 0; i < tabs.size(); i++) {
        TabVisual tv;
        tv.title = tabs[i].title;
        tv.icon = tabs[i].icon.empty() ? ui::String("folder") : tabs[i].icon;
        tabs_.push_back(ui::move(tv));
    }
    active_idx_ = active_idx;
    layout_rects();
    invalidate();
}

void ExplorerTabBar::set_dual_pane(bool dual) {
    if (dual_pane_ != dual) {
        dual_pane_ = dual;
        invalidate();
    }
}

void ExplorerTabBar::set_show_hidden(bool show_hidden) {
    show_hidden_ = show_hidden;
}

ui::Size ExplorerTabBar::measure(ui::Size available) {
    measured_size_ = apply_constraints(ui::Size{ui::max(320, available.w), HEIGHT});
    return measured_size_;
}

void ExplorerTabBar::arrange(gfx::Rect bounds) {
    Widget::arrange(bounds);
    layout_rects();
}

void ExplorerTabBar::layout_rects() {
    int32_t x = bounds_.x + 8;
    int32_t y = bounds_.y + 4;
    int32_t h = ui::max(24, bounds_.h - 8);

    theme_rect_ = gfx::Rect{bounds_.x + bounds_.w - 36, y, 28, h};
    int32_t dual_w = 78;
    dual_rect_ = gfx::Rect{theme_rect_.x - dual_w - 6, y, dual_w, h};

    int32_t avail_tabs = ui::max(0, dual_rect_.x - x - 36);
    int32_t n = static_cast<int32_t>(tabs_.size());
    int32_t tw = (n > 0) ? ui::clamp(avail_tabs / n - 4, 84, 186) : 140;

    for (int32_t i = 0; i < n; i++) {
        gfx::Rect tr{x, y, tw, h};
        tabs_[static_cast<size_t>(i)].rect = tr;
        tabs_[static_cast<size_t>(i)].close_rect =
            gfx::Rect{tr.x + tr.w - 22, tr.y + (tr.h - 18) / 2, 18, 18};
        x += tw + 4;
    }
    add_rect_ = gfx::Rect{x + 2, y, 28, h};
}

void ExplorerTabBar::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    const gfx::Font *f = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    int32_t lh = f ? ui::phys_to_logical(f->line_height(), ctx.scale_120()) : 14;

    for (size_t i = 0; i < tabs_.size(); i++) {
        int32_t idx = static_cast<int32_t>(i);
        bool active = (idx == active_idx_);
        bool hov = (idx == hovered_tab_);
        const gfx::Rect &tr = tabs_[i].rect;
        if (tr.w <= 0) continue;

        gfx::Color bg = active ? th.card_bg
                               : (hov ? th.ctrl_hover : gfx::Color::rgba(0, 0, 0, 0));
        if (bg.a > 0) {
            ctx.fill_rounded_rect(tr, th.radius_control, bg);
        }
        if (active) {
            ctx.stroke_rounded_rect(tr, th.radius_control, th.border_width, th.ctrl_border);
            ctx.fill_rect(gfx::Rect{tr.x + 8, tr.y + tr.h - 2, ui::max(0, tr.w - 16), 2},
                          th.accent);
        }

        ui::icons().draw(ctx, tabs_[i].icon.c_str(), tr.x + 8, tr.y + (tr.h - 14) / 2, 14,
                         active ? th.accent : th.text_secondary);

        if (f && f->valid()) {
            int32_t tx = tr.x + 26;
            int32_t tw = ui::max(0, tabs_[i].close_rect.x - tx - 4);
            if (tw > 4 && ctx.push_clip(gfx::Rect{tx, tr.y, tw, tr.h})) {
                ctx.draw_text(*f, tx, tr.y + (tr.h - lh) / 2, tabs_[i].title.c_str(),
                              active ? th.text_primary : th.text_secondary);
                ctx.pop_clip();
            }
        }

        const gfx::Rect &cr = tabs_[i].close_rect;
        if (hovered_close_ == idx) {
            ctx.fill_rounded_rect(cr, 4, th.ctrl_pressed);
        }
        ui::icons().draw(ctx, "close", cr.x + (cr.w - 10) / 2, cr.y + (cr.h - 10) / 2, 10,
                         (active || hovered_close_ == idx) ? th.text_primary : th.text_secondary);
    }

    /* '+' New tab button. */
    if (hovered_add_) {
        ctx.fill_rounded_rect(add_rect_, th.radius_control, th.ctrl_hover);
    }
    ui::icons().draw(ctx, "plus", add_rect_.x + (add_rect_.w - 14) / 2,
                     add_rect_.y + (add_rect_.h - 14) / 2, 14, th.text_primary);

    /* Dual-Pane toggle pill ('Split' / 'Doble'). */
    gfx::Color dual_bg = dual_pane_ ? th.accent : (hovered_dual_ ? th.ctrl_hover : th.ctrl_fill);
    gfx::Color dual_fg = dual_pane_ ? th.text_on_accent : th.text_primary;
    ctx.fill_rounded_rect(dual_rect_, th.radius_control, dual_bg);
    ctx.stroke_rounded_rect(dual_rect_, th.radius_control, th.border_width,
                            dual_pane_ ? th.accent : th.ctrl_border);
    ui::icons().draw(ctx, "desktop", dual_rect_.x + 7, dual_rect_.y + (dual_rect_.h - 13) / 2, 13,
                     dual_fg);
    if (f && f->valid()) {
        ctx.draw_text(*f, dual_rect_.x + 24, dual_rect_.y + (dual_rect_.h - lh) / 2,
                      loc_str("Split F3", "Doble F3"), dual_fg);
    }

    /* Theme toggle button. */
    if (hovered_theme_) {
        ctx.fill_rounded_rect(theme_rect_, th.radius_control, th.ctrl_hover);
    }
    const char *theme_ico = (th.mode == ui::ThemeMode::Dark) ? "sun" : "moon";
    ui::icons().draw(ctx, theme_ico, theme_rect_.x + (theme_rect_.w - 14) / 2,
                     theme_rect_.y + (theme_rect_.h - 14) / 2, 14, th.text_primary);
}

bool ExplorerTabBar::on_pointer(const ui::PointerEvent &ev) {
    if (ev.kind == ui::PointerEventKind::Leave) {
        if (hovered_tab_ != -1 || hovered_close_ != -1 || hovered_add_ || hovered_dual_ ||
            hovered_theme_) {
            hovered_tab_ = -1;
            hovered_close_ = -1;
            hovered_add_ = false;
            hovered_dual_ = false;
            hovered_theme_ = false;
            invalidate();
        }
        return false;
    }

    if (ev.kind == ui::PointerEventKind::Motion) {
        int32_t nt = -1;
        int32_t nc = -1;
        for (size_t i = 0; i < tabs_.size(); i++) {
            if (pt_in(tabs_[i].close_rect, ev.x, ev.y)) {
                nt = nc = static_cast<int32_t>(i);
                break;
            }
            if (pt_in(tabs_[i].rect, ev.x, ev.y)) {
                nt = static_cast<int32_t>(i);
                break;
            }
        }
        bool na = pt_in(add_rect_, ev.x, ev.y);
        bool nd = pt_in(dual_rect_, ev.x, ev.y);
        bool nth = pt_in(theme_rect_, ev.x, ev.y);
        if (nt != hovered_tab_ || nc != hovered_close_ || na != hovered_add_ ||
            nd != hovered_dual_ || nth != hovered_theme_) {
            hovered_tab_ = nt;
            hovered_close_ = nc;
            hovered_add_ = na;
            hovered_dual_ = nd;
            hovered_theme_ = nth;
            invalidate();
        }
        return true;
    }

    if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Left) {
        for (size_t i = 0; i < tabs_.size(); i++) {
            if (pt_in(tabs_[i].close_rect, ev.x, ev.y)) {
                if (on_close_tab) on_close_tab(static_cast<int32_t>(i));
                return true;
            }
            if (pt_in(tabs_[i].rect, ev.x, ev.y)) {
                if (on_select_tab) on_select_tab(static_cast<int32_t>(i));
                return true;
            }
        }
        if (pt_in(add_rect_, ev.x, ev.y)) {
            if (on_new_tab) on_new_tab();
            return true;
        }
        if (pt_in(dual_rect_, ev.x, ev.y)) {
            if (on_toggle_dual) on_toggle_dual();
            return true;
        }
        if (pt_in(theme_rect_, ev.x, ev.y)) {
            if (on_toggle_theme) on_toggle_theme();
            return true;
        }
    }
    return false;
}

/* ---------------- BreadcrumbBar ---------------- */

BreadcrumbBar::BreadcrumbBar()
    : path_("/"),
      is_trash_(false),
      editing_(false),
      hovered_crumb_(-1),
      path_box_(new ui::TextBox("/path", false)) {
    set_fixed_height(HEIGHT);
    set_flex(1.0f);
    path_box_->set_visible(false);
    path_box_->on_submit = [this](const ui::String &s) {
        ui::String target = s;
        end_edit();
        if (!target.empty() && on_navigate) {
            on_navigate(target.c_str());
        }
    };
    add_child(path_box_);
    rebuild_crumbs();
}

void BreadcrumbBar::set_path(const char *path, bool is_trash) {
    is_trash_ = is_trash;
    path_ = is_trash ? ui::String("trash://") : normalize_path(path);
    if (editing_) {
        path_box_->set_text(path_.c_str());
    }
    rebuild_crumbs();
    invalidate();
}

void BreadcrumbBar::begin_edit() {
    editing_ = true;
    path_box_->set_text(path_.c_str());
    path_box_->set_visible(true);
    path_box_->arrange(bounds_);
    path_box_->select_all();
    if (host_) {
        host_->set_focus(path_box_, true);
    }
    invalidate();
}

void BreadcrumbBar::end_edit() {
    if (!editing_) return;
    editing_ = false;
    path_box_->set_visible(false);
    invalidate();
}

void BreadcrumbBar::rebuild_crumbs() {
    crumbs_.clear();
    hovered_crumb_ = -1;
    if (is_trash_) {
        CrumbRect cr;
        cr.part.label = loc_str("Trash", "Papelera");
        cr.part.path = "trash://";
        crumbs_.push_back(ui::move(cr));
    } else {
        ui::Vec<BreadcrumbPart> parts;
        split_breadcrumbs(path_.c_str(), &parts);
        for (size_t i = 0; i < parts.size(); i++) {
            CrumbRect cr;
            cr.part = ui::move(parts[i]);
            crumbs_.push_back(ui::move(cr));
        }
    }
    layout_crumbs();
}

void BreadcrumbBar::layout_crumbs() {
    int32_t x = bounds_.x + 28; /* Leave room for leading folder/trash icon. */
    int32_t y = bounds_.y + 3;
    int32_t h = ui::max(18, bounds_.h - 6);
    int32_t max_x = bounds_.x + bounds_.w - 6;

    for (size_t i = 0; i < crumbs_.size(); i++) {
        gfx::TextMetrics m =
            ui::fonts().measure_style(ui::TextStyle::Caption, crumbs_[i].part.label.c_str());
        int32_t w = ui::clamp(m.width + 14, 22, 160);
        if (x + w > max_x && i + 1 < crumbs_.size()) {
            w = ui::max(22, max_x - x);
        }
        crumbs_[i].rect = gfx::Rect{x, y, ui::max(0, ui::min(w, max_x - x)), h};
        x += w + 12; /* chevron gap */
    }
}

ui::Size BreadcrumbBar::measure(ui::Size available) {
    measured_size_ = apply_constraints(ui::Size{ui::max(160, available.w), HEIGHT});
    return measured_size_;
}

void BreadcrumbBar::arrange(gfx::Rect bounds) {
    Widget::arrange(bounds);
    path_box_->arrange(bounds);
    layout_crumbs();
}

void BreadcrumbBar::paint(ui::PaintContext &ctx) {
    if (editing_) {
        paint_children(ctx);
        return;
    }

    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rounded_rect(bounds_, th.radius_control, th.card_bg);
    ctx.stroke_rounded_rect(bounds_, th.radius_control, th.border_width, th.ctrl_border);

    ui::icons().draw(ctx, is_trash_ ? "warning" : "folder", bounds_.x + 8,
                     bounds_.y + (bounds_.h - 14) / 2, 14, th.accent);

    const gfx::Font *f = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    int32_t lh = f ? ui::phys_to_logical(f->line_height(), ctx.scale_120()) : 14;

    if (ctx.push_clip(gfx::Rect{bounds_.x + 24, bounds_.y, ui::max(0, bounds_.w - 28), bounds_.h})) {
        for (size_t i = 0; i < crumbs_.size(); i++) {
            const gfx::Rect &r = crumbs_[i].rect;
            if (r.w <= 0) break;
            bool is_last = (i + 1 == crumbs_.size());
            if (static_cast<int32_t>(i) == hovered_crumb_) {
                ctx.fill_rounded_rect(r, 4, th.ctrl_hover);
            }
            if (f && f->valid()) {
                if (ctx.push_clip(r)) {
                    ctx.draw_text(*f, r.x + 7, r.y + (r.h - lh) / 2, crumbs_[i].part.label.c_str(),
                                  is_last ? th.text_primary : th.text_secondary);
                    ctx.pop_clip();
                }
            }
            if (!is_last && r.x + r.w + 10 < bounds_.x + bounds_.w) {
                ui::icons().draw(ctx, "chevron-right", r.x + r.w + 1,
                                 bounds_.y + (bounds_.h - 10) / 2, 10, th.text_secondary);
            }
        }
        ctx.pop_clip();
    }
}

ui::Widget *BreadcrumbBar::hit_test(int32_t x, int32_t y) {
    if (!visible_ || !pt_in(bounds_, x, y)) {
        return nullptr;
    }
    if (editing_) {
        return path_box_->hit_test(x, y);
    }
    return this;
}

bool BreadcrumbBar::on_pointer(const ui::PointerEvent &ev) {
    if (editing_) return false;
    if (ev.kind == ui::PointerEventKind::Leave) {
        if (hovered_crumb_ != -1) {
            hovered_crumb_ = -1;
            invalidate();
        }
        return false;
    }
    if (ev.kind == ui::PointerEventKind::Motion) {
        int32_t next = -1;
        for (size_t i = 0; i < crumbs_.size(); i++) {
            if (pt_in(crumbs_[i].rect, ev.x, ev.y)) {
                next = static_cast<int32_t>(i);
                break;
            }
        }
        if (next != hovered_crumb_) {
            hovered_crumb_ = next;
            invalidate();
        }
        return true;
    }
    if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Left) {
        for (size_t i = 0; i < crumbs_.size(); i++) {
            if (pt_in(crumbs_[i].rect, ev.x, ev.y)) {
                if (on_navigate) {
                    on_navigate(crumbs_[i].part.path.c_str());
                }
                return true;
            }
        }
        begin_edit();
        return true;
    }
    return false;
}

bool BreadcrumbBar::on_key(const ui::KeyEvent &ev) {
    if (editing_ && ev.kind == ui::KeyEventKind::Down && ev.keycode == KEY_ESC) {
        end_edit();
        return true;
    }
    return false;
}

/* ---------------- NavSearchBar ---------------- */

NavSearchBar::NavSearchBar()
    : btn_back_(new ui::Button("<", ui::ButtonVariant::Subtle)),
      btn_fwd_(new ui::Button(">", ui::ButtonVariant::Subtle)),
      btn_up_(new ui::Button("^", ui::ButtonVariant::Subtle)),
      btn_refresh_(new ui::Button("", ui::ButtonVariant::Subtle)),
      crumbs_(new BreadcrumbBar()),
      search_box_(new ui::TextBox(loc_str("Filter or Enter to search...",
                                          "Filtrar o Enter para buscar..."),
                                  false)),
      btn_deep_(new ui::Button("", ui::ButtonVariant::Standard)),
      recursive_(false),
      suppress_search_cb_(false) {
    set_fixed_height(HEIGHT);
    set_padding(ui::Insets{5, 8, 5, 8});
    set_gap(5);
    set_cross_align(ui::Align::Center);

    auto cfg_nav_btn = [](ui::Button *b, int32_t w) {
        b->set_fixed_size(w, 30);
        b->set_padding(ui::Insets{2, 4, 2, 4});
    };
    cfg_nav_btn(btn_back_, 30);
    cfg_nav_btn(btn_fwd_, 30);
    cfg_nav_btn(btn_up_, 30);
    cfg_nav_btn(btn_refresh_, 30);
    btn_refresh_->set_icon_name("redo");

    search_box_->set_fixed_size(196, 30);
    btn_deep_->set_fixed_size(32, 30);
    btn_deep_->set_padding(ui::Insets{2, 4, 2, 4});
    btn_deep_->set_icon_name("search");

    btn_back_->on_click = [this]() {
        if (on_back) on_back();
    };
    btn_fwd_->on_click = [this]() {
        if (on_forward) on_forward();
    };
    btn_up_->on_click = [this]() {
        if (on_up) on_up();
    };
    btn_refresh_->on_click = [this]() {
        if (on_refresh) on_refresh();
    };
    crumbs_->on_navigate = [this](const char *p) {
        if (on_navigate) on_navigate(p);
    };
    search_box_->on_change = [this](const ui::String &s) {
        if (suppress_search_cb_) return;
        if (s.empty() && recursive_) {
            set_recursive_mode(false);
        }
        if (on_search_changed) {
            on_search_changed(s.c_str(), recursive_);
        }
    };
    search_box_->on_submit = [this](const ui::String &s) {
        if (!s.empty()) {
            set_recursive_mode(true);
            if (on_search_submit) {
                on_search_submit(s.c_str());
            }
        }
    };
    btn_deep_->on_click = [this]() {
        if (!search_box_->text().empty()) {
            set_recursive_mode(!recursive_);
            if (recursive_) {
                if (on_search_submit) on_search_submit(search_box_->text().c_str());
            } else {
                if (on_search_changed) on_search_changed(search_box_->text().c_str(), false);
            }
        } else {
            focus_search();
        }
    };

    add_child(btn_back_);
    add_child(btn_fwd_);
    add_child(btn_up_);
    add_child(btn_refresh_);
    add_child(crumbs_);
    add_child(search_box_);
    add_child(btn_deep_);
}

void NavSearchBar::set_nav_enabled(bool can_back, bool can_forward, bool can_up) {
    btn_back_->set_enabled(can_back);
    btn_fwd_->set_enabled(can_forward);
    btn_up_->set_enabled(can_up);
}

void NavSearchBar::set_path(const char *path, bool is_trash) {
    crumbs_->set_path(path, is_trash);
}

void NavSearchBar::focus_path_edit() {
    crumbs_->begin_edit();
}

void NavSearchBar::focus_search() {
    if (host_) {
        host_->set_focus(search_box_, true);
        search_box_->select_all();
    }
}

void NavSearchBar::clear_search(bool notify) {
    suppress_search_cb_ = !notify;
    search_box_->set_text("");
    set_recursive_mode(false);
    suppress_search_cb_ = false;
    if (notify && on_search_changed) {
        on_search_changed("", false);
    }
}

void NavSearchBar::set_recursive_mode(bool recursive) {
    recursive_ = recursive;
    btn_deep_->set_variant(recursive ? ui::ButtonVariant::Accent : ui::ButtonVariant::Standard);
}

void NavSearchBar::refresh_labels() {
    search_box_->set_placeholder(
        loc_str("Filter or Enter to search...", "Filtrar o Enter para buscar..."));
    crumbs_->set_path(crumbs_->path().c_str(), crumbs_->path() == "trash://");
}

} // namespace explorer
