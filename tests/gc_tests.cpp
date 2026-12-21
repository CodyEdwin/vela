#include "test_framework.hpp"
#include "test_helpers.hpp"

#include "middle/pipeline.hpp"
#include "vm/heap.hpp"
#include "vm/vm.hpp"

#include <sstream>
#include <string>

using namespace vela;
using namespace vela_test;

TEST_CASE(heap_collects_unreachable_strings) {
    Heap heap(64);
    StringObj* alive = heap.allocate_string("alive");
    StringObj* dead = heap.allocate_string("dead");
    (void)dead;
    CHECK_EQ(heap.object_count(), 2U);
    CHECK(heap.should_collect());

    Value root{alive};
    heap.collect([&](Heap& h) { h.mark(root); });

    CHECK_EQ(heap.object_count(), 1U);
    CHECK_EQ(heap.collections(), 1U);
    CHECK_EQ(alive->data, std::string("alive"));
}

TEST_CASE(heap_marks_nested_lists) {
    Heap heap(32);
    StringObj* item = heap.allocate_string("nested");
    ListObj* list = heap.allocate_list();
    list->items.push_back(Value{item});
    StringObj* dead = heap.allocate_string("garbage");
    (void)dead;

    Value root{list};
    heap.collect([&](Heap& h) { h.mark(root); });

    CHECK_EQ(heap.object_count(), 2U);
    CHECK_EQ(list->items.size(), 1U);
    CHECK_EQ(as_string(list->items[0])->data, std::string("nested"));
    CHECK_EQ(item->data, std::string("nested"));
}

TEST_CASE(heap_reset_clears_everything) {
    Heap heap(16);
    (void)heap.allocate_string("one");
    CHECK_EQ(heap.object_count(), 1U);
    heap.reset();
    CHECK_EQ(heap.object_count(), 0U);
    CHECK_EQ(heap.bytes_allocated(), 0U);
    CHECK_EQ(heap.collections(), 0U);
}

TEST_CASE(vm_collects_string_garbage_under_pressure) {
    SourceManager sources;
    const FileId file = sources.add("gc.vela",
        "Void main() {\n"
        "    Int i = 0;\n"
        "    while (i < 500) {\n"
        "        \"garbage\" + \"string\" + \"more\";\n"
        "        i = i + 1;\n"
        "    }\n"
        "    println(\"done\");\n"
        "}\n");
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    if (!compiled.ok()) {
        for (const Diagnostic& diagnostic : bag.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }

    std::ostringstream out;
    VmOptions options;
    options.gc_threshold = 128;
    Vm vm(*compiled.bytecode, out, options);
    auto result = vm.run();
    CHECK(result.has_value());
    CHECK_EQ(out.str(), std::string("done\n"));
    CHECK(vm.heap().collections() > 5U);
    CHECK(vm.heap().object_count() < 20U);
}

TEST_CASE(vm_preserves_live_strings_under_gc_pressure) {
    SourceManager sources;
    const FileId file = sources.add("gc_live.vela",
        "String repeat(String unit, Int count) {\n"
        "    String result = \"\";\n"
        "    Int i = 0;\n"
        "    while (i < count) {\n"
        "        result = result + unit;\n"
        "        i = i + 1;\n"
        "    }\n"
        "    return result;\n"
        "}\n"
        "Void main() {\n"
        "    String prefix = \"prefix:\";\n"
        "    String text = repeat(\"ab\", 100);\n"
        "    println(prefix + text);\n"
        "}\n");
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }

    std::ostringstream out;
    VmOptions options;
    options.gc_threshold = 64;
    Vm vm(*compiled.bytecode, out, options);
    auto result = vm.run();
    CHECK(result.has_value());
    CHECK(vm.heap().collections() > 5U);

    std::string expected = "prefix:";
    for (int i = 0; i < 100; ++i) {
        expected += "ab";
    }
    expected += "\n";
    CHECK_EQ(out.str(), expected);
}

