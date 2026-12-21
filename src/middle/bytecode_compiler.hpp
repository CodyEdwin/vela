#pragma once

#include "common/source.hpp"
#include "ir/bytecode.hpp"
#include "ir/hir.hpp"

#include <optional>
#include <string>
#include <unordered_map>

namespace vela {

// Lowers checked HIR to stack-machine bytecode. Expects a valid HIR program
// (no Error types); the caller only invokes it when sema succeeded.
class BytecodeCompiler {
public:
    // The SourceManager is accepted for future debug-info work; lowering
    // itself only needs HIR spans.
    explicit BytecodeCompiler(const SourceManager& sources);

    std::optional<BytecodeProgram> compile(const HirProgram& program);

private:
    std::uint32_t offset_of(Span span) const;
    int add_constant(FunctionBytecode& out, const ConstantValue& value);
    void emit(FunctionBytecode& out, OpCode op, std::int32_t a, std::int32_t b, std::uint32_t offset);
    std::size_t emit_jump(FunctionBytecode& out, OpCode op, std::uint32_t offset);
    void patch_jump(FunctionBytecode& out, std::size_t index, std::size_t target);
    void push_default_value(FunctionBytecode& out, Type type, std::uint32_t offset);

    void compile_function(const HirFunction& function, FunctionBytecode& out);
    void compile_stmts(const std::vector<HirStmtPtr>& statements, FunctionBytecode& out);
    void compile_stmt(const HirStmt& stmt, FunctionBytecode& out);
    void compile_expr(const HirExpr& expr, FunctionBytecode& out);
    void compile_binary(const HirBinary& binary, FunctionBytecode& out);
    void compile_call(const HirCall& call, FunctionBytecode& out);
    void compile_match(const HirMatch& match, FunctionBytecode& out);

    struct LoopContext {
        std::vector<std::size_t> break_jumps;
        std::vector<std::size_t> continue_jumps;
    };
    std::vector<LoopContext> loops_;
    const HirProgram* hir_ = nullptr;
    std::unordered_map<std::string, int> selectors_;
};

} // namespace vela
