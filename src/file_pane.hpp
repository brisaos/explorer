#ifndef BRISA_EXPLORER_FILE_PANE_HPP
#define BRISA_EXPLORER_FILE_PANE_HPP

#include "base.hpp"
#include "fs_model.hpp"
#include "layout.hpp"
#include "search.hpp"
#include "trash.hpp"
#include "widgets.hpp"

#include <stddef.h>
#include <stdint.h>

namespace explorer {

enum class ViewMode : uint8_t {
    Details = 0,
    Icons = 1,
};

enum class PaneMode : uint8_t {
    Directory = 0,
    Search = 1,
    Trash = 2,
};

/* Fluent command toolbar for file actions, dual-pane copy/move, and view switches. */
class ActionToolbar : public ui::Row {
  public:
    static constexpr int32_t HEIGHT = 36;

    ActionToolbar();

    void sync_state(bool is_trash, bool has_selection, bool can_paste, bool dual_pane,
                    ViewMode view, bool show_hidden, size_t trash_items);
    void refresh_labels();

    void paint(ui::PaintContext &ctx) override;

    ui::Callback<void()> on_new_folder;
    ui::Callback<void()> on_copy;
    ui::Callback<void()> on_cut;
    ui::Callback<void()> on_paste;
    ui::Callback<void()> on_rename;
    ui::Callback<void()> on_trash;
    ui::Callback<void()> on_restore;
    ui::Callback<void()> on_delete_perm;
    ui::Callback<void()> on_empty_trash;
    ui::Callback<void()> on_copy_other;
    ui::Callback<void()> on_move_other;
    ui::Callback<void()> on_toggle_view;
    ui::Callback<void()> on_toggle_hidden;

  private:
    ui::Button *btn_new_folder_;
    ui::Button *btn_copy_;
    ui::Button *btn_cut_;
    ui::Button *btn_paste_;
    ui::Button *btn_rename_;
    ui::Button *btn_trash_;

    ui::Button *btn_restore_;
    ui::Button *btn_delete_perm_;
    ui::Button *btn_empty_trash_;

    ui::Button *btn_copy_other_;
    ui::Button *btn_move_other_;

    ui::Button *btn_view_;
    ui::Button *btn_hidden_;

    ViewMode view_mode_;
    bool show_hidden_;
};

/* Virtualized file browser pane supporting Details/Icons views, multi-selection,
 * instant filtering, non-blocking recursive search, and Trash view.
 */
class FilePane : public ui::Widget {
  public:
    static constexpr int32_t DUAL_BAR_HEIGHT = 28;
    static constexpr int32_t FOOTER_HEIGHT = 24;
    static constexpr int32_t HEADER_HEIGHT = 28;
    static constexpr int32_t ROW_HEIGHT = 30;
    static constexpr int32_t TILE_W = 104;
    static constexpr int32_t TILE_H = 92;
    static constexpr int32_t TILE_GAP = 8;
    static constexpr int32_t TILE_PAD = 10;
    static constexpr int32_t SCROLLBAR_W = 12;

    FilePane();
    ~FilePane() override;

    /* Navigation and reload. */
    bool navigate(const char *path, bool push_history = true);
    bool navigate_trash(const TrashManager &trash, bool push_history = true);
    bool refresh(const TrashManager *trash = nullptr);
    bool go_back(const TrashManager *trash = nullptr);
    bool go_forward(const TrashManager *trash = nullptr);
    bool go_up();

    bool can_back() const { return !back_stack_.empty(); }
    bool can_forward() const { return !forward_stack_.empty(); }
    bool can_up() const;

    /* Search & filter. */
    void set_filter_query(const char *query);
    bool start_recursive_search(const char *query, ui::EventLoop *loop);
    void stop_search();

    const ui::String &filter_query() const { return filter_query_; }
    bool is_search_mode() const { return mode_ == PaneMode::Search; }
    bool is_search_running() const { return search_.running(); }
    size_t search_scanned() const { return search_.scanned_count(); }
    bool search_truncated() const { return search_.truncated(); }
    bool is_trash_view() const { return mode_ == PaneMode::Trash; }
    PaneMode mode() const { return mode_; }

    /* View & sort state. */
    void set_view_mode(ViewMode mode);
    ViewMode view_mode() const { return view_mode_; }

    void set_sort(SortField field, SortOrder order);
    void toggle_sort(SortField field);
    SortField sort_field() const { return sort_field_; }
    SortOrder sort_order() const { return sort_order_; }

    void set_show_hidden(bool show, const TrashManager *trash = nullptr);
    bool show_hidden() const { return show_hidden_; }

    void set_active_pane(bool active, bool dual_pane_mode);
    bool active_pane() const { return active_pane_; }
    bool dual_pane_mode() const { return dual_pane_mode_; }

