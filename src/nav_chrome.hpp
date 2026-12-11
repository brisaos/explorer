#ifndef BRISA_EXPLORER_NAV_CHROME_HPP
#define BRISA_EXPLORER_NAV_CHROME_HPP

#include "base.hpp"
#include "fs_model.hpp"
#include "layout.hpp"
#include "widgets.hpp"

#include <stdint.h>

namespace explorer {

/* Lightweight bilingual (en/es) helper backed by ui::i18n() with standalone fallback. */
void set_explorer_locale(const char *lang);
const char *explorer_locale();
bool is_spanish_locale();
const char *loc_str(const char *en, const char *es);

/* Mica window root container. */
class MicaRoot : public ui::Column {
  public:
    MicaRoot();
    void paint(ui::PaintContext &ctx) override;
};

struct TabBadge {
    ui::String title;
    ui::String icon;
};

/* Windows 11 Explorer-inspired top Fluent tab strip with right-side quick toggles. */
class ExplorerTabBar : public ui::Widget {
  public:
    static constexpr int32_t HEIGHT = 38;

    ExplorerTabBar();

    void sync_tabs(const ui::Vec<TabBadge> &tabs, int32_t active_idx);
    void set_dual_pane(bool dual);
    void set_show_hidden(bool show_hidden);

    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    bool on_pointer(const ui::PointerEvent &ev) override;

    ui::Callback<void(int32_t idx)> on_select_tab;
    ui::Callback<void(int32_t idx)> on_close_tab;
    ui::Callback<void()> on_new_tab;
    ui::Callback<void()> on_toggle_dual;
    ui::Callback<void()> on_toggle_theme;

  private:
    struct TabVisual {
        ui::String title;
        ui::String icon;
        gfx::Rect rect;
        gfx::Rect close_rect;
    };

    void layout_rects();

    ui::Vec<TabVisual> tabs_;
    int32_t active_idx_;
    bool dual_pane_;
    bool show_hidden_;

    gfx::Rect add_rect_;
    gfx::Rect dual_rect_;
    gfx::Rect theme_rect_;

    int32_t hovered_tab_;
    int32_t hovered_close_;
    bool hovered_add_;
    bool hovered_dual_;
    bool hovered_theme_;
};

/* Clickable breadcrumb bar that switches to an inline path TextBox on click or Ctrl+L. */
class BreadcrumbBar : public ui::Widget {
  public:
    static constexpr int32_t HEIGHT = 32;

    BreadcrumbBar();

    void set_path(const char *path, bool is_trash = false);
    const ui::String &path() const { return path_; }
    bool is_editing() const { return editing_; }

    void begin_edit();
    void end_edit();

    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    ui::Widget *hit_test(int32_t x, int32_t y) override;
    bool on_pointer(const ui::PointerEvent &ev) override;
    bool on_key(const ui::KeyEvent &ev) override;

    ui::Callback<void(const char *path)> on_navigate;

  private:
    struct CrumbRect {
        BreadcrumbPart part;
        gfx::Rect rect;
    };

    void rebuild_crumbs();
    void layout_crumbs();

    ui::String path_;
    bool is_trash_;
    bool editing_;
    ui::Vec<CrumbRect> crumbs_;
    int32_t hovered_crumb_;
    ui::TextBox *path_box_;
};

/* Navigation toolbar row: Back, Forward, Up, Refresh + BreadcrumbBar + Search box. */
class NavSearchBar : public ui::Row {
  public:
    static constexpr int32_t HEIGHT = 42;

    NavSearchBar();

    void set_nav_enabled(bool can_back, bool can_forward, bool can_up);
    void set_path(const char *path, bool is_trash = false);
    void focus_path_edit();
    void focus_search();
    void clear_search(bool notify = false);
    void set_recursive_mode(bool recursive);
    bool recursive_mode() const { return recursive_; }
    const ui::String &search_text() const { return search_box_->text(); }
    BreadcrumbBar *breadcrumbs() { return crumbs_; }
    ui::TextBox *search_box() { return search_box_; }

    void refresh_labels();

    ui::Callback<void()> on_back;
    ui::Callback<void()> on_forward;
    ui::Callback<void()> on_up;
    ui::Callback<void()> on_refresh;
    ui::Callback<void(const char *path)> on_navigate;
    ui::Callback<void(const char *query, bool recursive)> on_search_changed;
    ui::Callback<void(const char *query)> on_search_submit;
    ui::Callback<void()> on_search_escape;

  private:
    ui::Button *btn_back_;
    ui::Button *btn_fwd_;
    ui::Button *btn_up_;
    ui::Button *btn_refresh_;
    BreadcrumbBar *crumbs_;
    ui::TextBox *search_box_;
    ui::Button *btn_deep_;
    bool recursive_;
    bool suppress_search_cb_;
};

} // namespace explorer

#endif
