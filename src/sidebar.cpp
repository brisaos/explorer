#include "sidebar.hpp"

#include "font_manager.hpp"
#include "fs_model.hpp"
#include "icons.hpp"
#include "nav_chrome.hpp"
#include "theme.hpp"
#include "widgets.hpp"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace explorer {

namespace {

bool pt_in_r(gfx::Rect r, int32_t x, int32_t y) {
    return r.w > 0 && r.h > 0 && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

ui::String default_home_dir() {
    const char *h = getenv("HOME");
    if (h && h[0] == '/') {
        return normalize_path(h);
    }
    return ui::String("/home");
}

} // namespace

SidebarView::SidebarView()
    : active_path_("/"),
      active_is_trash_(false),
      trash_count_(0),
      hovered_idx_(-1),
      hovered_eject_(-1),
      focused_idx_(1),
      scroll_y_(0),
      content_h_(0) {
    focusable_ = true;
    set_fixed_width(WIDTH);
    rebuild_items();
}

void SidebarView::set_active_path(const char *path, bool is_trash) {
    active_is_trash_ = is_trash;
    active_path_ = is_trash ? ui::String("trash://") : normalize_path(path);
    invalidate();
}

void SidebarView::set_trash_count(size_t count) {
    if (trash_count_ != count) {
        trash_count_ = count;
        rebuild_items();
    }
}

void SidebarView::set_drives(const ui::Vec<DriveInfo> &drives) {
    drives_ = drives;
    rebuild_items();
}

void SidebarView::rebuild_items() {
    rows_.clear();

    auto add_header = [this](const char *label) {
        NavRow r;
        r.is_header = true;
        r.label = label;
        rows_.push_back(ui::move(r));
    };

    auto add_quick = [this](const char *label, const char *path, const char *icon, bool is_trash,
                            size_t badge) {
        NavRow r;
        r.is_trash = is_trash;
        r.label = label;
        r.path = path;
        r.icon = icon;
        r.badge_count = badge;
        rows_.push_back(ui::move(r));
    };

    add_header(loc_str("Quick Access", "Acceso rápido"));
    ui::String home = default_home_dir();
    add_quick(loc_str("Home", "Inicio"), home.c_str(), "home", false, 0);
    add_quick(loc_str("Root (/)", "Raíz (/)"), "/", "desktop", false, 0);
    add_quick("Temp (/tmp)", "/tmp", "folder", false, 0);
    add_quick(loc_str("Trash", "Papelera"), "trash://", "warning", true, trash_count_);

    add_header(loc_str("Drives", "Unidades"));
    for (size_t i = 0; i < drives_.size(); i++) {
        const DriveInfo &d = drives_[i];
        NavRow r;
        r.is_drive = true;
        r.removable = d.removable;
        r.label = d.name;
        r.path = d.mount_point;
        r.icon = d.removable ? "folder" : "desktop";
        if (d.total_bytes > 0) {
            r.usage = d.usage_ratio();
            ui::String free_s = format_size(d.free_bytes, false);
            r.subtitle = ui::String::format("%s %s", free_s.c_str(), loc_str("free", "libre"));
        } else {
            r.subtitle = d.fs_type;
        }
        rows_.push_back(ui::move(r));
    }

    if (focused_idx_ < 0 || static_cast<size_t>(focused_idx_) >= rows_.size() ||
        rows_[static_cast<size_t>(focused_idx_)].is_header) {
        focused_idx_ = next_selectable(-1, 1);
    }
    layout_rows();
    invalidate();
}

void SidebarView::layout_rows() {
    int32_t x = bounds_.x + 6;
    int32_t w = ui::max(0, bounds_.w - 12);
    int32_t y = bounds_.y + 8 - scroll_y_;

    int32_t total = 8;
    for (size_t i = 0; i < rows_.size(); i++) {
        int32_t rh = rows_[i].is_header ? 24 : (rows_[i].is_drive ? 48 : 32);
        if (rows_[i].is_header && i > 0) {
            y += 6;
            total += 6;
        }
        rows_[i].rect = gfx::Rect{x, y, w, rh};
        if (rows_[i].is_drive && rows_[i].removable) {
            rows_[i].eject_rect = gfx::Rect{x + w - 24, y + 5, 20, 20};
        } else {
            rows_[i].eject_rect = gfx::Rect{0, 0, 0, 0};
        }
        y += rh + 2;
        total += rh + 2;
    }
    content_h_ = total + 8;
    clamp_scroll();
}

void SidebarView::clamp_scroll() {
    int32_t max_s = ui::max(0, content_h_ - bounds_.h);
    int32_t next = ui::clamp(scroll_y_, 0, max_s);
    if (next != scroll_y_) {
        scroll_y_ = next;
    }
}

bool SidebarView::is_row_active(const NavRow &r) const {
    if (r.is_header) return false;
    if (r.is_trash) return active_is_trash_;
    if (active_is_trash_) return false;
    return r.path == active_path_;
}

int32_t SidebarView::next_selectable(int32_t from, int32_t delta) const {
    int32_t n = static_cast<int32_t>(rows_.size());
    if (n == 0) return -1;
    int32_t idx = from + delta;
    while (idx >= 0 && idx < n) {
        if (!rows_[static_cast<size_t>(idx)].is_header) return idx;
        idx += delta;
    }
    return from;
}

ui::Size SidebarView::measure(ui::Size available) {
    measured_size_ = apply_constraints(ui::Size{WIDTH, ui::max(160, available.h)});
    return measured_size_;
}

void SidebarView::arrange(gfx::Rect bounds) {
    Widget::arrange(bounds);
    layout_rows();
}

void SidebarView::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rounded_rect(bounds_, th.radius_card, th.card_bg);
    ctx.stroke_rounded_rect(bounds_, th.radius_card, th.border_width, th.ctrl_border);

