#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace vela {

// Headers stored in META-INF/MANIFEST.MF inside a .vpk archive.
struct ArchiveManifest {
    std::string manifest_version = "1.0";
    std::string vela_version;
    std::string package_name;
    std::string package_version;
    std::string main_function; // qualified internal entry name, e.g. com.example.app.main
};

std::string serialize_manifest(const ArchiveManifest& manifest);
std::optional<ArchiveManifest> parse_manifest(std::string_view text, std::string& error);

// Minimal vela.toml project descriptor.
struct ProjectManifest {
    std::string package_name;
    std::string package_version;
    std::string main_source;  // relative to the manifest directory
    std::string source_root;  // optional; relative to the manifest directory
    std::string output;       // optional; relative to the manifest directory
    bool library = false;     // build without an entry point
};

std::optional<ProjectManifest> parse_project_manifest(std::string_view text, std::string& error);

} // namespace vela
