#include "common/source.hpp"

#include <algorithm>
#include <stdexcept>

namespace vela {

SourceFile SourceFile::create(FileId id, std::string name, std::string text) {
    // Strip a UTF-8 BOM if present.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }

    // Normalise CRLF and CR to LF.
    std::string normalised;
    normalised.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            normalised.push_back('\n');
        } else {
            normalised.push_back(text[i]);
        }
    }

    SourceFile file;
    file.id = id;
    file.name = std::move(name);
    file.text = std::move(normalised);
    file.line_starts.push_back(0);
    for (std::size_t i = 0; i < file.text.size(); ++i) {
        if (file.text[i] == '\n') {
            file.line_starts.push_back(static_cast<std::uint32_t>(i + 1));
        }
    }
    return file;
}

LineCol SourceFile::line_col(std::uint32_t offset) const {
    const std::uint32_t clamped = std::min<std::uint32_t>(
        offset, static_cast<std::uint32_t>(text.size()));
    const auto it = std::upper_bound(line_starts.begin(), line_starts.end(), clamped);
    const auto index = static_cast<std::size_t>(std::distance(line_starts.begin(), it));
    const std::uint32_t line = index == 0 ? 1 : static_cast<std::uint32_t>(index);
    const std::uint32_t start = line_starts[line - 1];
    return LineCol{line, clamped - start + 1};
}

std::string_view SourceFile::line_text(std::uint32_t line) const {
    if (line == 0 || line > line_starts.size()) {
        return {};
    }
    const std::uint32_t start = line_starts[line - 1];
    const std::uint32_t end = line < line_starts.size()
                                  ? line_starts[line] - 1
                                  : static_cast<std::uint32_t>(text.size());
    return std::string_view(text).substr(start, end - start);
}

std::uint32_t SourceFile::line_start(std::uint32_t line) const {
    if (line == 0 || line > line_starts.size()) {
        return 0;
    }
    return line_starts[line - 1];
}

std::uint32_t SourceFile::line_count() const {
    return static_cast<std::uint32_t>(line_starts.size());
}

FileId SourceManager::add(std::string name, std::string text) {
    const FileId id = static_cast<FileId>(files_.size());
    files_.push_back(SourceFile::create(id, std::move(name), std::move(text)));
    return id;
}

const SourceFile& SourceManager::get(FileId id) const {
    if (id >= files_.size()) {
        throw std::out_of_range("SourceManager::get: invalid FileId");
    }
    return files_[id];
}

bool SourceManager::has(FileId id) const {
    return id < files_.size();
}

std::size_t SourceManager::size() const {
    return files_.size();
}

Span merge_spans(Span a, Span b) {
    if (!a.valid) {
        return b;
    }
    if (!b.valid) {
        return a;
    }
    return Span{a.file, a.begin, b.end, true};
}

} // namespace vela
