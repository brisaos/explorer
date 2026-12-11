#include "fs_model.hpp"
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

} // namespace

int main() {
    test_paths_and_formatting();
    test_read_and_sort_directory();
    test_trash_manager();
    printf("[PASS] test_explorer\n");
    return 0;
}