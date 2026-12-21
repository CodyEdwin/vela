#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "format/archive.hpp"
#include "format/bytecode_codec.hpp"
#include "format/manifest.hpp"
#include "middle/pipeline.hpp"
#include "middle/project.hpp"
#include "vm/vm.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace vela;
using namespace vela_test;

namespace {

namespace fs = std::filesystem;

class TempProject {
public:
    TempProject() {
        static int counter = 0;
        ++counter;
        root_ = fs::temp_directory_path() / ("vela-packaging-test-" + std::to_string(counter));
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::create_directories(root_, ec);
    }

    ~TempProject() {
        std::error_code ec;
        fs::remove_all(root_, ec);
    }

    TempProject(const TempProject&) = delete;
    TempProject& operator=(const TempProject&) = delete;

    const fs::path& root() const { return root_; }

    fs::path write(const std::string& relative, const std::string& text) const {
        const fs::path path = root_ / relative;
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << text;
        output.close();
        return path;
    }

private:
    fs::path root_;
};

std::string run_program(const BytecodeProgram& program) {
    std::ostringstream output;
    Vm vm(program, output);
    auto run = vm.run();
    CHECK(run.has_value());
    return output.str();
}

} // namespace

TEST_CASE(packaging_compile_project_package_tree_and_siblings) {
    TempProject project;
    project.write("src/com/example/util/Math.vela",
                  "package com.example.util;\n"
                  "public Int add(Int a, Int b) {\n"
                  "    return a + b;\n"
                  "}\n");
    project.write("src/com/example/app/Extra.vela",
                  "package com.example.app;\n"
                  "class Info {\n"
                  "    String name() { return \"app\"; }\n"
                  "}\n"
                  "String banner(String text) {\n"
                  "    return \"[\" + text + \"]\";\n"
                  "}\n");
    const fs::path entry = project.write(
        "src/com/example/app/Main.vela",
        "package com.example.app;\n"
        "import com.example.util.add;\n"
        "Void main() {\n"
        "    Info info = Info();\n"
        "    println(banner(info.name()));\n"
        "    println(add(20, 22));\n"
        "}\n");

    SourceManager sources;
    DiagnosticBag diagnostics;
    ProjectOptions options;
    options.entry_path = entry.string();
    options.require_main = true;
    ProjectResult result = compile_project(sources, options, diagnostics);
    CHECK(!result.io_error);
    if (!result.compiled.ok()) {
        for (const Diagnostic& diagnostic : diagnostics.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled.ok());
    CHECK(!diagnostics.has_errors());
    CHECK_EQ(result.entry_package, std::string("com.example.app"));
    CHECK_EQ(result.entry_main_name, std::string("com.example.app.main"));
    CHECK_EQ(result.loaded_sources.size(), 3U);
    if (result.compiled.ok()) {
        CHECK_EQ(run_program(*result.compiled.bytecode),
                 std::string("[app]\n"
                             "42\n"));
    }
}

TEST_CASE(packaging_loader_package_mismatch_and_missing_packages) {
    {
        TempProject project;
        project.write("src/com/example/util/Bad.vela",
                      "package wrong.pkg;\n"
                      "Int add(Int a, Int b) { return a + b; }\n");
        const fs::path entry = project.write(
            "src/com/example/app/Main.vela",
            "package com.example.app;\n"
            "import com.example.util.add;\n"
            "Void main() {\n"
            "    println(add(1, 2));\n"
            "}\n");
        SourceManager sources;
        DiagnosticBag diagnostics;
        ProjectOptions options;
        options.entry_path = entry.string();
        ProjectResult result = compile_project(sources, options, diagnostics);
        CHECK(!result.compiled.ok());
        CHECK_EQ(count_code(diagnostics, "M003"), 1U);
        CHECK(any_message_contains(diagnostics,
                                   "package declaration 'wrong.pkg' does not match package directory 'com.example.util'"));
    }
    {
        TempProject project;
        const fs::path entry = project.write(
            "src/com/example/app/Main.vela",
            "package com.example.app;\n"
            "import missing.pkg.Thing;\n"
            "Void main() {\n"
            "}\n");
        SourceManager sources;
        DiagnosticBag diagnostics;
        ProjectOptions options;
        options.entry_path = entry.string();
        ProjectResult result = compile_project(sources, options, diagnostics);
        CHECK(!result.compiled.ok());
        CHECK_EQ(count_code(diagnostics, "M001"), 1U);
        CHECK(any_message_contains(diagnostics,
                                   "cannot import 'missing.pkg.Thing': unknown package 'missing.pkg'"));
    }
    {
        TempProject project;
        SourceManager sources;
        DiagnosticBag diagnostics;
        ProjectOptions options;
        options.classpath = {project.root().string()};
        options.require_main = false;
        options.library_scan = true;
        ProjectResult result = compile_project(sources, options, diagnostics);
        CHECK(!result.compiled.ok());
        CHECK_EQ(count_code(diagnostics, "M001"), 1U);
        CHECK(any_message_contains(diagnostics, "no .vela source files found in library source roots"));
    }
    {
        TempProject project;
        SourceManager sources;
        DiagnosticBag diagnostics;
        ProjectOptions options;
        options.entry_path = (project.root() / "does-not-exist.vela").string();
        ProjectResult result = compile_project(sources, options, diagnostics);
        CHECK(result.io_error);
        CHECK(!result.io_message.empty());
        CHECK(!result.compiled.ok());
    }
}

TEST_CASE(packaging_library_scan_compiles_all_packages_without_main) {
    TempProject project;
    project.write("lib/src/com/example/lib/Widget.vela",
                  "package com.example.lib;\n"
                  "class Widget(private Int id) {\n"
                  "    Int getId() { return id; }\n"
                  "}\n");
    project.write("lib/src/com/example/other/Util.vela",
                  "package com.example.other;\n"
                  "Int answer() { return 42; }\n");
    SourceManager sources;
    DiagnosticBag diagnostics;
    ProjectOptions options;
    options.classpath = {(project.root() / "lib" / "src").string()};
    options.require_main = false;
    options.library_scan = true;
    ProjectResult result = compile_project(sources, options, diagnostics);
    if (!result.compiled.ok()) {
        for (const Diagnostic& diagnostic : diagnostics.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(result.compiled.ok());
    CHECK(!diagnostics.has_errors());
    CHECK_EQ(result.loaded_sources.size(), 2U);
}

TEST_CASE(packaging_vpk_classpath_source_library_round_trip) {
    TempProject project;
    const fs::path library_source = project.write(
        "libsrc/com/example/lib/Widget.vela",
        "package com.example.lib;\n"
        "public class Widget(private Int id) {\n"
        "    Int getId() { return id; }\n"
        "}\n"
        "public Int doubleIt(Int value) {\n"
        "    return value * 2;\n"
        "}\n");

    // Compile the library package without main, then package it as a .vpk.
    SourceManager library_sources;
    DiagnosticBag library_diagnostics;
    ProjectOptions library_options;
    library_options.entry_path = library_source.string();
    library_options.require_main = false;
    ProjectResult library = compile_project(library_sources, library_options, library_diagnostics);
    CHECK(library.compiled.ok());
    if (!library.compiled.ok()) {
        return;
    }
    CompiledArtifact artifact;
    artifact.program = *library.compiled.bytecode;
    for (std::size_t id = 0; id < library_sources.size(); ++id) {
        const SourceFile& file = library_sources.get(static_cast<FileId>(id));
        artifact.sources.push_back(SourceSnapshot{file.name, file.text});
    }
    std::string encoded;
    std::string error;
    CHECK(encode_artifact(artifact, encoded, error));
    ArchiveManifest manifest;
    manifest.vela_version = "test";
    manifest.package_name = "com.example.lib";
    manifest.package_version = "0.5.0";
    Archive archive;
    archive.add("META-INF/MANIFEST.MF", serialize_manifest(manifest));
    archive.add("META-INF/vela/program.velc", encoded);
    for (const LoadedSourceInfo& info : library.loaded_sources) {
        if (!library_sources.has(info.file)) {
            continue;
        }
        std::string directory;
        for (char ch : info.package) {
            directory.push_back(ch == '.' ? '/' : ch);
        }
        archive.add("sources/" + directory + "/" + info.file_name,
                    library_sources.get(info.file).text);
    }
    const fs::path vpk_path = project.root() / "lib.vpk";
    CHECK(archive.write_file(vpk_path.string(), error));

    // Compile a consumer that imports the packaged library through -cp.
    const fs::path consumer = project.write(
        "consumer/Main.vela",
        "import com.example.lib.Widget;\n"
        "import com.example.lib.doubleIt;\n"
        "Void main() {\n"
        "    Widget w = Widget(21);\n"
        "    println(doubleIt(w.getId()));\n"
        "}\n");
    SourceManager consumer_sources;
    DiagnosticBag consumer_diagnostics;
    ProjectOptions consumer_options;
    consumer_options.entry_path = consumer.string();
    consumer_options.classpath = {vpk_path.string()};
    ProjectResult consumer_result =
        compile_project(consumer_sources, consumer_options, consumer_diagnostics);
    if (!consumer_result.compiled.ok()) {
        for (const Diagnostic& diagnostic : consumer_diagnostics.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(consumer_result.compiled.ok());
    if (consumer_result.compiled.ok()) {
        CHECK_EQ(run_program(*consumer_result.compiled.bytecode), std::string("42\n"));
    }
    CHECK(consumer_diagnostics.empty());
}

TEST_CASE(packaging_corrupt_classpath_archive_reports_m004) {
    TempProject project;
    const fs::path archive_path = project.write("broken.vpk", "this is not a zip archive");
    const fs::path entry = project.write(
        "Main.vela",
        "import com.example.lib.Widget;\n"
        "Void main() {\n"
        "}\n");
    SourceManager sources;
    DiagnosticBag diagnostics;
    ProjectOptions options;
    options.entry_path = entry.string();
    options.classpath = {archive_path.string()};
    ProjectResult result = compile_project(sources, options, diagnostics);
    CHECK(!result.compiled.ok());
    CHECK(count_code(diagnostics, "M004") >= 1U);
    CHECK(any_message_contains(diagnostics, "cannot read archive"));
}
