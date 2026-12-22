#include "middle/project.hpp"

#include "format/archive.hpp"

#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "middle/packages.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vela {

namespace {

namespace fs = std::filesystem;

std::optional<std::string> read_file(const fs::path& path, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = std::strerror(errno);
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (input.bad()) {
        error = std::strerror(errno);
        return std::nullopt;
    }
    return buffer.str();
}

std::string package_path(const std::string& package) {
    std::string path;
    for (char ch : package) {
        path.push_back(ch == '.' ? '/' : ch);
    }
    return path;
}

std::string normalized_key(const fs::path& path) {
    std::error_code ec;
    fs::path canonical = fs::weakly_canonical(path, ec);
    if (!ec) {
        return canonical.generic_string();
    }
    return path.lexically_normal().generic_string();
}

class ProjectLoader {
public:
    ProjectLoader(SourceManager& sources, DiagnosticBag& diagnostics)
        : sources_(sources), diagnostics_(diagnostics) {}

    ProjectResult run(const ProjectOptions& options) {
        ProjectResult result;
        initialize_stdlib_root();

        if (options.library_scan && options.entry_path.empty()) {
            if (!initialize_library_roots(options)) {
                if (io_failed_) {
                    result.io_error = true;
                    result.io_message = io_message_;
                }
                return result;
            }
            if (load_failed_ || diagnostics_.has_errors()) {
                return result;
            }
            if (units_.empty()) {
                diagnostics_.error("M001", Span{},
                                   "no .vela source files found in library source roots");
                return result;
            }
            entry_unit_ = 0;
        } else {
            std::string read_error;
            const fs::path entry_path(options.entry_path);
            std::optional<std::string> text = read_file(entry_path, read_error);
            if (!text) {
                result.io_error = true;
                result.io_message = read_error;
                return result;
            }

            const std::string display_name = options.entry_display_name.empty()
                                                 ? options.entry_path
                                                 : options.entry_display_name;
            if (!add_unit(normalized_key(entry_path), display_name,
                          entry_path.filename().string(), *text, std::nullopt)) {
                return result;
            }
            entry_unit_ = 0;

            initialize_roots(options, entry_path);
        }

        std::size_t processed = 0;
        while (processed < queue_.size()) {
            if (load_failed_ || diagnostics_.has_errors()) {
                break;
            }
            const std::size_t unit_index = queue_[processed++];
            const std::string package = units_[unit_index].program.package
                                            ? units_[unit_index].program.package->name
                                            : "";
            if (!package.empty()) {
                if (!ensure_package_loaded(package)) {
                    if (io_failed_) {
                        result.io_error = true;
                        result.io_message = io_message_;
                        return result;
                    }
                    break;
                }
            }
            // ensure_package_loaded() may append to units_ and reallocate it,
            // so copy the import list before loading further packages.
            const std::vector<ImportDecl> imports = units_[unit_index].program.imports;
            for (const ImportDecl& import : imports) {
                if (import.segments.empty()) {
                    continue;
                }
                std::size_t count = import.segments.size() - (import.wildcard ? 0 : 1);
                std::string imported_package;
                for (std::size_t i = 0; i < count; ++i) {
                    if (i != 0) {
                        imported_package += ".";
                    }
                    imported_package += import.segments[i];
                }
                if (!imported_package.empty()) {
                    if (!ensure_package_loaded(imported_package)) {
                        if (io_failed_) {
                            result.io_error = true;
                            result.io_message = io_message_;
                            return result;
                        }
                        break;
                    }
                }
            }
        }

        if (result.io_error || load_failed_ || diagnostics_.has_errors()) {
            return result;
        }

        result.compiled =
            compile_units(sources_, units_, entry_unit_, diagnostics_, options.require_main);
        if (!result.compiled.ok()) {
            return result;
        }
        for (std::size_t i = 0; i < units_.size(); ++i) {
            LoadedSourceInfo info;
            info.file = units_[i].file;
            info.package =
                units_[i].program.package ? units_[i].program.package->name : "";
            info.file_name = unit_file_names_[i];
            result.loaded_sources.push_back(std::move(info));
        }
        result.entry_package = units_[entry_unit_].program.package
                                   ? units_[entry_unit_].program.package->name
                                   : "";
        result.entry_main_name =
            result.entry_package.empty() ? "main" : result.entry_package + ".main";
        return result;
    }

private:
    void initialize_stdlib_root() {
        std::error_code ec;
        if (const char* env = std::getenv("VELA_STDLIB"); env != nullptr && *env != '\0') {
            const fs::path path(env);
            if (fs::is_directory(path, ec)) {
                stdlib_root_ = path;
                return;
            }
        }
#ifdef VELA_STDLIB_DIR
        {
            const fs::path path(VELA_STDLIB_DIR);
            if (fs::is_directory(path, ec)) {
                stdlib_root_ = path;
                return;
            }
        }
#endif
        const fs::path fallback("stdlib");
        if (fs::is_directory(fallback, ec)) {
            stdlib_root_ = fallback;
        }
    }

