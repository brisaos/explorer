#ifndef BRISA_EXPLORER_SIDEBAR_HPP
#define BRISA_EXPLORER_SIDEBAR_HPP

#include "base.hpp"
#include "drives.hpp"
#include "widget.hpp"

#include <stdint.h>

namespace explorer {

/* Windows 11 Fluent navigation rail: Quick Access (Home, Root, Tmp, Trash) + Drives & Eject. */
class SidebarView : public ui::Widget {
  public:
    static constexpr int32_t WIDTH = 188;

    SidebarView();

    void set_active_path(const char *path, bool is_trash = false);
    void set_trash_count(size_t count);
    void set_drives(const ui::Vec<DriveInfo> &drives);
    void rebuild_items();

    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    bool on_pointer(const ui::PointerEvent &ev) override;
    bool on_wheel(const ui::WheelEvent &ev) override;
    bool on_key(const ui::KeyEvent &ev) override;
    void on_hover_changed(bool hovered) override;

    ui::Callback<void(const char *path, bool is_trash)> on_select_location;
    ui::Callback<void(const char *mount_point)> on_eject_drive;

  private:
    struct NavRow {
        bool is_header = false;
        bool is_trash = false;
        bool is_drive = false;
        bool removable = false;
        ui::String label;
        ui::String subtitle;
        ui::String path;
        ui::String icon;
        float usage = -1.0f; /* 0..1 for drives, < 0 otherwise */
        size_t badge_count = 0;
        gfx::Rect rect{};
        gfx::Rect eject_rect{};
    };

    void layout_rows();
    void clamp_scroll();
    bool is_row_active(const NavRow &r) const;
    int32_t next_selectable(int32_t from, int32_t delta) const;

    ui::String active_path_;
    bool active_is_trash_;
    size_t trash_count_;
    ui::Vec<DriveInfo> drives_;
    ui::Vec<NavRow> rows_;
    int32_t hovered_idx_;
    int32_t hovered_eject_;
    int32_t focused_idx_;
    int32_t scroll_y_;
    int32_t content_h_;
};

} // namespace explorer

#endif
