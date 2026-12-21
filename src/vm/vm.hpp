#pragma once

#include "ir/bytecode.hpp"
#include "ir/value.hpp"

#include <cstdint>
#include <expected>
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

// Stack-based bytecode interpreter. Safe on malformed bytecode: all indices
// and stack depths are checked and violations become RuntimeError (R090).
class Vm {
public:
    Vm(const BytecodeProgram& program, std::ostream& out);

    std::expected<void, RuntimeError> run();

private:
    struct Frame {
        std::size_t function_index = 0;
        std::size_t ip = 0;
        std::size_t base = 0;
    };

    RuntimeError make_error(const std::string& code, const std::string& message,
                            std::uint32_t top_offset) const;
    std::unexpected<RuntimeError> fail(const std::string& code, const std::string& message,
                                      std::uint32_t top_offset) const;

    const BytecodeProgram& program_;
    std::ostream& out_;
    std::vector<Value> stack_;
    std::vector<Frame> frames_;
};

} // namespace vela
