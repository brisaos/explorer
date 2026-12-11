#ifndef BRISA_EXPLORER_FILE_OPS_HPP
#define BRISA_EXPLORER_FILE_OPS_HPP

#include "base.hpp"
#include "loop.hpp"
#include "trash.hpp"
#include "widgets.hpp"

#include <stddef.h>
#include <stdint.h>

namespace explorer {

enum class OpKind : uint8_t {
    None = 0,
    Copy = 1,
    Move = 2,
    Delete = 3,
    Trash = 4,
};

struct OpProgress {
    OpKind kind = OpKind::None;
    ui::String current_item;
    size_t items_done = 0;
    size_t items_total = 0;
    uint64_t bytes_done = 0;
    uint64_t bytes_total = 0;
    bool active = false;
    bool cancelled = false;
    bool failed = false;
    ui::String error;

    float fraction() const {
        if (bytes_total > 0) {
            float f = static_cast<float>(bytes_done) / static_cast<float>(bytes_total);
            return ui::clamp(f, 0.0f, 1.0f);
        }
        if (items_total > 0) {
            float f = static_cast<float>(items_done) / static_cast<float>(items_total);
            return ui::clamp(f, 0.0f, 1.0f);
        }
        return active ? 0.0f : 1.0f;
    }
};

/* Immediate filesystem helpers with validation and real error reporting. */
bool create_folder(const char *parent_dir, const char *name, ui::String *out_path = nullptr,
                   ui::String *out_err = nullptr);
bool rename_entry(const char *src_path, const char *new_name, ui::String *out_path = nullptr,
                  ui::String *out_err = nullptr);
bool is_subpath_of(const char *candidate, const char *dir);
ui::String unique_dest_path(const char *dst_dir, const char *base_name);

/* Non-blocking chunked copy/move/delete/trash runner driven by ui::EventLoop. */
class FileOpQueue {
  public:
    static constexpr size_t DEFAULT_CHUNK_BYTES = 65536;

    FileOpQueue();
    ~FileOpQueue();

    FileOpQueue(const FileOpQueue &) = delete;
    FileOpQueue &operator=(const FileOpQueue &) = delete;

    void set_chunk_bytes(size_t bytes) { chunk_bytes_ = bytes > 0 ? bytes : DEFAULT_CHUNK_BYTES; }
    void set_force_chunked_move(bool force) { force_chunked_move_ = force; }

    bool start(OpKind kind, const ui::Vec<ui::String> &sources, const char *dst_dir,
               const TrashManager *trash = nullptr, ui::EventLoop *loop = nullptr);

    void cancel();

    /* Executes one chunk or step. Returns true if more work remains. */
    bool step_chunk();

    bool active() const { return progress_.active; }
    const OpProgress &progress() const { return progress_; }

    ui::Callback<void(const OpProgress &)> on_progress;
    ui::Callback<void(const OpProgress &)> on_finished;

  private:
    enum class StepKind : uint8_t {
        Mkdir = 0,
        CopyFile = 1,
        CopySymlink = 2,
        FastRename = 3,
        RemoveFile = 4,
        RemoveDir = 5,
        TrashOne = 6,
    };

    struct Step {
        StepKind kind = StepKind::CopyFile;
        ui::String src;
        ui::String dst;
        uint32_t mode = 0644;
        uint64_t size = 0;
    };

    bool plan_copy_or_move(const ui::Vec<ui::String> &sources, const char *dst_dir, bool is_move);
    bool plan_recursive_copy(const char *src, const char *dst, bool remove_src_after,
                             ui::Vec<Step> *cleanup_steps);
    bool plan_recursive_delete(const char *path);

    void close_active_fds(bool unlink_partial);
    void schedule_next();
    void finish(bool cancelled, const char *err_msg);

    ui::EventLoop *loop_;
    const TrashManager *trash_;
    size_t chunk_bytes_;
    bool force_chunked_move_;
    uint64_t generation_;

    ui::Vec<Step> steps_;
    size_t step_idx_;
    int in_fd_;
    int out_fd_;
    ui::String active_dst_;
    OpProgress progress_;
};

/* Fluent modal progress dialog tracking a FileOpQueue (ProgressBar + item/byte stats + Cancel). */
class OpProgressDialog : public ui::Widget {
  public:
    OpProgressDialog();
    ~OpProgressDialog() override;

    void show(ui::WidgetHost *host);
    void hide();
    bool is_open() const { return open_; }

    void update(const OpProgress &p);

    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    ui::Widget *hit_test(int32_t x, int32_t y) override;
    bool on_pointer(const ui::PointerEvent &ev) override;
    bool on_key(const ui::KeyEvent &ev) override;

    ui::Callback<void()> on_cancel;

  private:
    ui::WidgetHost *open_host_;
    bool open_;
    gfx::Rect card_rect_;
    ui::String title_;
    ui::String item_text_;
    ui::String detail_text_;
    ui::ProgressBar *bar_;
    ui::Button *cancel_btn_;
};

} // namespace explorer

#endif