TEST_CASE(vm_gc_keeps_lists_and_nested_items_alive_under_pressure) {
    SourceManager sources;
    const FileId file = sources.add("gc_lists.vela",
        "List<List<Int>> build(Int count) {\n"
        "    List<List<Int>> outer = [];\n"
        "    Int i = 0;\n"
        "    while (i < count) {\n"
        "        List<Int> inner = [];\n"
        "        push(inner, i);\n"
        "        push(inner, i * 2);\n"
        "        push(outer, inner);\n"
        "        i = i + 1;\n"
        "    }\n"
        "    return outer;\n"
        "}\n"
        "Void main() {\n"
        "    List<List<Int>> data = build(100);\n"
        "    for (List<Int> row in data) {\n"
        "        if (len(row) != 2) {\n"
        "            println(\"bad length\");\n"
        "        }\n"
        "        if (row[1] != row[0] * 2) {\n"
        "            println(\"bad value\");\n"
        "        }\n"
        "    }\n"
        "    println(len(data));\n"
        "    println(data[99]);\n"
        "}\n");
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }

    std::ostringstream out;
    VmOptions options;
    options.gc_threshold = 64;
    Vm vm(*compiled.bytecode, out, options);
    auto result = vm.run();
    CHECK(result.has_value());
    CHECK_EQ(out.str(), std::string("100\n[99, 198]\n"));
    CHECK(vm.heap().collections() > 0U);
    CHECK(vm.heap().object_count() >= 101U);
}

TEST_CASE(vm_gc_keeps_instances_and_their_fields_alive) {
    SourceManager sources;
    const FileId file = sources.add("gc_instances.vela",
        "class Box(final String label, Int count) {\n"
        "    final List<String> tags = [];\n"
        "    Void add_tag(String tag) {\n"
        "        push(tags, tag);\n"
        "    }\n"
        "    String describe() {\n"
        "        return \"{label}:{count}:{tags}\";\n"
        "    }\n"
        "}\n"
        "List<Box> build(Int count) {\n"
        "    List<Box> boxes = [];\n"
        "    Int i = 0;\n"
        "    while (i < count) {\n"
        "        Box box = Box(\"box-{i}\", i);\n"
        "        box.add_tag(\"tag-{i}\");\n"
        "        push(boxes, box);\n"
        "        i = i + 1;\n"
        "    }\n"
        "    return boxes;\n"
        "}\n"
        "Void main() {\n"
        "    List<Box> boxes = build(100);\n"
        "    for (Box box in boxes) {\n"
        "        box.count = box.count + 1;\n"
        "    }\n"
        "    println(len(boxes));\n"
        "    println(boxes[0].describe());\n"
        "    println(boxes[99].describe());\n"
        "}\n");
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    if (!compiled.ok()) {
        for (const Diagnostic& diagnostic : bag.all()) {
            std::cerr << "      " << diagnostic.code << ": " << diagnostic.message << "\n";
        }
    }
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }

    std::ostringstream out;
    VmOptions options;
    options.gc_threshold = 64;
    Vm vm(*compiled.bytecode, out, options);
    auto result = vm.run();
    CHECK(result.has_value());
    CHECK_EQ(out.str(), std::string("100\nbox-0:1:[tag-0]\nbox-99:100:[tag-99]\n"));
    CHECK(vm.heap().collections() > 0U);
}

TEST_CASE(vm_can_run_twice_with_fresh_heap_state) {
    SourceManager sources;
    const FileId file = sources.add("rerun.vela",
        "String greet(String name) {\n"
        "    return \"hi \" + name;\n"
        "}\n"
        "Void main() {\n"
        "    println(greet(\"Vela\"));\n"
        "}\n");
    DiagnosticBag bag;
    CompiledProgram compiled = compile_program(sources, file, bag, true);
    CHECK(compiled.ok());
    if (!compiled.ok()) {
        return;
    }

    std::ostringstream out;
    VmOptions options;
    options.gc_threshold = 32;
    Vm vm(*compiled.bytecode, out, options);
    CHECK(vm.run().has_value());
    const std::size_t objects_after_first = vm.heap().object_count();
    CHECK(vm.run().has_value());
    CHECK_EQ(out.str(), std::string("hi Vela\nhi Vela\n"));
    CHECK_EQ(vm.heap().object_count(), objects_after_first);
}
