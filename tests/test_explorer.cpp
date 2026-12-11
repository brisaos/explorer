#include "assoc.hpp"
#include "drives.hpp"
#include "file_ops.hpp"
#include "fs_model.hpp"
#include "search.hpp"
#include "trash.hpp"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool write_bytes(const char *path, size_t n) {
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) return false;
    char buf[256];
    memset(buf, 'x', sizeof(buf));
    size_t left = n;
    while (left > 0) {
        size_t chunk = left < sizeof(buf) ? left : sizeof(buf);
        if (write(fd, buf, chunk) != static_cast<ssize_t>(chunk)) {
            close(fd);
            return false;
        }
        left -= chunk;
    }
    close(fd);
    return true;
}

void test_paths_and_formatting() {
    assert(explorer::normalize_path("") == "/");
    assert(explorer::normalize_path("/home//brisa/../docs/") == "/home/docs");
    assert(explorer::normalize_path("/../..") == "/");

    assert(explorer::join_path("/", "home") == "/home");
    assert(explorer::join_path("/home/", "a.txt") == "/home/a.txt");

    assert(explorer::parent_path("/home/brisa") == "/home");
    assert(explorer::parent_path("/home") == "/");
    assert(explorer::parent_path("/") == "/");

    ui::Vec<explorer::BreadcrumbPart> bc;
    explorer::split_breadcrumbs("/home/brisa/docs", &bc);
    assert(bc.size() == 4);
    assert(bc[0].label == "/" && bc[0].path == "/");
    assert(bc[1].label == "home" && bc[1].path == "/home");
    assert(bc[2].label == "brisa" && bc[2].path == "/home/brisa");
    assert(bc[3].label == "docs" && bc[3].path == "/home/brisa/docs");

    assert(explorer::format_size(123, true) == "--");
    assert(explorer::format_size(512, false) == "512 B");
    assert(explorer::format_size(2048, false) == "2.0 KiB");
}

void test_read_and_sort_directory() {
    char tmp_dir[] = "/tmp/brisa-exp-XXXXXX";
    assert(mkdtemp(tmp_dir) != nullptr);

    ui::String docs = explorer::join_path(tmp_dir, "docs");
    ui::String f_b = explorer::join_path(tmp_dir, "b.txt");
    ui::String f_a = explorer::join_path(tmp_dir, "a.bin");
    ui::String f_hid = explorer::join_path(tmp_dir, ".secret");

    assert(mkdir(docs.c_str(), 0755) == 0);
    assert(write_bytes(f_b.c_str(), 10));
    assert(write_bytes(f_a.c_str(), 2048));
    assert(write_bytes(f_hid.c_str(), 4));

    ui::Vec<explorer::FileEntry> entries;
    assert(explorer::read_directory(tmp_dir, false, &entries));
    assert(entries.size() == 3);

    explorer::sort_entries(entries, explorer::SortField::Name, explorer::SortOrder::Ascending);
    assert(entries[0].is_dir && entries[0].name == "docs");
    assert(!entries[1].is_dir && entries[1].name == "a.bin" && entries[1].ext == "bin");
    assert(!entries[2].is_dir && entries[2].name == "b.txt" && entries[2].ext == "txt");

    /* Directories stay first even when sorting Size Descending. */
    explorer::sort_entries(entries, explorer::SortField::Size, explorer::SortOrder::Descending);
    assert(entries[0].name == "docs");
    assert(entries[1].name == "a.bin" && entries[1].size == 2048);
    assert(entries[2].name == "b.txt" && entries[2].size == 10);

    /* Hidden files appear when show_hidden == true. */
    assert(explorer::read_directory(tmp_dir, true, &entries));
    assert(entries.size() == 4);

    /* Non-existent directory sets error string and returns false. */
    ui::String err;
    assert(!explorer::read_directory("/tmp/definitely_missing_brisa_dir", false, &entries, &err));
    assert(!err.empty());

    unlink(f_hid.c_str());
    unlink(f_a.c_str());
    unlink(f_b.c_str());
    rmdir(docs.c_str());
    rmdir(tmp_dir);
}

