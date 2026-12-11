#include "fs_model.hpp"

#include <stdio.h>

int main(int argc, char **argv) {
    const char *path = (argc > 1) ? argv[1] : "/";
    ui::Vec<explorer::FileEntry> entries;
    ui::String err;
    if (!explorer::read_directory(path, false, &entries, &err)) {
        printf("[ERR] explorer: %s\n", err.c_str());
        return 1;
    }
    explorer::sort_entries(entries, explorer::SortField::Name, explorer::SortOrder::Ascending);
    printf("[OK] explorer: %s (%zu items)\n", path, entries.size());
    return 0;
}