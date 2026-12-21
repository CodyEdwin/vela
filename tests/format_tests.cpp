#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/archive.hpp"
#include "format/bytecode_codec.hpp"
#include "format/manifest.hpp"
#include "middle/pipeline.hpp"
#include "vm/vm.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace vela;
using namespace vela_test;

namespace {

std::string make_temp_path(const std::string& suffix) {
    static int counter = 0;
    ++counter;
    return (std::filesystem::temp_directory_path() /
            ("vela-test-" + std::to_string(counter) + suffix))
        .string();
}

void append_u32_le(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFFU));
    out.push_back(static_cast<char>((value >> 8) & 0xFFU));
    out.push_back(static_cast<char>((value >> 16) & 0xFFU));
    out.push_back(static_cast<char>((value >> 24) & 0xFFU));
}

} // namespace

TEST_CASE(format_archive_round_trip_and_validation) {
    Archive archive;
    archive.add("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\r\n\r\n");
    archive.add("sources/com/example/Main.vela", "package com.example;\nVoid main() {}\n");
    archive.add("data/empty.bin", "");
    CHECK(archive.find("data/empty.bin") != nullptr);
    CHECK(archive.find("missing") == nullptr);

    archive.set("data/empty.bin", "updated");
    CHECK_EQ(archive.find("data/empty.bin")->data, std::string("updated"));

    std::string bytes;
    std::string error;
    CHECK(archive.serialize(bytes, error));
    CHECK(error.empty());
    CHECK(bytes.size() > 22U);
    CHECK_EQ(bytes.substr(0, 4), std::string("PK\x03\x04", 4));

    std::string second_bytes;
    CHECK(archive.serialize(second_bytes, error));
    CHECK_EQ(bytes, second_bytes); // deterministic output (fixed timestamps/order)

    std::optional<Archive> parsed = Archive::parse(bytes, error);
    CHECK(parsed.has_value());
    if (parsed) {
        CHECK_EQ(parsed->entries().size(), 3U);
        CHECK_EQ(parsed->entries()[0].name, std::string("META-INF/MANIFEST.MF"));
        CHECK_EQ(parsed->find("sources/com/example/Main.vela")->data,
                 std::string("package com.example;\nVoid main() {}\n"));
        CHECK_EQ(parsed->find("data/empty.bin")->data, std::string("updated"));
    }

    // Corruption, truncation, and garbage input are rejected with errors.
    {
        std::string corrupted = bytes;
        const std::size_t data_pos = corrupted.find("updated");
        CHECK(data_pos != std::string::npos);
        corrupted[data_pos] = 'x';
        std::string corrupt_error;
        CHECK(!Archive::parse(corrupted, corrupt_error).has_value());
        CHECK(corrupt_error.find("CRC mismatch") != std::string::npos);
    }
    {
        std::string truncated = bytes.substr(0, bytes.size() - 5);
        std::string truncated_error;
        CHECK(!Archive::parse(truncated, truncated_error).has_value());
        CHECK(!truncated_error.empty());
    }
    {
        std::string garbage = "not a zip archive at all";
        std::string garbage_error;
        CHECK(!Archive::parse(garbage, garbage_error).has_value());
        CHECK(!garbage_error.empty());
    }
    {
        std::string bad_method = bytes;
        // Central directory method field: find central signature and patch it.
        for (std::size_t i = 0; i + 4 <= bad_method.size(); ++i) {
            if (bad_method.compare(i, 4, "PK\x01\x02", 4) == 0) {
                bad_method[i + 10] = 8; // deflate
                break;
            }
        }
        std::string method_error;
        CHECK(!Archive::parse(bad_method, method_error).has_value());
        CHECK(method_error.find("compressed") != std::string::npos);
    }
    {
        Archive duplicate;
        duplicate.add("same.txt", "a");
        duplicate.add("same.txt", "b");
        std::string duplicate_bytes;
        std::string duplicate_error;
        CHECK(!duplicate.serialize(duplicate_bytes, duplicate_error));
        CHECK(duplicate_error.find("duplicate") != std::string::npos);
    }

    const std::string path = make_temp_path(".vpk");
    CHECK(archive.write_file(path, error));
    std::optional<Archive> from_file = Archive::read_file(path, error);
    CHECK(from_file.has_value());
    if (from_file) {
        CHECK_EQ(from_file->entries().size(), 3U);
    }
    std::filesystem::remove(path);
    std::string missing_error;
    CHECK(!Archive::read_file(path, missing_error).has_value());
    CHECK(!missing_error.empty());
}