void test_trash_manager() {
    assert(explorer::trash_percent_encode("/home/my file%1.txt") == "/home/my%20file%251.txt");
    assert(explorer::trash_percent_decode("/home/my%20file%251.txt") == "/home/my file%1.txt");

    char work_dir[] = "/tmp/brisa-trash-work-XXXXXX";
    assert(mkdtemp(work_dir) != nullptr);
    ui::String trash_root = explorer::join_path(work_dir, ".Trash");
    explorer::TrashManager tm(trash_root.c_str());

    /* Refuse trashing "/" or Trash itself. */
    ui::String err;
    assert(!tm.move_to_trash("/", nullptr, &err));
    assert(!err.empty());

    /* Trash a file with spaces in name and a directory containing a nested file. */
    ui::String f1 = explorer::join_path(work_dir, "hello world.txt");
    ui::String d1 = explorer::join_path(work_dir, "folder_a");
    ui::String nested = explorer::join_path(d1.c_str(), "inside.dat");
    assert(write_bytes(f1.c_str(), 42));
    assert(mkdir(d1.c_str(), 0755) == 0);
    assert(write_bytes(nested.c_str(), 128));

    ui::String id1, id2;
    assert(tm.move_to_trash(f1.c_str(), &id1, &err));
    assert(id1 == "hello world.txt");
    assert(access(f1.c_str(), F_OK) != 0);

    assert(tm.move_to_trash(d1.c_str(), &id2, &err));
    assert(id2 == "folder_a");
    assert(access(d1.c_str(), F_OK) != 0);

    /* Name collision when trashing another file with the same name -> suffix .2. */
    assert(write_bytes(f1.c_str(), 7));
    ui::String id3;
    assert(tm.move_to_trash(f1.c_str(), &id3, &err));
    assert(id3 == "hello world.txt.2");

    ui::Vec<explorer::TrashItem> items;
    assert(tm.list_items(&items));
    assert(items.size() == 3);
    bool saw_dir = false;
    bool saw_orig_spaces = false;
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].trash_id == "folder_a") {
            saw_dir = items[i].is_dir && items[i].original_path == d1;
        }
        if (items[i].trash_id == "hello world.txt") {
            saw_orig_spaces = (items[i].original_path == f1 && items[i].size == 42 &&
                               !items[i].deletion_date.empty());
        }
    }
    assert(saw_dir && saw_orig_spaces);

    /* Restore file and directory back to original paths. */
    ui::String restored1, restored2;
    assert(tm.restore_item(id1.c_str(), &restored1, &err));
    assert(restored1 == f1);
    struct stat st{};
    assert(stat(f1.c_str(), &st) == 0 && st.st_size == 42);

    /* Restoring colliding second file produces non-clobbering .restored path. */
    ui::String restored3;
    assert(tm.restore_item(id3.c_str(), &restored3, &err));
    assert(restored3 != f1 && access(restored3.c_str(), F_OK) == 0);

    assert(tm.restore_item(id2.c_str(), &restored2, &err));
    assert(restored2 == d1 && access(nested.c_str(), F_OK) == 0);

    /* Trash again and empty_trash clears everything. */
    assert(tm.move_to_trash(restored3.c_str(), nullptr, &err));
    assert(tm.empty_trash(&err));
    assert(tm.list_items(&items) && items.empty());

    assert(explorer::remove_recursive(work_dir, &err));
}

void test_drives_discovery() {
    assert(explorer::unescape_mount_field("/media/USB\\040Stick") == "/media/USB Stick");
    assert(explorer::unescape_mount_field("/media/A\\134B") == "/media/A\\B");

    char mock_path[] = "/tmp/brisa-mounts-XXXXXX";
    int fd = mkstemp(mock_path);
    assert(fd >= 0);
    const char *mock_mounts =
        "rootfs / rootfs rw 0 0\n"
        "/dev/vda2 / ext4 rw,relatime,errors=remount-ro 0 0\n"
        "proc /proc proc rw,nosuid,nodev,noexec 0 0\n"
        "sysfs /sys sysfs rw 0 0\n"
        "devpts /dev/pts devpts rw 0 0\n"
        "tmpfs /tmp tmpfs rw 0 0\n"
        "/dev/sda1 /media/USB\\040Stick vfat rw,nosuid,nodev 0 0\n"
        "/dev/sdb1 /media/BACKUP ext4 ro,nosuid,nodev 0 0\n";
    ssize_t len = static_cast<ssize_t>(strlen(mock_mounts));
    assert(write(fd, mock_mounts, static_cast<size_t>(len)) == len);
    close(fd);

    ui::Vec<explorer::DriveInfo> drives;
    assert(explorer::list_drives(&drives, mock_path, "/media", false));
    assert(drives.size() == 3);

    assert(drives[0].mount_point == "/");
    assert(drives[0].device == "/dev/vda2");
    assert(drives[0].fs_type == "ext4");
    assert(!drives[0].removable);
    assert(!drives[0].read_only); /* errors=remount-ro must not trigger read_only */

    assert(drives[1].mount_point == "/media/USB Stick");
    assert(drives[1].name == "USB Stick");
    assert(drives[1].fs_type == "vfat");
    assert(drives[1].removable && !drives[1].read_only);

    assert(drives[2].mount_point == "/media/BACKUP");
    assert(drives[2].name == "BACKUP");
    assert(drives[2].removable && drives[2].read_only);

    uint64_t total = 0, free_b = 0, used_b = 0;
    assert(explorer::query_disk_space("/tmp", &total, &free_b, &used_b));
    assert(total > 0);

    ui::String err;
    assert(!explorer::unmount_drive("/", &err));
    assert(!err.empty());
    assert(!explorer::unmount_drive("/media", &err));

    unlink(mock_path);
}