    void initialize_roots(const ProjectOptions& options, const fs::path& entry_path) {
        for (const std::string& entry : options.classpath) {
            std::error_code ec;
            const fs::path path(entry);
            if (fs::is_directory(path, ec)) {
                add_root(path);
            } else if (fs::is_regular_file(path, ec) && entry.size() >= 4 &&
                       entry.compare(entry.size() - 4, 4, ".vpk") == 0) {
                archives_.push_back(path);
            }
        }

        const Program& entry_program = units_[entry_unit_].program;
        if (entry_program.package && !entry_program.package->parts.empty()) {
            fs::path walk = entry_path.parent_path();
            if (walk.empty()) {
                walk = ".";
            }
            bool matches = true;
            for (auto part = entry_program.package->parts.rbegin();
                 part != entry_program.package->parts.rend(); ++part) {
                if (walk.filename() != *part) {
                    matches = false;
                    break;
                }
                walk = walk.parent_path();
            }
            if (matches) {
                add_root(walk.empty() ? fs::path(".") : walk);
            }
        }
        fs::path entry_parent = entry_path.parent_path();
        add_root(entry_parent.empty() ? fs::path(".") : entry_parent);
    }

    bool initialize_library_roots(const ProjectOptions& options) {
        for (const std::string& entry : options.classpath) {
            std::error_code ec;
            const fs::path path(entry);
            if (!fs::is_directory(path, ec)) {
                continue;
            }
            add_root(path);
            std::vector<fs::path> files;
            fs::recursive_directory_iterator it(
                path, fs::directory_options::skip_permission_denied, ec);
            const fs::recursive_directory_iterator end;
            for (; !ec && it != end; it.increment(ec)) {
                const fs::directory_entry& entry_info = *it;
                if (entry_info.is_regular_file(ec) && entry_info.path().extension() == ".vela") {
                    files.push_back(entry_info.path());
                }
            }
            std::sort(files.begin(), files.end());
            for (const fs::path& file : files) {
                if (!load_file(file, std::nullopt)) {
                    return false;
                }
                if (diagnostics_.has_errors()) {
                    load_failed_ = true;
                    return false;
                }
            }
        }
        return true;
    }

    void add_root(const fs::path& path) {
        const std::string key = normalized_key(path);
        if (root_keys_.insert(key).second) {
            roots_.push_back(path);
        }
    }

    bool add_unit(const std::string& key, const std::string& display_name,
                  const std::string& file_name, const std::string& text,
                  const std::optional<std::string>& expected_package) {
        if (by_path_.find(key) != by_path_.end()) {
            return true;
        }
        const FileId file = sources_.add(display_name, text);
        Lexer lexer(file, sources_.get(file).text, diagnostics_);
        std::vector<Token> tokens = lexer.tokenize();
        if (diagnostics_.has_errors()) {
            load_failed_ = true;
            return false;
        }
        Parser parser(tokens, diagnostics_);
        Program program = parser.parse_program();
        if (diagnostics_.has_errors()) {
            load_failed_ = true;
            return false;
        }
        if (expected_package) {
            if (!program.package) {
                diagnostics_.error(
                    "M003", Span{},
                    "file '" + display_name + "' is in package directory '" + *expected_package +
                        "' but has no package declaration");
                load_failed_ = true;
                return false;
            }
            if (program.package->name != *expected_package) {
                diagnostics_.error(
                    "M003", program.package->span,
                    "package declaration '" + program.package->name +
                        "' does not match package directory '" + *expected_package + "' for file '" +
                        display_name + "'");
                load_failed_ = true;
                return false;
            }
        }
        by_path_.emplace(key, units_.size());
        units_.push_back(CompilationUnit{file, std::move(program)});
        unit_file_names_.push_back(file_name);
        queue_.push_back(units_.size() - 1);
        return true;
    }

    bool load_file(const fs::path& path, const std::optional<std::string>& expected_package) {
        const std::string key = normalized_key(path);
        if (by_path_.find(key) != by_path_.end()) {
            return true;
        }
        std::string read_error;
        std::optional<std::string> text = read_file(path, read_error);
        if (!text) {
            io_failed_ = true;
            io_message_ = "cannot read '" + path.generic_string() + "': " + read_error;
            return false;
        }
        return add_unit(normalized_key(path), path.generic_string(), path.filename().string(),
                        *text, expected_package);
    }

