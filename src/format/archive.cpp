#include "format/archive.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <unordered_set>

namespace vela {

namespace {

void append_u16(std::string& out, std::uint16_t value) {
    out.push_back(static_cast<char>(value & 0xFFU));
    out.push_back(static_cast<char>((value >> 8) & 0xFFU));
}

void append_u32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFFU));
    out.push_back(static_cast<char>((value >> 8) & 0xFFU));
    out.push_back(static_cast<char>((value >> 16) & 0xFFU));
    out.push_back(static_cast<char>((value >> 24) & 0xFFU));
}

std::uint16_t read_u16(std::string_view bytes, std::size_t offset) {
    return static_cast<std::uint16_t>(
        static_cast<unsigned char>(bytes[offset]) |
        (static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8));
}

std::uint32_t read_u32(std::string_view bytes, std::size_t offset) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset])) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + 2])) << 16) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + 3])) << 24);
}

std::uint32_t crc32(std::string_view data) {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (unsigned char byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

constexpr std::uint32_t kLocalSignature = 0x04034B50U;
constexpr std::uint32_t kCentralSignature = 0x02014B50U;
constexpr std::uint32_t kEndSignature = 0x06054B50U;
constexpr std::uint16_t kVersionNeeded = 20;
constexpr std::uint16_t kUtf8Flag = 0x0800U;
constexpr std::uint16_t kDosDate1980 = 0x0021U; // 1980-01-01

struct CentralRecord {
    std::string name;
    std::uint16_t flags = 0;
    std::uint16_t method = 0;
    std::uint32_t crc = 0;
    std::uint32_t compressed_size = 0;
    std::uint32_t uncompressed_size = 0;
    std::uint32_t local_offset = 0;
};

} // namespace

void Archive::add(std::string name, std::string data) {
    entries_.push_back(ArchiveEntry{std::move(name), std::move(data)});
}

void Archive::set(std::string name, std::string data) {
    for (ArchiveEntry& entry : entries_) {
        if (entry.name == name) {
            entry.data = std::move(data);
            return;
        }
    }
    entries_.push_back(ArchiveEntry{std::move(name), std::move(data)});
}

const ArchiveEntry* Archive::find(std::string_view name) const {
    for (const ArchiveEntry& entry : entries_) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

bool Archive::serialize(std::string& out, std::string& error) const {
    out.clear();
    if (entries_.size() > 0xFFFFU) {
        error = "too many archive entries";
        return false;
    }
    std::unordered_set<std::string> seen;
    struct Record {
        const ArchiveEntry* entry;
        std::uint32_t offset;
        std::uint32_t crc;
    };
    std::vector<Record> records;
    records.reserve(entries_.size());

    for (const ArchiveEntry& entry : entries_) {
        if (entry.name.empty()) {
            error = "archive entry has an empty name";
            return false;
        }
        if (entry.name.size() > 0xFFFFU) {
            error = "archive entry name is too long";
            return false;
        }
        if (entry.data.size() > 0xFFFFFFFFU) {
            error = "archive entry is too large";
            return false;
        }
        if (!seen.insert(entry.name).second) {
            error = "duplicate archive entry '" + entry.name + "'";
            return false;
        }
        if (out.size() > 0xFFFFFFFFU) {
            error = "archive is too large";
            return false;
        }
        const std::uint32_t offset = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc = crc32(entry.data);
        append_u32(out, kLocalSignature);
        append_u16(out, kVersionNeeded);
        append_u16(out, kUtf8Flag);
        append_u16(out, 0); // stored
        append_u16(out, 0); // time
        append_u16(out, kDosDate1980);
        append_u32(out, crc);
        append_u32(out, static_cast<std::uint32_t>(entry.data.size()));
        append_u32(out, static_cast<std::uint32_t>(entry.data.size()));
        append_u16(out, static_cast<std::uint16_t>(entry.name.size()));
        append_u16(out, 0); // extra length
        out += entry.name;
        out += entry.data;
        records.push_back(Record{&entry, offset, crc});
    }

    const std::uint32_t central_offset = static_cast<std::uint32_t>(out.size());
    for (const Record& record : records) {
        const ArchiveEntry& entry = *record.entry;
        append_u32(out, kCentralSignature);
        append_u16(out, kVersionNeeded); // made by
        append_u16(out, kVersionNeeded);
        append_u16(out, kUtf8Flag);
        append_u16(out, 0); // stored
        append_u16(out, 0); // time
        append_u16(out, kDosDate1980);
        append_u32(out, record.crc);
        append_u32(out, static_cast<std::uint32_t>(entry.data.size()));
        append_u32(out, static_cast<std::uint32_t>(entry.data.size()));
        append_u16(out, static_cast<std::uint16_t>(entry.name.size()));
        append_u16(out, 0); // extra
        append_u16(out, 0); // comment
        append_u16(out, 0); // disk
        append_u16(out, 0); // internal attrs
        append_u32(out, 0); // external attrs
        append_u32(out, record.offset);
        out += entry.name;
    }
    if (out.size() > 0xFFFFFFFFU) {
        error = "archive is too large";
        return false;
    }
    const std::uint32_t central_size =
        static_cast<std::uint32_t>(out.size()) - central_offset;
    append_u32(out, kEndSignature);
    append_u16(out, 0); // disk
    append_u16(out, 0); // central start disk
    append_u16(out, static_cast<std::uint16_t>(records.size()));
    append_u16(out, static_cast<std::uint16_t>(records.size()));
    append_u32(out, central_size);
    append_u32(out, central_offset);
    append_u16(out, 0); // comment length
    return true;
}

std::optional<Archive> Archive::parse(std::string_view bytes, std::string& error) {
    if (bytes.size() < 22) {
        error = "file is too small to be a VPK archive";
        return std::nullopt;
    }
    // Locate the end-of-central-directory record within the final 64 KiB.
    const std::size_t search_start =
        bytes.size() > 22 + 0xFFFFU ? bytes.size() - (22 + 0xFFFFU) : 0;
    std::size_t eocd = std::string_view::npos;
    for (std::size_t pos = bytes.size() - 22 + 1; pos-- > search_start;) {
        if (read_u32(bytes, pos) == kEndSignature) {
            const std::uint16_t comment_len = read_u16(bytes, pos + 20);
            if (pos + 22 + comment_len == bytes.size()) {
                eocd = pos;
                break;
            }
        }
    }
    if (eocd == std::string_view::npos) {
        error = "missing ZIP end-of-central-directory record";
        return std::nullopt;
    }
    const std::uint16_t disk = read_u16(bytes, eocd + 4);
    const std::uint16_t central_disk = read_u16(bytes, eocd + 6);
    const std::uint16_t disk_entries = read_u16(bytes, eocd + 8);
    const std::uint16_t total_entries = read_u16(bytes, eocd + 10);
    const std::uint32_t central_size = read_u32(bytes, eocd + 12);
    const std::uint32_t central_offset = read_u32(bytes, eocd + 16);
    if (disk != 0 || central_disk != 0 || disk_entries != total_entries) {
        error = "multi-disk archives are not supported";
        return std::nullopt;
    }
    if (total_entries == 0xFFFFU || central_size == 0xFFFFFFFFU ||
        central_offset == 0xFFFFFFFFU) {
        error = "ZIP64 archives are not supported";
        return std::nullopt;
    }
    if (static_cast<std::uint64_t>(central_offset) + central_size > eocd) {
        error = "central directory is out of bounds";
        return std::nullopt;
    }

    std::vector<CentralRecord> records;
    records.reserve(total_entries);
    std::size_t pos = central_offset;
    const std::size_t central_end = static_cast<std::size_t>(central_offset) + central_size;
    for (std::uint16_t i = 0; i < total_entries; ++i) {
        if (pos + 46 > central_end || read_u32(bytes, pos) != kCentralSignature) {
            error = "malformed central directory entry";
            return std::nullopt;
        }
        CentralRecord record;
        record.flags = read_u16(bytes, pos + 8);
        record.method = read_u16(bytes, pos + 10);
        record.crc = read_u32(bytes, pos + 16);
        record.compressed_size = read_u32(bytes, pos + 20);
        record.uncompressed_size = read_u32(bytes, pos + 24);
        const std::uint16_t name_len = read_u16(bytes, pos + 28);
        const std::uint16_t extra_len = read_u16(bytes, pos + 30);
        const std::uint16_t comment_len = read_u16(bytes, pos + 32);
        record.local_offset = read_u32(bytes, pos + 42);
        const std::size_t next =
            pos + 46 + static_cast<std::size_t>(name_len) + extra_len + comment_len;
        if (next > central_end) {
            error = "central directory entry extends past the directory";
            return std::nullopt;
        }
        record.name.assign(bytes.substr(pos + 46, name_len));
        records.push_back(std::move(record));
        pos = next;
    }

    Archive archive;
    std::unordered_set<std::string> seen;
    for (const CentralRecord& record : records) {
        if ((record.flags & 0x0001U) != 0) {
            error = "encrypted archive entries are not supported";
            return std::nullopt;
        }
        if (record.method != 0) {
            error = "compressed archive entries are not supported (only stored entries)";
            return std::nullopt;
        }
        if (record.compressed_size != record.uncompressed_size) {
            error = "stored archive entry has mismatched sizes";
            return std::nullopt;
        }
        if (record.name.empty()) {
            error = "archive entry has an empty name";
            return std::nullopt;
        }
        if (!seen.insert(record.name).second) {
            error = "duplicate archive entry '" + record.name + "'";
            return std::nullopt;
        }
        const std::size_t header = record.local_offset;
        if (header + 30 > central_offset || read_u32(bytes, header) != kLocalSignature) {
            error = "malformed local file header for '" + record.name + "'";
            return std::nullopt;
        }
        const std::uint16_t local_flags = read_u16(bytes, header + 6);
        const std::uint16_t local_method = read_u16(bytes, header + 8);
        const std::uint16_t local_name_len = read_u16(bytes, header + 26);
        const std::uint16_t local_extra_len = read_u16(bytes, header + 28);
        if ((local_flags & 0x0001U) != 0 || local_method != 0) {
            error = "unsupported local file header for '" + record.name + "'";
            return std::nullopt;
        }
        const std::size_t data_offset =
            header + 30 + static_cast<std::size_t>(local_name_len) + local_extra_len;
        if (data_offset > central_offset ||
            static_cast<std::uint64_t>(data_offset) + record.compressed_size > central_offset) {
            error = "archive entry data is out of bounds for '" + record.name + "'";
            return std::nullopt;
        }
        if (header + 30 + local_name_len > bytes.size() ||
            bytes.substr(header + 30, local_name_len) != record.name) {
            error = "local file header name mismatch for '" + record.name + "'";
            return std::nullopt;
        }
        std::string data(bytes.substr(data_offset, record.compressed_size));
        if (crc32(data) != record.crc) {
            error = "CRC mismatch for archive entry '" + record.name + "'";
            return std::nullopt;
        }
        archive.add(record.name, std::move(data));
    }
    return archive;
}

std::optional<Archive> Archive::read_file(const std::string& path, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = std::strerror(errno);
        return std::nullopt;
    }
    std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (input.bad()) {
        error = std::strerror(errno);
        return std::nullopt;
    }
    return parse(bytes, error);
}

bool Archive::write_file(const std::string& path, std::string& error) const {
    std::string bytes;
    if (!serialize(bytes, error)) {
        return false;
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = std::strerror(errno);
        return false;
    }
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!output) {
        error = std::strerror(errno);
        return false;
    }
    return true;
}

} // namespace vela
