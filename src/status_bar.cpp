#include "status_bar.hpp"

#include "font_manager.hpp"
#include "fs_model.hpp"
#include "nav_chrome.hpp"
#include "theme.hpp"

#include <linux/input-event-codes.h>
#include <stdio.h>

namespace explorer {

namespace {

bool pt_in_r(gfx::Rect r, int32_t x, int32_t y) {
    return r.w > 0 && r.h > 0 && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

} // namespace

/* ---------------- StatusBar ---------------- */

StatusBar::StatusBar()
    : visible_count_(0),
      selected_count_(0),
      selected_bytes_(0),
      search_active_(false),
      search_running_(false),
      search_matches_(0),
      search_scanned_(0),
      search_truncated_(false),
      disk_valid_(false),
      disk_free_(0),
      disk_total_(0),
      dual_pane_(false),
      icons_view_(false),
      notice_error_(false) {
    set_fixed_height(HEIGHT);
}

void StatusBar::set_counts(size_t visible, size_t selected, uint64_t selected_bytes) {
    visible_count_ = visible;
    selected_count_ = selected;
    selected_bytes_ = selected_bytes;
    invalidate();
}

void StatusBar::set_search_status(bool active, bool running, size_t matches, size_t scanned,
                                  bool truncated) {
    search_active_ = active;
    search_running_ = running;
    search_matches_ = matches;
    search_scanned_ = scanned;
    search_truncated_ = truncated;
    invalidate();
}

void StatusBar::set_disk_space(bool valid, uint64_t free_bytes, uint64_t total_bytes) {
    disk_valid_ = valid;
    disk_free_ = free_bytes;
    disk_total_ = total_bytes;
    invalidate();
}

void StatusBar::set_mode_hint(bool dual_pane, bool icons_view) {
    if (dual_pane_ != dual_pane || icons_view_ != icons_view) {
        dual_pane_ = dual_pane;
        icons_view_ = icons_view;
        invalidate();
    }
}

void StatusBar::set_notice(const char *text, bool is_error) {
    notice_ = text ? text : "";
    notice_error_ = is_error;
    invalidate();
}

void StatusBar::clear_notice() {
    if (!notice_.empty()) {
        notice_.clear();
        notice_error_ = false;
        invalidate();
    }
}

ui::String StatusBar::left_text() const {
    if (!notice_.empty()) {
        return notice_;
    }
    if (search_active_) {
        if (search_running_) {
            return ui::String::format("%s %zu %s, %zu %s", loc_str("Searching...", "Buscando..."),
                                      search_matches_, loc_str("matches", "resultados"),
                                      search_scanned_, loc_str("scanned", "revisados"));
        }
        if (search_truncated_) {
            return ui::String::format("%zu %s (%s)", search_matches_,
                                      loc_str("matches", "resultados"),
                                      loc_str("limit reached", "límite alcanzado"));
        }
        return ui::String::format("%zu %s (%zu %s)", search_matches_,
                                  loc_str("matches", "resultados"), search_scanned_,
                                  loc_str("scanned", "revisados"));
    }

    const char *item_w = (visible_count_ == 1) ? loc_str("item", "elemento")
                                               : loc_str("items", "elementos");
    if (selected_count_ > 0) {
        const char *sel_w = (selected_count_ == 1) ? loc_str("selected", "seleccionado")
                                                   : loc_str("selected", "seleccionados");
        if (selected_bytes_ > 0) {
            ui::String sz = format_size(selected_bytes_, false);
            return ui::String::format("%zu %s  |  %zu %s (%s)", visible_count_, item_w,
                                      selected_count_, sel_w, sz.c_str());
        }
        return ui::String::format("%zu %s  |  %zu %s", visible_count_, item_w, selected_count_,
                                  sel_w);
    }
    return ui::String::format("%zu %s", visible_count_, item_w);
}

ui::String StatusBar::right_text() const {
    const char *view_s = icons_view_ ? loc_str("Icons", "Iconos") : loc_str("Details", "Detalles");
    const char *pane_s = dual_pane_ ? loc_str("Dual", "Doble") : loc_str("Single", "Simple");
    if (disk_valid_ && disk_total_ > 0) {
        ui::String free_s = format_size(disk_free_, false);
        ui::String tot_s = format_size(disk_total_, false);
        return ui::String::format("%s: %s / %s  |  %s  |  %s", loc_str("Free", "Libre"),
                                  free_s.c_str(), tot_s.c_str(), pane_s, view_s);
    }
    return ui::String::format("%s  |  %s", pane_s, view_s);
}

ui::Size StatusBar::measure(ui::Size available) {
    measured_size_ = apply_constraints(ui::Size{ui::max(240, available.w), HEIGHT});
    return measured_size_;
}

void StatusBar::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rect(bounds_, th.card_bg_secondary);
    ctx.fill_rect(gfx::Rect{bounds_.x, bounds_.y, bounds_.w, 1}, th.divider);

    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    if (!fc || !fc->valid()) return;
    int32_t lh = ui::phys_to_logical(fc->line_height(), ctx.scale_120());
    int32_t ty = bounds_.y + (bounds_.h - lh) / 2;

    ui::String rtxt = right_text();
    gfx::TextMetrics rm = ui::fonts().measure_style(ui::TextStyle::Caption, rtxt.c_str());
    int32_t rx = bounds_.x + bounds_.w - rm.width - 12;
    int32_t left_max_w = ui::max(0, rx - (bounds_.x + 12) - 12);

