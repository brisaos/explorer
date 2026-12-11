#ifndef BRISA_EXPLORER_SEARCH_HPP
#define BRISA_EXPLORER_SEARCH_HPP

#include "base.hpp"
#include "fs_model.hpp"

#include <stddef.h>
#include <stdint.h>

namespace explorer {

/* Case-insensitive substring or glob (*, ?) matcher for file/folder names.
 * If query contains '*' or '?', matches the full name against the glob pattern;
 * otherwise matches case-insensitively as a substring. Empty query matches everything.
 */
bool match_name_query(const char *name, const char *query);

/* Filters an already-loaded directory listing with zero extra disk I/O. */
void filter_entries(const ui::Vec<FileEntry> &entries, const char *query,
                    ui::Vec<FileEntry> *out);

/* Same as filter_entries, but outputs matching indices into entries (avoids copying structs). */
void filter_entry_indices(const ui::Vec<FileEntry> &entries, const char *query,
                          ui::Vec<size_t> *out_indices);

} // namespace explorer

#endif