void test_app_associations() {
    assert(explorer::shell_quote_arg("/home/a b.txt") == "'/home/a b.txt'");
    assert(explorer::shell_quote_arg("it's.txt") == "'it'\\''s.txt'");

    char app_dir[] = "/tmp/brisa-assoc-XXXXXX";
    assert(mkdtemp(app_dir) != nullptr);

    ui::String ed_path = explorer::join_path(app_dir, "editor.app");
    FILE *f = fopen(ed_path.c_str(), "w");
    assert(f != nullptr);
    fprintf(f, "[app]\nid = editor\nname = Text Editor\nname_es = Editor de texto\n"
               "icon = file\nexec = /bin/editor %%f\nmime_types = text/plain\n"
               "extensions = .txt, md\n");
    fclose(f);

    ui::String vw_path = explorer::join_path(app_dir, "viewer.app");
    f = fopen(vw_path.c_str(), "w");
    assert(f != nullptr);
    fprintf(f, "id = viewer\nname = Image Viewer\nicon = star\nexec = /bin/viewer %%f\n"
               "mime_types = image/png, image/svg+xml\nextensions = png, svg\n");
    fclose(f);

    ui::String ex_path = explorer::join_path(app_dir, "explorer.app");
    f = fopen(ex_path.c_str(), "w");
    assert(f != nullptr);
    fprintf(f, "id = explorer\nname = Brisa Files\nicon = folder\nexec = /bin/explorer %%f\n"
               "mime_types = inode/directory\n");
    fclose(f);

    explorer::AppAssociations assoc;
    assert(assoc.load_directory(app_dir) == 3);

    const explorer::AppEntry *ed = assoc.find_for_file("/home/README.MD", false);
    assert(ed != nullptr && ed->id == "editor");
    assert(strcmp(ed->localized_name("es"), "Editor de texto") == 0);
    assert(ed->format_exec("/home/my file.txt") == "/bin/editor '/home/my file.txt'");
    assert(ed->format_exec() == "/bin/editor");

    /* MIME fallback: .cpp maps to text/plain -> editor even though cpp wasn't in extensions. */
    assert(assoc.find_for_file("/src/main.cpp", false) == ed);

    /* Image association & directory association. */
    const explorer::AppEntry *vw = assoc.find_for_file("/usr/share/wallpapers/a.SVG", false);
    assert(vw != nullptr && vw->id == "viewer");
    const explorer::AppEntry *dir_app = assoc.find_for_file("/tmp", true);
    assert(dir_app != nullptr && dir_app->id == "explorer");

    /* Override directory replaces matching id. */
    char ov_dir[] = "/tmp/brisa-assoc-ov-XXXXXX";
    assert(mkdtemp(ov_dir) != nullptr);
    ui::String ov_ed = explorer::join_path(ov_dir, "editor.app");
    f = fopen(ov_ed.c_str(), "w");
    assert(f != nullptr);
    fprintf(f, "id = editor\nname = Custom Editor\nexec = /bin/custom-ed\nextensions = txt\n");
    fclose(f);
    assert(assoc.load_directory(ov_dir) == 1);
    const explorer::AppEntry *ed2 = assoc.find_by_id("editor");
    assert(ed2 != nullptr && ed2->name == "Custom Editor");
    assert(ed2->format_exec("/tmp/a.txt", true) == "/bin/custom-ed '/tmp/a.txt'");

    ui::String err;
    assert(explorer::remove_recursive(app_dir, &err));
    assert(explorer::remove_recursive(ov_dir, &err));
}

