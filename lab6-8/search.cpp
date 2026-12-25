#include "search.h"

#include <vector>

std::string findPattern(const std::string& text, const std::string& pattern) {
    if (pattern.empty() || pattern.size() > text.size()) {
        return "-1";
    }

    std::vector<int> prefix(pattern.size(), 0);
    int matched = 0;
    for (size_t i = 1; i < pattern.size(); i++) {
        while (matched > 0 && pattern[i] != pattern[matched]) {
            matched = prefix[matched - 1];
        }
        if (pattern[i] == pattern[matched]) {
            matched++;
        }
        prefix[i] = matched;
    }

    std::string result;
    matched = 0;
    for (size_t i = 0; i < text.size(); i++) {
        while (matched > 0 && text[i] != pattern[matched]) {
            matched = prefix[matched - 1];
        }
        if (text[i] == pattern[matched]) {
            matched++;
        }
        if (matched == (int)pattern.size()) {
            if (!result.empty()) {
                result += ';';
            }
            result += std::to_string(i + 1 - pattern.size());
            matched = prefix[matched - 1];
        }
    }
    return result.empty() ? "-1" : result;
}
