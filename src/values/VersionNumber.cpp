// Dotted numeric versions for tool discovery and package catalogs. Parsing
// is deliberately small: decimal segments separated by '.', no prerelease
// ordering. Callers that need a whole match compare `end` with the length.
#include <jui.h>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace jui {
VersionNumber VersionNumber::parse(std::string_view text, size_t *end) {
    std::vector<uint32_t> segments;
    size_t position = 0, good = 0;
    while (position < text.size()) {
        const size_t first = position;
        uint64_t value = 0;
        while (position < text.size() && text[position] >= '0' && text[position] <= '9') {
            value = value * 10 + uint64_t(text[position] - '0');
            if (value > uint64_t(std::numeric_limits<int32_t>::max())) break;
            ++position;
        }
        // No digits, or a segment that overflows, ends the version before it.
        if (position == first || value > uint64_t(std::numeric_limits<int32_t>::max())) break;
        segments.push_back(uint32_t(value));
        good = position;
        if (position >= text.size() || text[position] != '.') break;
        ++position; // A trailing '.' is not part of the version.
    }
    if (end) *end = good;
    return VersionNumber(std::move(segments));
}

VersionNumber VersionNumber::normalized() const {
    auto segments = segments_;
    while (!segments.empty() && segments.back() == 0) segments.pop_back();
    return VersionNumber(std::move(segments));
}

bool VersionNumber::startsWith(const VersionNumber &prefix) const noexcept {
    return prefix.size() <= size() && std::equal(prefix.segments_.begin(), prefix.segments_.end(), segments_.begin());
}

std::string VersionNumber::text() const {
    std::string out;
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (i) out += '.';
        out += std::to_string(segments_[i]);
    }
    return out;
}

int VersionNumber::compare(const VersionNumber &a, const VersionNumber &b) noexcept {
    const auto common = std::min(a.size(), b.size());
    for (size_t i = 0; i < common; ++i)
        if (a.segments_[i] != b.segments_[i]) return a.segments_[i] < b.segments_[i] ? -1 : 1;
    // A longer version orders after its prefix, even with zero segments.
    if (a.size() != b.size()) return a.size() > b.size() ? 1 : -1;
    return 0;
}
}