    /* Selection helpers (Total Commander model): the cursor and the marks are independent.
     * Marked items are the operation targets; with no marks, the item under the cursor is.
     * selected_* below always return these effective targets.
     */
    void clear_selection();
    void select_all();
    void select_single(int32_t idx);
    void toggle_mark(int32_t idx);
    void invert_marks();
    bool is_selected(size_t idx) const;
    size_t marked_count() const;
    size_t selected_count() const;
    uint64_t selected_bytes() const;
    void selected_paths(ui::Vec<ui::String> *out) const;
    void selected_trash_ids(ui::Vec<ui::String> *out) const;
    ui::String first_selected_path() const;
    ui::String first_selected_name() const;
    bool first_selected_is_dir() const;
    int32_t cursor_index() const { return cursor_idx_; }
    /* Path of the row under the cursor (the parent folder for ".."); false if none. */
    bool cursor_entry(ui::String *path, bool *is_dir) const;
    void activate_cursor();
    /* Prefix typed for Total Commander quick search (letters jump to matching names). */
    const ui::String &quick_search() const { return quick_buf_; }

    /* Content queries. visible_count() counts rows, including the ".." row;
     * item_count() counts real entries only. */
    size_t visible_count() const;
    size_t item_count() const;
    bool row_is_parent(size_t idx) const;
    size_t total_count() const;
    const ui::String &current_path() const { return current_path_; }
    const ui::String &error_text() const { return error_text_; }
    ui::String tab_label() const;
    /* Total Commander-style summary shown in the pane footer. */
    ui::String footer_text() const;

    /* Widget overrides. */
    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    ui::Widget *hit_test(int32_t x, int32_t y) override;
    bool on_pointer(const ui::PointerEvent &ev) override;
    bool on_wheel(const ui::WheelEvent &ev) override;
    bool on_key(const ui::KeyEvent &ev) override;
    void on_hover_changed(bool hovered) override;

    ui::Callback<void()> on_activate_pane;
    ui::Callback<void()> on_state_changed;
    ui::Callback<void(const char *path, bool is_dir)> on_open_file;
    ui::Callback<void(int32_t x, int32_t y)> on_context_menu;
    ui::Callback<void(bool permanent)> on_request_delete;
    ui::Callback<void()> on_request_rename;

  private:
    struct HistoryLoc {
        ui::String path;
        bool is_trash = false;
    };

    struct ColumnLayout {
        gfx::Rect name_r;
        gfx::Rect date_r;
        gfx::Rect type_r;
        gfx::Rect size_r;
        bool show_date = true;
    };

    bool load_directory();
    void sort_with_parent_row();
    void rebuild_visible();
    void resize_selection(size_t count);
    bool is_target(size_t idx, bool any_marked) const;
    void move_cursor(int32_t target, bool extend_marks);
    void push_current_history();
    void activate_index(int32_t idx);
    bool quick_search_key(const ui::KeyEvent &ev);
    const char *row_name(size_t idx) const;

    gfx::Rect dual_bar_rect() const;
    gfx::Rect footer_rect() const;
    int32_t list_top() const;
    int32_t list_bottom() const;
    void refresh_disk_space();
    gfx::Rect header_rect() const;
    gfx::Rect viewport_rect() const;
    ColumnLayout compute_columns(int32_t x, int32_t y, int32_t w, int32_t h) const;
    int32_t grid_columns(int32_t viewport_w) const;
    int32_t content_height(int32_t viewport_w) const;
    void sync_scrollbar();
    void ensure_index_visible(int32_t idx);
    int32_t item_at_point(int32_t x, int32_t y) const;
    int32_t header_col_at_point(int32_t x, int32_t y) const;

    const char *icon_for_entry(bool is_dir, const char *ext, uint32_t mode) const;
    void paint_details(ui::PaintContext &ctx, gfx::Rect vp);
    void paint_icons(ui::PaintContext &ctx, gfx::Rect vp);

    PaneMode mode_;
    ViewMode view_mode_;
    SortField sort_field_;
    SortOrder sort_order_;
    bool show_hidden_;
    bool active_pane_;
    bool dual_pane_mode_;

    ui::String current_path_;
    ui::String filter_query_;
    ui::String error_text_;

    bool disk_valid_;
    uint64_t disk_free_;
    uint64_t disk_total_;

    ui::Vec<FileEntry> all_entries_;
    ui::Vec<size_t> visible_indices_;

    ui::Vec<TrashItem> trash_items_;
    ui::Vec<size_t> trash_visible_;

    RecursiveSearch search_;

    ui::Vec<HistoryLoc> back_stack_;
    ui::Vec<HistoryLoc> forward_stack_;

    ui::Vec<uint8_t> selected_;
    int32_t cursor_idx_;
    int32_t anchor_idx_;
    int32_t hovered_idx_;
    int32_t hovered_col_;
    int32_t scroll_y_;

    ui::ScrollBar *vscroll_;

    ui::String quick_buf_;
    uint32_t quick_time_;
};

} // namespace explorer

#endif
