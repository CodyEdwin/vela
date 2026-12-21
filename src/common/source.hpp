#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vela {

using FileId = std::uint32_t;

struct LineCol {
    std::uint32_t line = 1;
    std::uint32_t column = 1;
};

// An immutable source unit. Newlines are normalised to '\n' and a leading
// UTF-8 BOM is stripped when the file is created, so all offsets and columns
// refer to the normalised text.
struct SourceFile {
    FileId id = 0;
    std::string name;
    std::string text;
    std::vector<std::uint32_t> line_starts; // byte offset of the start of each line

    static SourceFile create(FileId id, std::string name, std::string text);

    LineCol line_col(std::uint32_t offset) const;
    // 1-based line number. Returns an empty view when out of range.
    std::string_view line_text(std::uint32_t line) const;
    std::uint32_t line_start(std::uint32_t line) const; // 1-based, 0 when out of range
    std::uint32_t line_count() const;
};

class SourceManager {
public:
    FileId add(std::string name, std::string text);
    const SourceFile& get(FileId id) const;
    bool has(FileId id) const;
    std::size_t size() const;

private:
    std::vector<SourceFile> files_;
};

struct Span {
    FileId file = 0;
    std::uint32_t begin = 0;
    std::uint32_t end = 0;
    bool valid = false;

    static Span make(FileId file, std::uint32_t begin, std::uint32_t end) {
        return Span{file, begin, end, true};
    }
};

Span merge_spans(Span a, Span b);

} // namespace vela