    const gfx::Font *fb = ui::fonts().get_style(ui::TextStyle::Body, ctx.scale_120());
    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    int32_t lh_b = fb ? ui::phys_to_logical(fb->line_height(), ctx.scale_120()) : 16;
    int32_t lh_c = fc ? ui::phys_to_logical(fc->line_height(), ctx.scale_120()) : 14;

    if (ctx.push_clip(gfx::Rect{bounds_.x + 2, bounds_.y + 2, ui::max(0, bounds_.w - 4),
                                ui::max(0, bounds_.h - 4)})) {
        for (size_t i = 0; i < rows_.size(); i++) {
            const NavRow &row = rows_[i];
            const gfx::Rect &r = row.rect;
            if (r.y + r.h < bounds_.y || r.y > bounds_.y + bounds_.h) {
                continue;
            }
            if (row.is_header) {
                if (fc && fc->valid()) {
                    ctx.draw_text(*fc, r.x + 8, r.y + (r.h - lh_c) / 2, row.label.c_str(),
                                  th.text_secondary);
                }
                continue;
            }

            int32_t idx = static_cast<int32_t>(i);
            bool active = is_row_active(row);
            bool hov = (idx == hovered_idx_);
            if (active || hov) {
                ctx.fill_rounded_rect(r, th.radius_control,
                                      active ? th.ctrl_pressed : th.ctrl_hover);
            }
            if (active) {
                ctx.fill_rounded_rect(gfx::Rect{r.x + 2, r.y + 7, 3, ui::max(12, r.h - 14)}, 2,
                                      th.accent);
            }

            int32_t ico_y = row.is_drive ? (r.y + 7) : (r.y + (r.h - 15) / 2);
            ui::icons().draw(ctx, row.icon.c_str(), r.x + 10, ico_y, 15,
                             active ? th.accent : th.text_primary);

            int32_t text_x = r.x + 31;
            int32_t text_right = (row.removable && row.eject_rect.w > 0)
                                     ? (row.eject_rect.x - 4)
                                     : (r.x + r.w - 8);

            if (row.is_drive) {
                if (fc && fc->valid() && ctx.push_clip(gfx::Rect{text_x, r.y,
                                                                 ui::max(0, text_right - text_x),
                                                                 r.h})) {
                    ctx.draw_text(*fc, text_x, r.y + 5, row.label.c_str(), th.text_primary);
                    if (!row.subtitle.empty()) {
                        ctx.draw_text(*fc, text_x, r.y + 21, row.subtitle.c_str(),
                                      th.text_secondary);
                    }
                    ctx.pop_clip();
                }
                if (row.usage >= 0.0f) {
                    gfx::Rect bar{r.x + 10, r.y + r.h - 8, ui::max(0, r.w - 20), 4};
                    ctx.fill_rounded_rect(bar, 2, th.divider);
                    int32_t fill_w = static_cast<int32_t>(static_cast<float>(bar.w) * row.usage + 0.5f);
                    if (fill_w > 0) {
                        gfx::Color fill_col =
                            (row.usage > 0.90f)
                                ? th.danger
                                : ((row.usage > 0.75f) ? th.warning : th.accent);
                        ctx.fill_rounded_rect(gfx::Rect{bar.x, bar.y, ui::min(bar.w, fill_w), bar.h},
                                              2, fill_col);
                    }
                }
                if (row.removable && row.eject_rect.w > 0) {
                    if (hovered_eject_ == idx) {
                        ctx.fill_rounded_rect(row.eject_rect, 4, th.ctrl_pressed);
                    }
                    ui::icons().draw(ctx, "close", row.eject_rect.x + 5, row.eject_rect.y + 5, 10,
                                     th.text_secondary);
                }
            } else {
                int32_t badge_w = 0;
                if (row.badge_count > 0) {
                    char bbuf[32];
                    snprintf(bbuf, sizeof(bbuf), "%zu", row.badge_count);
                    gfx::TextMetrics bm = ui::fonts().measure_style(ui::TextStyle::Caption, bbuf);
                    badge_w = ui::max(20, bm.width + 10);
                    gfx::Rect pill{r.x + r.w - badge_w - 6, r.y + (r.h - 18) / 2, badge_w, 18};
                    ctx.fill_rounded_rect(pill, 9, th.accent_subtle);
                    if (fc && fc->valid()) {
                        ctx.draw_text(*fc, pill.x + (pill.w - bm.width) / 2,
                                      pill.y + (pill.h - lh_c) / 2, bbuf, th.accent);
                    }
                }
                if (fb && fb->valid() &&
                    ctx.push_clip(gfx::Rect{text_x, r.y,
                                            ui::max(0, r.x + r.w - text_x - badge_w - 10), r.h})) {
                    ctx.draw_text(*fb, text_x, r.y + (r.h - lh_b) / 2, row.label.c_str(),
                                  th.text_primary);
                    ctx.pop_clip();
                }
            }

            if (focused_ && focus_visible_ && idx == focused_idx_) {
                ui::draw_focus_indicator(ctx, r, th.radius_control);
            }
        }
        ctx.pop_clip();
    }
}

