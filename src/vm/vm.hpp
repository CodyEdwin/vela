#pragma once

#include "ir/bytecode.hpp"
#include "ir/value.hpp"
#include "vm/heap.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace vela {

struct TraceFrame {
    std::string function;
    FileId file = 0;
    std::uint32_t offset = 0; // source byte offset of the active instruction
};

struct RuntimeError {
    std::string code;
    std::string message;
    std::vector<TraceFrame> trace; // innermost frame first
};

struct VmOptions {
    // Heap bytes that may be allocated before a collection is attempted. The
    // heap grows geometrically after each collection; tests set this low to
    // exercise collection during execution.
    std::size_t gc_threshold = 1024 * 1024;
};

// Stack-based bytecode interpreter. Safe on malformed bytecode: all indices
// and stack depths are checked and violations become RuntimeError (R090).
class Vm {
public:
    Vm(const BytecodeProgram& program, std::ostream& out, VmOptions options = {});

    std::expected<void, RuntimeError> run();

    // Exposed for tests and tooling; ownership stays with the VM.
    const Heap& heap() const { return heap_; }

private:
    struct Frame {
        std::size_t function_index = 0;
        std::size_t ip = 0;
        std::size_t base = 0;
    };

    std::optional<bool> value_matches_type(const Value& value, int kind, int target,
                                           std::string& error) const;
    RuntimeError make_error(const std::string& code, const std::string& message,
                            std::uint32_t top_offset) const;
    std::unexpected<RuntimeError> fail(const std::string& code, const std::string& message,
                                      std::uint32_t top_offset) const;
    void collect_garbage();

    const BytecodeProgram& program_;
    std::ostream& out_;
    VmOptions options_;
    Heap heap_;
    // Constant pools materialised into runtime values (strings become heap
    // objects). Every entry is a GC root.
    std::vector<std::vector<Value>> constants_;
    std::vector<Value> stack_;
    std::vector<Frame> frames_;
};

} // namespace vela