    bool ensure_package_loaded(const std::string& package) {
        if (!attempted_packages_.insert(package).second) {
            return true;
        }
        const std::string relative = package_path(package);
        bool found_in_user_roots = false;
        for (const fs::path& root : roots_) {
            std::error_code ec;
            const fs::path directory = root / relative;
            if (!fs::is_directory(directory, ec)) {
                continue;
            }
            std::vector<fs::path> files;
            for (fs::directory_iterator it(directory, ec), end; !ec && it != end;
                 it.increment(ec)) {
                const fs::directory_entry& entry = *it;
                if (entry.is_regular_file(ec) && entry.path().extension() == ".vela") {
                    files.push_back(entry.path());
                }
            }
            if (!files.empty()) {
                found_in_user_roots = true;
            }
            std::sort(files.begin(), files.end());
            for (const fs::path& file : files) {
                if (!load_file(file, package)) {
                    return false;
                }
                if (diagnostics_.has_errors()) {
                    load_failed_ = true;
                    return false;
                }
            }
        }
        const std::string prefix = "sources/" + package_path(package) + "/";
        for (const fs::path& archive_path : archives_) {
            const std::string archive_key = "archive:" + normalized_key(archive_path);
            auto cached = archive_cache_.find(archive_key);
            if (cached == archive_cache_.end()) {
                std::string archive_error;
                std::optional<Archive> archive = Archive::read_file(archive_path.generic_string(),
                                                                    archive_error);
                if (!archive) {
                    diagnostics_.error("M004", Span{},
                                       "cannot read archive '" + archive_path.generic_string() +
                                           "': " + archive_error);
                    load_failed_ = true;
                    return false;
                }
                cached = archive_cache_.emplace(archive_key, std::move(*archive)).first;
            }
            std::vector<const ArchiveEntry*> entries;
            for (const ArchiveEntry& entry : cached->second.entries()) {
                if (entry.name.size() <= prefix.size() ||
                    entry.name.compare(0, prefix.size(), prefix) != 0) {
                    continue;
                }
                const std::string rest = entry.name.substr(prefix.size());
                if (rest.find('/') != std::string::npos ||
                    rest.size() < 5 ||
                    rest.compare(rest.size() - 5, 5, ".vela") != 0) {
                    continue;
                }
                entries.push_back(&entry);
            }
            std::sort(entries.begin(), entries.end(),
                      [](const ArchiveEntry* a, const ArchiveEntry* b) {
                          return a->name < b->name;
                      });
            if (!entries.empty()) {
                found_in_user_roots = true;
            }
            for (const ArchiveEntry* entry : entries) {
                const std::string rest = entry->name.substr(prefix.size());
                const std::string unit_key = "vpk:" + archive_key + "!" + entry->name;
                if (!add_unit(unit_key, archive_path.generic_string() + "!/" + entry->name, rest,
                              entry->data, package)) {
                    return false;
                }
                if (diagnostics_.has_errors()) {
                    load_failed_ = true;
                    return false;
                }
            }
        }
        if (!found_in_user_roots && stdlib_root_ &&
            package.rfind("std.", 0) == 0) {
            std::error_code ec;
            const fs::path directory = *stdlib_root_ / relative;
            if (fs::is_directory(directory, ec)) {
                std::vector<fs::path> files;
                for (fs::directory_iterator it(directory, ec), end; !ec && it != end;
                     it.increment(ec)) {
                    const fs::directory_entry& entry = *it;
                    if (entry.is_regular_file(ec) && entry.path().extension() == ".vela") {
                        files.push_back(entry.path());
                    }
                }
                std::sort(files.begin(), files.end());
                for (const fs::path& file : files) {
                    if (!load_file(file, package)) {
                        return false;
                    }
                    if (diagnostics_.has_errors()) {
                        load_failed_ = true;
                        return false;
                    }
                }
            }
        }
        return true;
    }

    SourceManager& sources_;
    DiagnosticBag& diagnostics_;
    std::vector<CompilationUnit> units_;
    std::vector<std::string> unit_file_names_;
    std::size_t entry_unit_ = 0;
    std::vector<fs::path> roots_;
    std::vector<fs::path> archives_;
    std::optional<fs::path> stdlib_root_;
    std::unordered_map<std::string, Archive> archive_cache_;
    std::unordered_set<std::string> root_keys_;
    std::unordered_map<std::string, std::size_t> by_path_;
    std::deque<std::size_t> queue_;
    std::unordered_set<std::string> attempted_packages_;
    bool load_failed_ = false;
    bool io_failed_ = false;
    std::string io_message_;
};

} // namespace

ProjectResult compile_project(SourceManager& sources, const ProjectOptions& options,
                              DiagnosticBag& diagnostics) {
    ProjectLoader loader(sources, diagnostics);
    return loader.run(options);
}

} // namespace vela