TEST_CASE(format_bytecode_codec_round_trip_and_execution) {
    const std::string source =
        "enum Color {\n"
        "    Red,\n"
        "    Blue,\n"
        "}\n"
        "record Pair(Int a, Int b);\n"
        "class Base(final String name) {\n"
        "    String show() { return \"base:{name}\"; }\n"
        "}\n"
        "class Child(String name) extends Base(name) {\n"
        "    String show() { return \"child:{name}\"; }\n"
        "}\n"
        "String? maybe(Bool flag) {\n"
        "    if (flag) {\n"
        "        return null;\n"
        "    }\n"
        "    return \"ok\";\n"
        "}\n"
        "Void main() {\n"
        "    Color c = Color.Blue;\n"
        "    println(c);\n"
        "    Pair p = Pair(1, 2);\n"
        "    println(p == Pair(1, 2));\n"
        "    Base b = Child(\"v\");\n"
        "    println(b.show());\n"
        "    String? s = maybe(true);\n"
        "    println(s == null);\n"
        "    println(maybe(false)!);\n"
        "    List<Int> xs = [1, 2, 3];\n"
        "    for (Int i in 0..3) {\n"
        "        println(xs[i]);\n"
        "    }\n"
        "}\n";
    SourceManager sources;
    const FileId file = sources.add("prog.vela", source);
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }

    CompiledArtifact artifact;
    artifact.program = *compiled.bytecode;
    for (std::size_t id = 0; id < sources.size(); ++id) {
        const SourceFile& source_file = sources.get(static_cast<FileId>(id));
        artifact.sources.push_back(SourceSnapshot{source_file.name, source_file.text});
    }

    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    CHECK(error.empty());
    CHECK(encoded.size() > 16U);
    CHECK_EQ(encoded.substr(0, 4), std::string("VELC"));

    std::optional<CompiledArtifact> decoded = decode_artifact(encoded, error);
    CHECK(decoded.has_value());
    if (!decoded) {
        return;
    }
    CHECK_EQ(decoded->program.functions.size(), artifact.program.functions.size());
    CHECK_EQ(decoded->program.classes.size(), artifact.program.classes.size());
    CHECK_EQ(decoded->program.enums.size(), artifact.program.enums.size());
    CHECK_EQ(decoded->program.selectors, artifact.program.selectors);
    CHECK_EQ(decoded->program.main_index, artifact.program.main_index);
    CHECK_EQ(decoded->sources.size(), 1U);
    CHECK_EQ(decoded->sources[0].text, sources.get(file).text);

    SourceManager runtime_sources;
    for (const SourceSnapshot& snapshot : decoded->sources) {
        (void)runtime_sources.add(snapshot.name, snapshot.text);
    }
    std::ostringstream output;
    Vm vm(decoded->program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    CHECK_EQ(output.str(),
             std::string("Color.Blue\n"
                         "true\n"
                         "child:v\n"
                         "true\n"
                         "ok\n"
                         "1\n"
                         "2\n"
                         "3\n"));

    // Corrupt/truncated artifacts never decode successfully.
    {
        std::string bad_magic = encoded;
        bad_magic[0] = 'X';
        std::string bad_error;
        CHECK(!decode_artifact(bad_magic, bad_error).has_value());
        CHECK(bad_error.find("magic") != std::string::npos);
    }
    {
        std::string bad_version = encoded;
        bad_version[4] = 99;
        std::string bad_error;
        CHECK(!decode_artifact(bad_version, bad_error).has_value());
        CHECK(bad_error.find("version") != std::string::npos);
    }
    {
        std::string trailing = encoded + "extra";
        std::string trailing_error;
        CHECK(!decode_artifact(trailing, trailing_error).has_value());
        CHECK(trailing_error.find("trailing") != std::string::npos);
    }
    {
        const std::size_t step = std::max<std::size_t>(1, encoded.size() / 23);
        bool all_failed = true;
        for (std::size_t length = 0; length < encoded.size(); length += step) {
            std::string truncated_error;
            if (decode_artifact(std::string_view(encoded).substr(0, length), truncated_error)) {
                all_failed = false;
            }
        }
        std::string final_error;
        if (decode_artifact(std::string_view(encoded).substr(0, encoded.size() - 1), final_error)) {
            all_failed = false;
        }
        CHECK(all_failed);
    }
    {
        std::string huge;
        huge += "VELC";
        append_u32_le(huge, 1);
        append_u32_le(huge, 0xFFFFFFFFU);
        std::string huge_error;
        CHECK(!decode_artifact(huge, huge_error).has_value());
        CHECK(!huge_error.empty());
    }
}

