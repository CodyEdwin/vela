#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vela {

// A minimal stored-only ZIP archive. Vela packages (.vpk) are ZIP files with a
// Java-like META-INF directory, so ordinary ZIP tools can inspect them.
struct ArchiveEntry {
    std::string name;
    std::string data;
};

class Archive {
public:
    void add(std::string name, std::string data);
    void set(std::string name, std::string data);

    const std::vector<ArchiveEntry>& entries() const { return entries_; }
    const ArchiveEntry* find(std::string_view name) const;

    bool serialize(std::string& out, std::string& error) const;
    static std::optional<Archive> parse(std::string_view bytes, std::string& error);
    static std::optional<Archive> read_file(const std::string& path, std::string& error);
    bool write_file(const std::string& path, std::string& error) const;

private:
    std::vector<ArchiveEntry> entries_;
};

} // namespace vela
