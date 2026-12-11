#include "search.hpp"

#include <string.h>

namespace explorer {

namespace {

char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool contains_glob_meta(const char *q) {
    for (const char *p = q; *p; p++) {
        if (*p == '*' || *p == '?') {
            return true;
        }
    }
    return false;
}

/* Iterative O(N*M) worst-case glob matcher supporting '*' and '?' (case-insensitive). */
bool match_glob_ci(const char *str, const char *pat) {
    const char *s = str;
    const char *p = pat;
    const char *star_p = nullptr;
    const char *star_s = nullptr;

    while (*s) {
        if (*p == '*') {
            star_p = p++;
            star_s = s;
        } else if (*p == '?' || ascii_lower(*p) == ascii_lower(*s)) {
            p++;
            s++;
        } else if (star_p) {
            p = star_p + 1;
            s = ++star_s;
        } else {
            return false;
        }
    }
    while (*p == '*') {
        p++;
    }
    return *p == '\0';
}

bool contains_ci(const char *haystack, const char *needle) {
    if (!needle || !needle[0]) return true;
    if (!haystack) return false;
    size_t nlen = strlen(needle);
    for (const char *h = haystack; *h; h++) {
        size_t i = 0;
        while (i < nlen && h[i] && ascii_lower(h[i]) == ascii_lower(needle[i])) {
            i++;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

} // namespace

bool match_name_query(const char *name, const char *query) {
    if (!query || !query[0]) {
        return true;
    }
    if (!name) {
        return false;
    }
    /* Trim surrounding spaces from query for ergonomic live filtering. */
    while (*query == ' ' || *query == '\t') query++;
    size_t qlen = strlen(query);
    while (qlen > 0 && (query[qlen - 1] == ' ' || query[qlen - 1] == '\t')) {
        qlen--;
    }
    if (qlen == 0) {
        return true;
    }
    ui::String trimmed(query, qlen);
    if (contains_glob_meta(trimmed.c_str())) {
        return match_glob_ci(name, trimmed.c_str());
    }
    return contains_ci(name, trimmed.c_str());
}

void filter_entries(const ui::Vec<FileEntry> &entries, const char *query,
                    ui::Vec<FileEntry> *out) {
    if (!out) return;
    out->clear();
    for (size_t i = 0; i < entries.size(); i++) {
        if (match_name_query(entries[i].name.c_str(), query)) {
            out->push_back(entries[i]);
        }
    }
}

void filter_entry_indices(const ui::Vec<FileEntry> &entries, const char *query,
                          ui::Vec<size_t> *out_indices) {
    if (!out_indices) return;
    out_indices->clear();
    for (size_t i = 0; i < entries.size(); i++) {
        if (match_name_query(entries[i].name.c_str(), query)) {
            out_indices->push_back(i);
        }
    }
}

} // namespace explorer