TEST_CASE(format_archive_manifest_round_trip_and_errors) {
    ArchiveManifest manifest;
    manifest.vela_version = "0.10.0-dev";
    manifest.package_name = "com.example.app";
    manifest.package_version = "1.2.3";
    manifest.main_function = "com.example.app.main";
    const std::string text = serialize_manifest(manifest);
    CHECK(text.find("Manifest-Version: 1.0\r\n") == 0);
    CHECK(text.find("Main-Function: com.example.app.main\r\n") != std::string::npos);

    std::string error;
    std::optional<ArchiveManifest> parsed = parse_manifest(text, error);
    CHECK(parsed.has_value());
    if (parsed) {
        CHECK_EQ(parsed->vela_version, manifest.vela_version);
        CHECK_EQ(parsed->package_name, manifest.package_name);
        CHECK_EQ(parsed->package_version, manifest.package_version);
        CHECK_EQ(parsed->main_function, manifest.main_function);
    }

    ArchiveManifest library;
    library.vela_version = "0.10.0-dev";
    library.package_name = "com.example.lib";
    library.package_version = "0.1.0";
    const std::string library_text = serialize_manifest(library);
    CHECK(library_text.find("Main-Function") == std::string::npos);
    CHECK(parse_manifest(library_text, error).has_value());

    const auto fails = [](const std::string& content, const std::string& needle) {
        std::string local_error;
        const bool failed = !parse_manifest(content, local_error).has_value();
        return failed && (needle.empty() || local_error.find(needle) != std::string::npos);
    };
    CHECK(fails("Manifest-Version 1.0\r\n\r\n", "missing ':'"));
    CHECK(fails("Manifest-Version: 1.0\r\nManifest-Version: 1.0\r\n\r\n", "duplicate"));
    CHECK(fails("Vela-Version: 0.10.0\r\n\r\n", "Manifest-Version"));
    CHECK(fails("Manifest-Version: 2.0\r\n\r\n", "unsupported"));
}

TEST_CASE(format_project_manifest_parsing) {
    const std::string valid =
        "# project\n"
        "[package]\n"
        "name = \"com.example.app\"\n"
        "version = \"1.2.3\" # release version\n"
        "\n"
        "[build]\n"
        "main = \"src/com/example/app/Main.vela\"\n"
        "source = \"src\"\n"
        "output = \"app.vpk\"\n"
        "library = false\n";
    std::string error;
    std::optional<ProjectManifest> parsed = parse_project_manifest(valid, error);
    CHECK(parsed.has_value());
    if (parsed) {
        CHECK_EQ(parsed->package_name, std::string("com.example.app"));
        CHECK_EQ(parsed->package_version, std::string("1.2.3"));
        CHECK_EQ(parsed->main_source, std::string("src/com/example/app/Main.vela"));
        CHECK_EQ(parsed->source_root, std::string("src"));
        CHECK_EQ(parsed->output, std::string("app.vpk"));
        CHECK(!parsed->library);
    }

    const std::string library =
        "[package]\n"
        "name = \"com.example.lib\"\n"
        "[build]\n"
        "source = \"src\"\n"
        "library = true\n";
    std::optional<ProjectManifest> lib_manifest = parse_project_manifest(library, error);
    CHECK(lib_manifest.has_value());
    if (lib_manifest) {
        CHECK(lib_manifest->library);
        CHECK(lib_manifest->main_source.empty());
    }

    const auto fails = [](const std::string& content, const std::string& needle) {
        std::string local_error;
        const bool failed = !parse_project_manifest(content, local_error).has_value();
        return failed && (needle.empty() || local_error.find(needle) != std::string::npos);
    };
    CHECK(fails("[package]\nname = app\n", "quoted string"));
    CHECK(fails("[unknown]\nname = \"x\"\n", "unknown section"));
    CHECK(fails("[package]\nname = \"x\"\nlicense = \"MIT\"\n[build]\nmain = \"x.vela\"\n", "unknown [package] key"));
    CHECK(fails("[package]\nname = \"x\"\n[build]\nsource = \"src\"\n", "build.main"));
    CHECK(fails("[package]\nname = \"x\"\n[build]\nmain = \"x.vela\"\nlibrary = maybe\n", "library"));
    CHECK(fails("name = \"x\"\n", "before any section"));
    CHECK(fails("[package]\nname = \"x\"\n[build]\nmain = \"x.vela\"\nbroken\n", "expected 'key"));
}