void test_instant_filter() {
    assert(explorer::match_name_query("README.md", ""));
    assert(explorer::match_name_query("README.md", "   "));
    assert(explorer::match_name_query("README.md", "read"));
    assert(explorer::match_name_query("README.md", "ME.M"));
    assert(!explorer::match_name_query("README.md", "xyz"));
    assert(explorer::match_name_query("report_2026.txt", "rep*.TXT"));
    assert(explorer::match_name_query("a1.cpp", "a?.cpp"));
    assert(!explorer::match_name_query("a12.cpp", "a?.cpp"));

    ui::Vec<explorer::FileEntry> all;
    auto add = [&](const char *name, bool dir) {
        explorer::FileEntry fe;
        fe.name = name;
        fe.is_dir = dir;
        all.push_back(ui::move(fe));
    };
    add("Documents", true);
    add("notes.txt", false);
    add("Notes_Backup.MD", false);
    add("photo.png", false);

    ui::Vec<explorer::FileEntry> filtered;
    explorer::filter_entries(all, "note", &filtered);
    assert(filtered.size() == 2);
    assert(filtered[0].name == "notes.txt");
    assert(filtered[1].name == "Notes_Backup.MD");

    ui::Vec<size_t> idx;
    explorer::filter_entry_indices(all, "*.png", &idx);
    assert(idx.size() == 1 && idx[0] == 3);

    explorer::filter_entry_indices(all, "", &idx);
    assert(idx.size() == 4);
}

void test_recursive_search() {
    char root_dir[] = "/tmp/brisa-search-XXXXXX";
    assert(mkdtemp(root_dir) != nullptr);

    ui::String sub_a = explorer::join_path(root_dir, "alpha");
    ui::String sub_b = explorer::join_path(sub_a.c_str(), "nested");
    ui::String hid_d = explorer::join_path(root_dir, ".hidden_dir");
    assert(mkdir(sub_a.c_str(), 0755) == 0);
    assert(mkdir(sub_b.c_str(), 0755) == 0);
    assert(mkdir(hid_d.c_str(), 0755) == 0);

    ui::String f1 = explorer::join_path(root_dir, "top_report.txt");
    ui::String f2 = explorer::join_path(sub_a.c_str(), "notes.md");
    ui::String f3 = explorer::join_path(sub_b.c_str(), "final_REPORT.txt");
    ui::String f4 = explorer::join_path(hid_d.c_str(), "secret_report.txt");
    assert(write_bytes(f1.c_str(), 10));
    assert(write_bytes(f2.c_str(), 20));
    assert(write_bytes(f3.c_str(), 30));
    assert(write_bytes(f4.c_str(), 40));

    /* Asynchronous search pumped by ui::EventLoop with tiny batch size (2 entries per tick). */
    ui::EventLoop loop;
    explorer::RecursiveSearch search;
    search.set_batch_size(2);

    size_t batch_callbacks = 0;
    bool done_called = false;
    bool was_cancelled = false;
    search.on_batch = [&](size_t n) {
        if (n > 0) batch_callbacks++;
    };
    search.on_done = [&](bool cancelled) {
        done_called = true;
        was_cancelled = cancelled;
        loop.quit(0);
    };

    assert(search.start(root_dir, "*report*.txt", false, &loop));
    loop.run();

    assert(done_called && !was_cancelled && !search.running() && search.finished());
    assert(batch_callbacks >= 1);
    assert(search.results().size() == 2);
    bool saw_top = false, saw_nested = false;
    for (size_t i = 0; i < search.results().size(); i++) {
        if (search.results()[i].rel_path == "top_report.txt") saw_top = true;
        if (search.results()[i].rel_path == "alpha/nested/final_REPORT.txt") saw_nested = true;
    }
    assert(saw_top && saw_nested);

    /* With show_hidden=true, the hidden directory match is also discovered. */
    explorer::RecursiveSearch search_hid;
    assert(search_hid.start(root_dir, "report", true, nullptr));
    while (search_hid.step_batch(1)) {
    }
    assert(search_hid.results().size() == 3);

    /* Cancellation stops immediately and fires on_done(true). */
    explorer::RecursiveSearch search_cancel;
    bool cancel_flag = false;
    search_cancel.on_done = [&](bool c) { cancel_flag = c; };
    assert(search_cancel.start(root_dir, "report", true, nullptr));
    assert(search_cancel.step_batch(1));
    search_cancel.cancel();
    assert(cancel_flag && !search_cancel.running());

    ui::String err;
    assert(explorer::remove_recursive(root_dir, &err));
}

