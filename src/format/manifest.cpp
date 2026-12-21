#include "format/manifest.hpp"

#include <cctype>
#include <unordered_set>
#include <vector>

namespace vela {

namespace {

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t' ||
                                   text[begin] == '\r')) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                           text[end - 1] == '\r')) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::vector<std::string> split_lines(std::string_view text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            lines.emplace_back(text.substr(start));
            break;
        }
        lines.emplace_back(text.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

std::string strip_comment(std::string_view line) {
    bool in_string = false;
    bool escaped = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (escaped) {
            escaped = false;
            continue;
        }
        if (ch == '\\' && in_string) {
            escaped = true;
        } else if (ch == '"') {
            in_string = !in_string;
        } else if (ch == '#' && !in_string) {
            return trim(line.substr(0, i));
        }
    }
    return trim(line);
}

std::optional<std::string> parse_toml_string(const std::string& value, std::string& error) {
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') {
        error = "expected a quoted string";
        return std::nullopt;
    }
    std::string out;
    for (std::size_t i = 1; i + 1 < value.size(); ++i) {
        char ch = value[i];
        if (ch == '\\') {
            if (i + 2 >= value.size()) {
                error = "unterminated escape in string";
                return std::nullopt;
            }
            ++i;
            const char next = value[i];
            switch (next) {
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '"':
                    out.push_back('"');
                    break;
                default:
                    error = "unsupported escape in string";
                    return std::nullopt;
            }
        } else if (ch == '"') {
            error = "unexpected quote inside string";
            return std::nullopt;
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

} // namespace

std::string serialize_manifest(const ArchiveManifest& manifest) {
    std::string out;
    out += "Manifest-Version: " + manifest.manifest_version + "\r\n";
    if (!manifest.vela_version.empty()) {
        out += "Vela-Version: " + manifest.vela_version + "\r\n";
    }
    if (!manifest.package_name.empty()) {
        out += "Package-Name: " + manifest.package_name + "\r\n";
    }
    if (!manifest.package_version.empty()) {
        out += "Package-Version: " + manifest.package_version + "\r\n";
    }
    if (!manifest.main_function.empty()) {
        out += "Main-Function: " + manifest.main_function + "\r\n";
    }
    out += "\r\n";
    return out;
}

std::optional<ArchiveManifest> parse_manifest(std::string_view text, std::string& error) {
    ArchiveManifest manifest;
    manifest.manifest_version.clear();
    std::unordered_set<std::string> seen;
    bool first = true;
    for (const std::string& raw_line : split_lines(text)) {
        std::string line = raw_line;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            if (!first) {
                break; // end of main section
            }
            continue;
        }
        first = false;
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            error = "malformed manifest line (missing ':')";
            return std::nullopt;
        }
        const std::string key = trim(std::string_view(line).substr(0, colon));
        const std::string value = trim(std::string_view(line).substr(colon + 1));
        if (key.empty()) {
            error = "manifest header has an empty name";
            return std::nullopt;
        }
        if (!seen.insert(key).second) {
            error = "duplicate manifest header '" + key + "'";
            return std::nullopt;
        }
        if (key == "Manifest-Version") {
            manifest.manifest_version = value;
        } else if (key == "Vela-Version") {
            manifest.vela_version = value;
        } else if (key == "Package-Name") {
            manifest.package_name = value;
        } else if (key == "Package-Version") {
            manifest.package_version = value;
        } else if (key == "Main-Function") {
            manifest.main_function = value;
        }
    }
    if (manifest.manifest_version.empty()) {
        error = "manifest is missing Manifest-Version";
        return std::nullopt;
    }
    if (manifest.manifest_version != "1.0") {
        error = "unsupported manifest version '" + manifest.manifest_version + "'";
        return std::nullopt;
    }
    return manifest;
}

std::optional<ProjectManifest> parse_project_manifest(std::string_view text, std::string& error) {
    ProjectManifest manifest;
    std::string section;
    std::size_t line_number = 0;
    for (const std::string& raw : split_lines(text)) {
        ++line_number;
        const std::string line = strip_comment(raw);
        if (line.empty()) {
            continue;
        }
        if (line.front() == '[') {
            if (line.back() != ']' || line.size() < 3) {
                error = "line " + std::to_string(line_number) + ": malformed section header";
                return std::nullopt;
            }
            section = trim(std::string_view(line).substr(1, line.size() - 2));
            if (section != "package" && section != "build" && section != "project") {
                error = "line " + std::to_string(line_number) + ": unknown section '" + section + "'";
                return std::nullopt;
            }
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            error = "line " + std::to_string(line_number) + ": expected 'key = \"value\"'";
            return std::nullopt;
        }
        const std::string key = trim(std::string_view(line).substr(0, eq));
        const std::string raw_value = trim(std::string_view(line).substr(eq + 1));
        std::string value_error;
        std::optional<std::string> value;
        if (raw_value == "true" || raw_value == "false") {
            value = raw_value;
        } else {
            value = parse_toml_string(raw_value, value_error);
        }
        if (!value) {
            error = "line " + std::to_string(line_number) + ": invalid value for '" + key +
                    "': " + value_error;
            return std::nullopt;
        }
        if (section == "package") {
            if (key == "name") {
                manifest.package_name = *value;
            } else if (key == "version") {
                manifest.package_version = *value;
            } else {
                error = "line " + std::to_string(line_number) + ": unknown [package] key '" + key + "'";
                return std::nullopt;
            }
        } else if (section == "build" || section == "project") {
            if (key == "main") {
                manifest.main_source = *value;
            } else if (key == "source") {
                manifest.source_root = *value;
            } else if (key == "output") {
                manifest.output = *value;
            } else if (key == "library") {
                if (*value == "true") {
                    manifest.library = true;
                } else if (*value == "false") {
                    manifest.library = false;
                } else {
                    error = "line " + std::to_string(line_number) +
                            ": build.library must be \"true\" or \"false\"";
                    return std::nullopt;
                }
            } else {
                error = "line " + std::to_string(line_number) + ": unknown [" + section + "] key '" +
                        key + "'";
                return std::nullopt;
            }
        } else {
            error = "line " + std::to_string(line_number) + ": key '" + key +
                    "' appears before any section";
            return std::nullopt;
        }
    }
    if (manifest.main_source.empty() && !manifest.library) {
        error = "project manifest must define build.main (or set build.library = true)";
        return std::nullopt;
    }
    return manifest;
}

} // namespace vela
