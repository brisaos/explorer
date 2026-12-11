#ifndef BRISA_EXPLORER_STATUS_BAR_HPP
#define BRISA_EXPLORER_STATUS_BAR_HPP

#include "base.hpp"
#include "widgets.hpp"

#include <stddef.h>
#include <stdint.h>

namespace explorer {

/* Bottom status strip: item count, selection count/size, search progress, notices, disk space. */
class StatusBar : public ui::Widget {
  public:
    static constexpr int32_t HEIGHT = 28;

    StatusBar();

    void set_counts(size_t visible, size_t selected, uint64_t selected_bytes);
    void set_search_status(bool active, bool running, size_t matches, size_t scanned,
                           bool truncated);
    void set_disk_space(bool valid, uint64_t free_bytes, uint64_t total_bytes);
    void set_mode_hint(bool dual_pane, bool icons_view);
    void set_notice(const char *text, bool is_error = false);
    void clear_notice();

    ui::String left_text() const;
    ui::String right_text() const;

    ui::Size measure(ui::Size available) override;
    void paint(ui::PaintContext &ctx) override;

  private:
    size_t visible_count_;
    size_t selected_count_;
    uint64_t selected_bytes_;

    bool search_active_;
    bool search_running_;
    size_t search_matches_;
    size_t search_scanned_;
    bool search_truncated_;

    bool disk_valid_;
    uint64_t disk_free_;
    uint64_t disk_total_;

    bool dual_pane_;
    bool icons_view_;

    ui::String notice_;
    bool notice_error_;
};

/* Fluent Acrylic modal single-line text input dialog (New Folder, Rename). */
class NamePromptDialog : public ui::Widget {
  public:
    NamePromptDialog();
    ~NamePromptDialog() override;

    void show(ui::WidgetHost *host, const char *title, const char *initial_text,
              const char *ok_label = nullptr);
    void close(bool accepted);
    bool is_open() const { return open_; }
    const ui::String &text() const { return input_->text(); }

    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    ui::Widget *hit_test(int32_t x, int32_t y) override;
    bool on_pointer(const ui::PointerEvent &ev) override;
    bool on_key(const ui::KeyEvent &ev) override;

    ui::Callback<void(const ui::String &value)> on_submit;
    ui::Callback<void()> on_cancel;

  private:
    ui::WidgetHost *open_host_;
    bool open_;
    gfx::Rect card_rect_;
    ui::String title_;
    ui::TextBox *input_;
    ui::Button *ok_btn_;
    ui::Button *cancel_btn_;
};

} // namespace explorer

#endif