    ui::String ltxt = left_text();
    gfx::Color lcol = (!notice_.empty() && notice_error_) ? th.danger : th.text_secondary;
    if (left_max_w > 0 && ctx.push_clip(gfx::Rect{bounds_.x + 12, bounds_.y, left_max_w, bounds_.h})) {
        ctx.draw_text(*fc, bounds_.x + 12, ty, ltxt.c_str(), lcol);
        ctx.pop_clip();
    }

    if (rx > bounds_.x + 12 &&
        ctx.push_clip(gfx::Rect{rx, bounds_.y, ui::max(0, bounds_.x + bounds_.w - rx - 8),
                                bounds_.h})) {
        ctx.draw_text(*fc, rx, ty, rtxt.c_str(), th.text_secondary);
        ctx.pop_clip();
    }
}

/* ---------------- NamePromptDialog ---------------- */

NamePromptDialog::NamePromptDialog()
    : open_host_(nullptr),
      open_(false),
      card_rect_{0, 0, 0, 0},
      input_(nullptr),
      ok_btn_(nullptr),
      cancel_btn_(nullptr) {
    focusable_ = true;

    input_ = new ui::TextBox("");
    input_->on_submit = [this](const ui::String &) { close(true); };
    add_child(input_);

    ok_btn_ = new ui::Button("OK", ui::ButtonVariant::Accent);
    ok_btn_->on_click = [this]() { close(true); };
    add_child(ok_btn_);

    cancel_btn_ = new ui::Button("Cancel", ui::ButtonVariant::Standard);
    cancel_btn_->on_click = [this]() { close(false); };
    add_child(cancel_btn_);
}

NamePromptDialog::~NamePromptDialog() {
    if (open_ && open_host_) {
        open_host_->remove_overlay(this);
        open_ = false;
        open_host_ = nullptr;
    }
}

void NamePromptDialog::show(ui::WidgetHost *host, const char *title, const char *initial_text,
                            const char *ok_label) {
    if (!host) return;
    title_ = title ? title : "";
    input_->set_text(initial_text ? initial_text : "");
    input_->select_all();
    ok_btn_->set_label(ok_label && ok_label[0] ? ok_label : loc_str("OK", "Aceptar"));
    cancel_btn_->set_label(loc_str("Cancel", "Cancelar"));

    if (!open_) {
        open_ = true;
        open_host_ = host;
        host->push_overlay(this, true);
    }
    host->set_focus(input_, false);
    invalidate_layout();
    invalidate();
}

void NamePromptDialog::close(bool accepted) {
    if (!open_) return;
    ui::String val = input_->text();
    open_ = false;
    ui::WidgetHost *h = open_host_;
    open_host_ = nullptr;
    if (h) {
        h->remove_overlay(this);
    }
    if (accepted) {
        if (on_submit) on_submit(val);
    } else {
        if (on_cancel) on_cancel();
    }
}

ui::Size NamePromptDialog::measure(ui::Size available) {
    measured_size_ = available;
    return measured_size_;
}

void NamePromptDialog::arrange(gfx::Rect bounds) {
    bounds_ = bounds;
    layout_dirty_ = false;
    int32_t cw = ui::min(480, ui::max(280, bounds.w - 48));
    int32_t ch = 152;
    card_rect_ = gfx::Rect{bounds.x + (bounds.w - cw) / 2, bounds.y + (bounds.h - ch) / 2, cw, ch};

    input_->arrange(gfx::Rect{card_rect_.x + 20, card_rect_.y + 54, cw - 40, 34});

    int32_t bw = 96;
    int32_t bh = 32;
    int32_t by = card_rect_.y + ch - bh - 16;
    cancel_btn_->arrange(gfx::Rect{card_rect_.x + cw - bw - 20, by, bw, bh});
    ok_btn_->arrange(gfx::Rect{card_rect_.x + cw - bw * 2 - 28, by, bw, bh});
}

void NamePromptDialog::paint(ui::PaintContext &ctx) {
    if (!open_) return;
    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rect(bounds_, th.dialog_scrim);
    ui::draw_elevation_shadow(ctx.canvas(), ctx.to_phys_rect(card_rect_),
                              ctx.to_phys(th.radius_overlay), 4);
    ui::draw_acrylic_surface(ctx.canvas(), ctx.to_phys_rect(card_rect_),
                             ctx.to_phys(th.radius_overlay), th);

    const gfx::Font *ft = ui::fonts().get_style(ui::TextStyle::Subtitle, ctx.scale_120());
    if (ft && ft->valid()) {
        ctx.draw_text(*ft, card_rect_.x + 20, card_rect_.y + 18, title_.c_str(), th.text_primary);
    }
    paint_children(ctx);
}

ui::Widget *NamePromptDialog::hit_test(int32_t x, int32_t y) {
    if (!open_ || !pt_in_r(bounds_, x, y)) return nullptr;
    if (Widget *c = hit_test_children(x, y)) return c;
    return this;
}

bool NamePromptDialog::on_pointer(const ui::PointerEvent &ev) {
    if (!open_) return false;
    if (ev.kind == ui::PointerEventKind::Down && !pt_in_r(card_rect_, ev.x, ev.y)) {
        close(false);
    }
    return true;
}

bool NamePromptDialog::on_key(const ui::KeyEvent &ev) {
    if (!open_ || ev.kind != ui::KeyEventKind::Down) return false;
    if (ev.keycode == KEY_ESC) {
        close(false);
        return true;
    }
    if (ev.keycode == KEY_ENTER || ev.keycode == KEY_KPENTER) {
        close(true);
        return true;
    }
    return false;
}

} // namespace explorer