bool SidebarView::on_pointer(const ui::PointerEvent &ev) {
    if (ev.kind == ui::PointerEventKind::Leave) {
        if (hovered_idx_ != -1 || hovered_eject_ != -1) {
            hovered_idx_ = -1;
            hovered_eject_ = -1;
            invalidate();
        }
        return false;
    }

    if (ev.kind == ui::PointerEventKind::Motion) {
        int32_t nh = -1;
        int32_t ne = -1;
        for (size_t i = 0; i < rows_.size(); i++) {
            if (rows_[i].is_header) continue;
            if (pt_in_r(rows_[i].eject_rect, ev.x, ev.y)) {
                nh = ne = static_cast<int32_t>(i);
                break;
            }
            if (pt_in_r(rows_[i].rect, ev.x, ev.y)) {
                nh = static_cast<int32_t>(i);
                break;
            }
        }
        if (nh != hovered_idx_ || ne != hovered_eject_) {
            hovered_idx_ = nh;
            hovered_eject_ = ne;
            invalidate();
        }
        return true;
    }

    if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Left) {
        for (size_t i = 0; i < rows_.size(); i++) {
            if (rows_[i].is_header) continue;
            if (pt_in_r(rows_[i].eject_rect, ev.x, ev.y)) {
                if (on_eject_drive) {
                    on_eject_drive(rows_[i].path.c_str());
                }
                return true;
            }
            if (pt_in_r(rows_[i].rect, ev.x, ev.y)) {
                focused_idx_ = static_cast<int32_t>(i);
                if (on_select_location) {
                    on_select_location(rows_[i].path.c_str(), rows_[i].is_trash);
                }
                return true;
            }
        }
    }
    return false;
}

bool SidebarView::on_wheel(const ui::WheelEvent &ev) {
    if (ev.dy == 0) return false;
    int32_t max_s = ui::max(0, content_h_ - bounds_.h);
    int32_t next = ui::clamp(scroll_y_ + (ev.dy > 0 ? 28 : -28), 0, max_s);
    if (next != scroll_y_) {
        scroll_y_ = next;
        layout_rows();
        invalidate();
    }
    return true;
}

bool SidebarView::on_key(const ui::KeyEvent &ev) {
    if (ev.kind != ui::KeyEventKind::Down) return false;
    if (ev.keycode == KEY_DOWN) {
        focused_idx_ = next_selectable(focused_idx_, 1);
        invalidate();
        return true;
    }
    if (ev.keycode == KEY_UP) {
        focused_idx_ = next_selectable(focused_idx_, -1);
        invalidate();
        return true;
    }
    if (ev.keycode == KEY_ENTER || ev.keycode == KEY_KPENTER || ev.keycode == KEY_SPACE) {
        if (focused_idx_ >= 0 && static_cast<size_t>(focused_idx_) < rows_.size() &&
            !rows_[static_cast<size_t>(focused_idx_)].is_header) {
            const NavRow &r = rows_[static_cast<size_t>(focused_idx_)];
            if (on_select_location) {
                on_select_location(r.path.c_str(), r.is_trash);
            }
            return true;
        }
    }
    return false;
}

void SidebarView::on_hover_changed(bool hovered) {
    if (!hovered && (hovered_idx_ != -1 || hovered_eject_ != -1)) {
        hovered_idx_ = -1;
        hovered_eject_ = -1;
        invalidate();
    }
}

} // namespace explorer
