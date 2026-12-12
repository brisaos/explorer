#ifndef BRISA_EXPLORER_FKEY_BAR_HPP
#define BRISA_EXPLORER_FKEY_BAR_HPP

#include "base.hpp"
#include "widgets.hpp"

#include <stdint.h>

namespace explorer {

/* Commands of the Total Commander-style function key bar, in display order. */
enum class FnCommand : uint8_t {
    View = 0,      /* F3 */
    Edit = 1,      /* F4 */
    Copy = 2,      /* F5 */
    Move = 3,      /* F6 */
    NewFolder = 4, /* F7 */
    Delete = 5,    /* F8 */
    Exit = 6,      /* Alt+F4 */
};

/* Bottom bar of clickable keycap buttons mirroring the function key shortcuts. */
class FunctionKeyBar : public ui::Widget {
  public:
    static constexpr int32_t HEIGHT = 34;
    static constexpr int32_t COUNT = 7;

    FunctionKeyBar();

    void set_enabled(FnCommand cmd, bool enabled);
    bool is_enabled(FnCommand cmd) const;

    static const char *key_label(FnCommand cmd);
    static const char *command_label(FnCommand cmd);

    ui::Size measure(ui::Size available) override;
    void paint(ui::PaintContext &ctx) override;
    bool on_pointer(const ui::PointerEvent &ev) override;

    ui::Callback<void(FnCommand cmd)> on_command;

  private:
    gfx::Rect slot_rect(int32_t i) const;
    int32_t slot_at(int32_t x, int32_t y) const;

    uint8_t disabled_mask_;
    int32_t hovered_;
};

} // namespace explorer

#endif
