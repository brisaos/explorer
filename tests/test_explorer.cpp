#include "fs_model.hpp"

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

} // namespace

int main() {
    test_paths_and_formatting();
    test_read_and_sort_directory();
    printf("[PASS] test_explorer\n");
    return 0;
}