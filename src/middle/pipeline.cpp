#include "middle/pipeline.hpp"

#include "front/lexer.hpp"
#include "front/parser.hpp"
#include "front/sema.hpp"
#include "middle/bytecode_compiler.hpp"

#include <utility>

namespace vela {

CompiledProgram compile_program(const SourceManager& sources, FileId file,
                                DiagnosticBag& diagnostics, bool require_main) {
    CompiledProgram result;
    if (!sources.has(file)) {
        diagnostics.error("I001", Span{}, "internal error: invalid source file id");
        return result;
    }

    const SourceFile& source = sources.get(file);
    Lexer lexer(file, source.text, diagnostics);
    std::vector<Token> tokens = lexer.tokenize();
    if (diagnostics.has_errors()) {
        return result;
    }

    Parser parser(tokens, diagnostics);
    Program ast = parser.parse_program();
    if (diagnostics.has_errors()) {
        return result;
    }

    TypeChecker checker(sources, diagnostics);
    std::optional<HirProgram> hir = checker.check(ast, require_main);
    if (!hir || diagnostics.has_errors()) {
        return result;
    }

    BytecodeCompiler compiler(sources);
    std::optional<BytecodeProgram> bytecode = compiler.compile(*hir);
    if (!bytecode) {
        diagnostics.error("I002", Span{}, "internal error: bytecode generation failed");
        return result;
    }

    result.hir = std::move(*hir);
    result.bytecode = std::move(*bytecode);
    return result;
}

} // namespace vela