void test_chunked_file_ops_and_progress() {
    char root[] = "/tmp/brisa-ops-XXXXXX";
    assert(mkdtemp(root) != nullptr);

    ui::String dir_a, dir_b, err;
    assert(explorer::create_folder(root, "dir_a", &dir_a, &err));
    assert(explorer::create_folder(root, "dir_b", &dir_b, &err));
    /* Invalid folder names rejected. */
    assert(!explorer::create_folder(root, "bad/name", nullptr, &err));
    assert(!explorer::create_folder(root, "..", nullptr, &err));

    ui::String src_file = explorer::join_path(dir_a.c_str(), "big.bin");
    assert(write_bytes(src_file.c_str(), 10000));

    /* Rename entry. */
    ui::String renamed;
    assert(explorer::rename_entry(src_file.c_str(), "payload.bin", &renamed, &err));
    assert(access(src_file.c_str(), F_OK) != 0 && access(renamed.c_str(), F_OK) == 0);

    /* Chunked async copy via EventLoop (2048 B chunks -> multiple progress updates). */
    ui::EventLoop loop;
    explorer::FileOpQueue q;
    q.set_chunk_bytes(2048);
    ui::Vec<ui::String> srcs;
    srcs.push_back(renamed);

    size_t progress_calls = 0;
    bool finished = false;
    explorer::OpProgress final_p;
    q.on_progress = [&](const explorer::OpProgress &p) {
        progress_calls++;
        assert(p.bytes_done <= p.bytes_total);
    };
    q.on_finished = [&](const explorer::OpProgress &p) {
        finished = true;
        final_p = p;
        loop.quit(0);
    };

    assert(q.start(explorer::OpKind::Copy, srcs, dir_b.c_str(), nullptr, &loop));
    loop.run();

    assert(finished && !final_p.failed && !final_p.cancelled);
    assert(progress_calls >= 5);
    assert(final_p.bytes_done == 10000 && final_p.bytes_total == 10000);
    ui::String copied = explorer::join_path(dir_b.c_str(), "payload.bin");
    struct stat st{};
    assert(stat(copied.c_str(), &st) == 0 && st.st_size == 10000);

    /* Copying into the same dir creates non-clobbering "(copy)" file. */
    explorer::FileOpQueue q_dup;
    assert(q_dup.start(explorer::OpKind::Copy, srcs, dir_a.c_str(), nullptr, nullptr));
    while (q_dup.step_chunk()) {
    }
    ui::String dup_file = explorer::join_path(dir_a.c_str(), "payload (copy).bin");
    assert(access(dup_file.c_str(), F_OK) == 0);

    /* Refuse copying folder into itself. */
    ui::Vec<ui::String> self_src;
    self_src.push_back(dir_a);
    explorer::FileOpQueue q_self;
    assert(!q_self.start(explorer::OpKind::Copy, self_src, dir_a.c_str(), nullptr, nullptr));

    /* Force cross-device chunked move (copy + delete source). */
    ui::String dir_c;
    assert(explorer::create_folder(root, "dir_c", &dir_c, &err));
    ui::Vec<ui::String> mv_srcs;
    mv_srcs.push_back(dup_file);
    explorer::FileOpQueue q_mv;
    q_mv.set_force_chunked_move(true);
    q_mv.set_chunk_bytes(4096);
    assert(q_mv.start(explorer::OpKind::Move, mv_srcs, dir_c.c_str(), nullptr, nullptr));
    while (q_mv.step_chunk()) {
    }
    assert(!q_mv.progress().failed);
    assert(access(dup_file.c_str(), F_OK) != 0);
    assert(access(explorer::join_path(dir_c.c_str(), "payload (copy).bin").c_str(), F_OK) == 0);

    /* Cancellation halfway through a chunked copy unlinks partial target cleanly. */
    explorer::FileOpQueue q_cancel;
    q_cancel.set_chunk_bytes(1024);
    assert(q_cancel.start(explorer::OpKind::Copy, srcs, dir_c.c_str(), nullptr, nullptr));
    assert(q_cancel.step_chunk());
    q_cancel.cancel();
    assert(q_cancel.progress().cancelled && !q_cancel.active());
    assert(access(explorer::join_path(dir_c.c_str(), "payload.bin").c_str(), F_OK) != 0);

    /* Chunked recursive Delete removes dir_b cleanly. */
    ui::Vec<ui::String> del_srcs;
    del_srcs.push_back(dir_b);
    explorer::FileOpQueue q_del;
    assert(q_del.start(explorer::OpKind::Delete, del_srcs, nullptr, nullptr, nullptr));
    while (q_del.step_chunk()) {
    }
    assert(!q_del.progress().failed && access(dir_b.c_str(), F_OK) != 0);

    assert(explorer::remove_recursive(root, &err));
}

} // namespace

int main() {
    test_paths_and_formatting();
    test_read_and_sort_directory();
    test_trash_manager();
    test_drives_discovery();
    test_app_associations();
    test_instant_filter();
    test_recursive_search();
    test_chunked_file_ops_and_progress();
    printf("[PASS] test_explorer\n");
    return 0;
}