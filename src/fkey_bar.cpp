#include "fkey_bar.hpp"

#include "font_manager.hpp"
#include "nav_chrome.hpp"
#include "theme.hpp"

namespace explorer {

FunctionKeyBar::FunctionKeyBar() : disabled_mask_(0), hovered_(-1) {
    set_fixed_height(HEIGHT);
}

void FunctionKeyBar::set_enabled(FnCommand cmd, bool enabled) {
    uint8_t bit = static_cast<uint8_t>(1u << static_cast<uint8_t>(cmd));
    uint8_t next = enabled ? static_cast<uint8_t>(disabled_mask_ & ~bit)
                           : static_cast<uint8_t>(disabled_mask_ | bit);
    if (next != disabled_mask_) {
        disabled_mask_ = next;
        invalidate();
    }
}

bool FunctionKeyBar::is_enabled(FnCommand cmd) const {
    return (disabled_mask_ & (1u << static_cast<uint8_t>(cmd))) == 0;
}

const char *FunctionKeyBar::key_label(FnCommand cmd) {
    switch (cmd) {
    case FnCommand::View:
        return "F3";
    case FnCommand::Edit:
        return "F4";
    case FnCommand::Copy:
        return "F5";
    case FnCommand::Move:
        return "F6";
    case FnCommand::NewFolder:
        return "F7";
    case FnCommand::Delete:
        return "F8";
    default:
        return "Alt+F4";
    }
}

const char *FunctionKeyBar::command_label(FnCommand cmd) {
    switch (cmd) {
    case FnCommand::View:
        return loc_str("View", "Ver");
    case FnCommand::Edit:
        return loc_str("Edit", "Editar");
    case FnCommand::Copy:
        return loc_str("Copy", "Copiar");
    case FnCommand::Move:
        return loc_str("Move", "Mover");
    case FnCommand::NewFolder:
        return loc_str("New Folder", "Carpeta");
    case FnCommand::Delete:
        return loc_str("Delete", "Eliminar");
    default:
        return loc_str("Exit", "Salir");
    }
}

ui::Size FunctionKeyBar::measure(ui::Size available) {
    measured_size_ = apply_constraints(ui::Size{available.w, HEIGHT});
    return measured_size_;
}

gfx::Rect FunctionKeyBar::slot_rect(int32_t i) const {
    const int32_t pad = 8;
    const int32_t gap = 4;
    int32_t inner_w = ui::max(0, bounds_.w - 2 * pad - gap * (COUNT - 1));
    int32_t x0 = bounds_.x + pad + (inner_w * i) / COUNT + gap * i;
    int32_t x1 = bounds_.x + pad + (inner_w * (i + 1)) / COUNT + gap * i;
    return gfx::Rect{x0, bounds_.y + 4, ui::max(0, x1 - x0), ui::max(0, bounds_.h - 8)};
}

int32_t FunctionKeyBar::slot_at(int32_t x, int32_t y) const {
    for (int32_t i = 0; i < COUNT; i++) {
        gfx::Rect r = slot_rect(i);
        if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) return i;
    }
    return -1;
}

void FunctionKeyBar::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    ctx.fill_rect(bounds_, th.card_bg_secondary);
    ctx.fill_rect(gfx::Rect{bounds_.x, bounds_.y, bounds_.w, 1}, th.divider);

    const gfx::Font *fc = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
    if (!fc || !fc->valid()) return;
    int32_t lh = ui::phys_to_logical(fc->line_height(), ctx.scale_120());

    for (int32_t i = 0; i < COUNT; i++) {
        FnCommand cmd = static_cast<FnCommand>(i);
        gfx::Rect r = slot_rect(i);
        if (r.w <= 0) continue;
        bool enabled = is_enabled(cmd);
        if (enabled && i == hovered_) {
            ctx.fill_rounded_rect(r, th.radius_control, th.ctrl_hover);
        }

        /* Keycap pill followed by the command label, centered in the slot. */
        const char *key = key_label(cmd);
        const char *lbl = command_label(cmd);
        gfx::TextMetrics km = ui::fonts().measure_style(ui::TextStyle::Caption, key);
        gfx::TextMetrics lm = ui::fonts().measure_style(ui::TextStyle::Caption, lbl);
        int32_t cap_w = km.width + 12;
        int32_t total = cap_w + 6 + lm.width;
        int32_t x = r.x + ui::max(4, (r.w - total) / 2);
        int32_t ty = r.y + (r.h - lh) / 2;

        if (!ctx.push_clip(r)) continue;
        gfx::Rect cap{x, r.y + 3, cap_w, ui::max(0, r.h - 6)};
        ctx.fill_rounded_rect(cap, th.radius_control, enabled ? th.accent_subtle : th.ctrl_disabled);
        ctx.stroke_rounded_rect(cap, th.radius_control, 1,
                                enabled ? th.accent : th.ctrl_border);
        ctx.draw_text(*fc, cap.x + 6, ty, key, enabled ? th.accent : th.text_disabled);
        ctx.draw_text(*fc, cap.x + cap_w + 6, ty, lbl,
                      enabled ? th.text_primary : th.text_disabled);
        ctx.pop_clip();
    }
}

bool FunctionKeyBar::on_pointer(const ui::PointerEvent &ev) {
    if (ev.kind == ui::PointerEventKind::Leave) {
        if (hovered_ != -1) {
            hovered_ = -1;
            invalidate();
        }
        return false;
    }
    if (ev.kind == ui::PointerEventKind::Motion) {
        int32_t h = slot_at(ev.x, ev.y);
        if (h != hovered_) {
            hovered_ = h;
            invalidate();
        }
        return true;
    }
    if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Left) {
        int32_t i = slot_at(ev.x, ev.y);
        if (i >= 0 && is_enabled(static_cast<FnCommand>(i)) && on_command) {
            on_command(static_cast<FnCommand>(i));
        }
        return true;
    }
    return false;
}

} // namespace explorer
