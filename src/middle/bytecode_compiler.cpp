#include "middle/bytecode_compiler.hpp"

#include <utility>

namespace vela {

BytecodeCompiler::BytecodeCompiler(const SourceManager&) {}

std::uint32_t BytecodeCompiler::offset_of(Span span) const {
    return span.valid ? span.begin : 0;
}

int BytecodeCompiler::add_constant(FunctionBytecode& out, const ConstantValue& value) {
    for (std::size_t i = 0; i < out.constants.size(); ++i) {
        if (constants_equal(out.constants[i], value)) {
            return static_cast<int>(i);
        }
    }
    out.constants.push_back(value);
    return static_cast<int>(out.constants.size() - 1);
}

void BytecodeCompiler::emit(FunctionBytecode& out, OpCode op, std::int32_t a, std::int32_t b,
                            std::uint32_t offset) {
    Instruction instruction;
    instruction.op = op;
    instruction.a = a;
    instruction.b = b;
    instruction.offset = offset;
    out.code.push_back(instruction);
}

std::size_t BytecodeCompiler::emit_jump(FunctionBytecode& out, OpCode op, std::uint32_t offset) {
    emit(out, op, 0, 0, offset);
    return out.code.size() - 1;
}

void BytecodeCompiler::patch_jump(FunctionBytecode& out, std::size_t index, std::size_t target) {
    out.code[index].a = static_cast<std::int32_t>(target);
}

void BytecodeCompiler::push_default_value(FunctionBytecode& out, Type type, std::uint32_t offset) {
    ConstantValue value{Unit{}};
    if (type == Type::int_type()) {
        value = std::int64_t{0};
    } else if (type == Type::bool_type()) {
        value = false;
    } else if (type == Type::string_type()) {
        value = std::string{};
    }
    const int index = add_constant(out, value);
    emit(out, OpCode::Constant, index, 0, offset);
}

std::optional<BytecodeProgram> BytecodeCompiler::compile(const HirProgram& program) {
    hir_ = &program;
    BytecodeProgram bytecode;
    bytecode.main_index = program.main_index;
    bytecode.tests.reserve(program.tests.size());
    for (const HirTest& test : program.tests) {
        bytecode.tests.push_back(TestInfo{test.name, test.function_index});
    }

    selectors_.clear();
    const auto intern_selector = [&](const std::string& name) {
        if (selectors_.find(name) != selectors_.end()) {
            return;
        }
        const int id = static_cast<int>(bytecode.selectors.size());
        bytecode.selectors.push_back(name);
        selectors_.emplace(name, id);
    };
    for (const std::string& name : program.interface_methods) {
        intern_selector(name);
    }
    for (const HirClassInfo& info : program.classes) {
        for (const auto& method : info.methods) {
            intern_selector(method.first);
        }
    }

    bytecode.interface_count = program.interface_count;
    bytecode.enums.reserve(program.enums.size());
    for (const HirEnumInfo& info : program.enums) {
        EnumBytecode enum_code;
        enum_code.name = info.name;
        enum_code.values = info.values;
        bytecode.enums.push_back(std::move(enum_code));
    }

    bytecode.classes.reserve(program.classes.size());
    for (const HirClassInfo& info : program.classes) {
        ClassBytecode klass;
        klass.name = info.name;
        klass.is_record = info.is_record;
        klass.parent_index = info.parent_index;
        klass.field_count = info.field_count;
        klass.ctor_arity = info.ctor_arity;
        klass.ctor_function_index = info.ctor_function_index;
        klass.interface_ids = info.interface_ids;
        klass.method_table.assign(bytecode.selectors.size(), -1);
        for (const auto& method : info.methods) {
            const auto found = selectors_.find(method.first);
            if (found != selectors_.end()) {
                klass.method_table[static_cast<std::size_t>(found->second)] = method.second;
            }
        }
        for (const auto& method : info.default_methods) {
            const auto found = selectors_.find(method.first);
            if (found != selectors_.end() && method.second >= 0 &&
                klass.method_table[static_cast<std::size_t>(found->second)] == -1) {
                klass.method_table[static_cast<std::size_t>(found->second)] = method.second;
            }
        }
        bytecode.classes.push_back(std::move(klass));
    }
    bytecode.functions.reserve(program.functions.size());
    for (const HirFunction& function : program.functions) {
        FunctionBytecode out;
        compile_function(function, out);
        bytecode.functions.push_back(std::move(out));
    }
    hir_ = nullptr;
    return bytecode;
}

void BytecodeCompiler::compile_function(const HirFunction& function, FunctionBytecode& out) {
    out.name = function.name;
    out.arity = static_cast<int>(function.params.size());
    out.local_count = function.local_count;
    out.capture_count = function.capture_count;
    out.return_type = function.return_type;
    out.file = function.span.valid ? function.span.file : 0;

    loops_.clear();
    compile_stmts(function.body, out);

    // Safe fallthrough: sema guarantees explicit returns in non-Void
    // functions, but every path must leave a well-typed value for the VM.
    const std::uint32_t offset = function.span.valid ? function.span.end : 0;
    push_default_value(out, function.return_type, offset);
    emit(out, OpCode::Return, 0, 0, offset);
}

void BytecodeCompiler::compile_stmts(const std::vector<HirStmtPtr>& statements,
                                     FunctionBytecode& out) {
    for (const HirStmtPtr& statement : statements) {
        compile_stmt(*statement, out);
    }
}

void BytecodeCompiler::compile_stmt(const HirStmt& stmt, FunctionBytecode& out) {
    const std::uint32_t offset = offset_of(stmt.span);
    switch (stmt.kind) {
        case HirStmtKind::VarDecl: {
            const auto& decl = static_cast<const HirVarDecl&>(stmt);
            compile_expr(*decl.init, out);
            emit(out, OpCode::SetLocal, decl.slot, 0, offset);
            break;
        }
        case HirStmtKind::Assign: {
            const auto& assign = static_cast<const HirAssign&>(stmt);
            compile_expr(*assign.value, out);
            emit(out, OpCode::SetLocal, assign.slot, 0, offset);
            break;
        }
        case HirStmtKind::IndexAssign: {
            const auto& assign = static_cast<const HirIndexAssign&>(stmt);
            compile_expr(*assign.target, out);
            compile_expr(*assign.index, out);
            compile_expr(*assign.value, out);
            emit(out, OpCode::ListSet, 0, 0, offset);
            break;
        }
        case HirStmtKind::For: {
            const auto& loop = static_cast<const HirFor&>(stmt);
            const int one_index = add_constant(out, ConstantValue{std::int64_t{1}});
            if (loop.mode == HirFor::Mode::Range) {
                compile_expr(*loop.start, out);
                emit(out, OpCode::SetLocal, loop.loop_slot, 0, offset);
                compile_expr(*loop.end, out);
                emit(out, OpCode::SetLocal, loop.end_slot, 0, offset);
                const std::size_t loop_start = out.code.size();
                emit(out, OpCode::GetLocal, loop.loop_slot, 0, offset);
                emit(out, OpCode::GetLocal, loop.end_slot, 0, offset);
                emit(out, OpCode::Less, 0, 0, offset);
                const std::size_t jump_end = emit_jump(out, OpCode::JumpIfFalse, offset);
                loops_.push_back(LoopContext{});
                compile_stmts(loop.body, out);
                LoopContext context = std::move(loops_.back());
                loops_.pop_back();
                const std::size_t continue_target = out.code.size();
                emit(out, OpCode::GetLocal, loop.loop_slot, 0, offset);
                emit(out, OpCode::Constant, one_index, 0, offset);
                emit(out, OpCode::Add, 0, 0, offset);
                emit(out, OpCode::SetLocal, loop.loop_slot, 0, offset);
                emit(out, OpCode::Jump, static_cast<std::int32_t>(loop_start), 0, offset);
                const std::size_t loop_end = out.code.size();
                patch_jump(out, jump_end, loop_end);
                for (const std::size_t jump : context.break_jumps) {
                    patch_jump(out, jump, loop_end);
                }
                for (const std::size_t jump : context.continue_jumps) {
                    patch_jump(out, jump, continue_target);
                }
            } else {
                compile_expr(*loop.start, out);
                emit(out, OpCode::SetLocal, loop.iterable_slot, 0, offset);
                const int zero_index = add_constant(out, ConstantValue{std::int64_t{0}});
                emit(out, OpCode::Constant, zero_index, 0, offset);
                emit(out, OpCode::SetLocal, loop.index_slot, 0, offset);
                const std::size_t loop_start = out.code.size();
                emit(out, OpCode::GetLocal, loop.index_slot, 0, offset);
                emit(out, OpCode::GetLocal, loop.iterable_slot, 0, offset);
                emit(out, OpCode::ListLen, 0, 0, offset);
                emit(out, OpCode::Less, 0, 0, offset);
                const std::size_t jump_end = emit_jump(out, OpCode::JumpIfFalse, offset);
                emit(out, OpCode::GetLocal, loop.iterable_slot, 0, offset);
                emit(out, OpCode::GetLocal, loop.index_slot, 0, offset);
                emit(out, OpCode::ListGet, 0, 0, offset);
                emit(out, OpCode::SetLocal, loop.loop_slot, 0, offset);
                loops_.push_back(LoopContext{});
                compile_stmts(loop.body, out);
                LoopContext context = std::move(loops_.back());
                loops_.pop_back();
                const std::size_t continue_target = out.code.size();
                emit(out, OpCode::GetLocal, loop.index_slot, 0, offset);
                emit(out, OpCode::Constant, one_index, 0, offset);
                emit(out, OpCode::Add, 0, 0, offset);
                emit(out, OpCode::SetLocal, loop.index_slot, 0, offset);
                emit(out, OpCode::Jump, static_cast<std::int32_t>(loop_start), 0, offset);
                const std::size_t loop_end = out.code.size();
                patch_jump(out, jump_end, loop_end);
                for (const std::size_t jump : context.break_jumps) {
                    patch_jump(out, jump, loop_end);
                }
                for (const std::size_t jump : context.continue_jumps) {
                    patch_jump(out, jump, continue_target);
                }
            }
            break;
        }
        case HirStmtKind::FieldSet: {
            const auto& set = static_cast<const HirFieldSet&>(stmt);
            compile_expr(*set.receiver, out);
            compile_expr(*set.value, out);
            emit(out, OpCode::SetField, set.field_index, 0, offset);
            break;
        }
        case HirStmtKind::If: {
            const auto& branch = static_cast<const HirIf&>(stmt);
            compile_expr(*branch.cond, out);
            const std::size_t jump_false = emit_jump(out, OpCode::JumpIfFalse, offset_of(branch.cond->span));
            compile_stmts(branch.then_body, out);
            if (!branch.has_else) {
                patch_jump(out, jump_false, out.code.size());
            } else {
                const std::size_t jump_end = emit_jump(out, OpCode::Jump, offset);
                patch_jump(out, jump_false, out.code.size());
                compile_stmts(branch.else_body, out);
                patch_jump(out, jump_end, out.code.size());
            }
            break;
        }
        case HirStmtKind::While: {
            const auto& loop = static_cast<const HirWhile&>(stmt);
            const std::size_t loop_start = out.code.size();
            compile_expr(*loop.cond, out);
            const std::size_t jump_false =
                emit_jump(out, OpCode::JumpIfFalse, offset_of(loop.cond->span));
            loops_.push_back(LoopContext{});
            compile_stmts(loop.body, out);
            LoopContext context = std::move(loops_.back());
            loops_.pop_back();
            emit(out, OpCode::Jump, static_cast<std::int32_t>(loop_start), 0, offset);
            const std::size_t loop_end = out.code.size();
            patch_jump(out, jump_false, loop_end);
            for (const std::size_t jump : context.break_jumps) {
                patch_jump(out, jump, loop_end);
            }
            for (const std::size_t jump : context.continue_jumps) {
                patch_jump(out, jump, loop_start);
            }
            break;
        }
        case HirStmtKind::Break: {
            loops_.back().break_jumps.push_back(emit_jump(out, OpCode::Jump, offset));
            break;
        }
        case HirStmtKind::Continue: {
            loops_.back().continue_jumps.push_back(emit_jump(out, OpCode::Jump, offset));
            break;
        }
        case HirStmtKind::Return: {
            const auto& ret = static_cast<const HirReturn&>(stmt);
            if (ret.value) {
                compile_expr(*ret.value, out);
                emit(out, OpCode::Return, 0, 0, offset_of(ret.value->span));
            } else {
                const int index = add_constant(out, ConstantValue{Unit{}});
                emit(out, OpCode::Constant, index, 0, offset);
                emit(out, OpCode::Return, 0, 0, offset);
            }
            break;
        }
        case HirStmtKind::Expr: {
            const auto& expr_stmt = static_cast<const HirExprStmt&>(stmt);
            compile_expr(*expr_stmt.expr, out);
            emit(out, OpCode::Pop, 0, 0, offset);
            break;
        }
    }
}

void BytecodeCompiler::compile_expr(const HirExpr& expr, FunctionBytecode& out) {
    const std::uint32_t offset = offset_of(expr.span);
    switch (expr.kind) {
        case HirExprKind::Error: {
            const int index = add_constant(out, ConstantValue{std::int64_t{0}});
            emit(out, OpCode::Constant, index, 0, offset);
            break;
        }
        case HirExprKind::IntLit: {
            const auto& lit = static_cast<const HirIntLit&>(expr);
            const int index = add_constant(out, ConstantValue{lit.value});
            emit(out, OpCode::Constant, index, 0, offset);
            break;
        }
        case HirExprKind::BoolLit: {
            const auto& lit = static_cast<const HirBoolLit&>(expr);
            const int index = add_constant(out, ConstantValue{lit.value});
            emit(out, OpCode::Constant, index, 0, offset);
            break;
        }
        case HirExprKind::StringLit: {
            const auto& lit = static_cast<const HirStringLit&>(expr);
            const int index = add_constant(out, ConstantValue{lit.value});
            emit(out, OpCode::Constant, index, 0, offset);
            break;
        }
        case HirExprKind::NullLit: {
            const int index = add_constant(out, ConstantValue{NullValue{}});
            emit(out, OpCode::Constant, index, 0, offset);
            break;
        }
        case HirExprKind::NonNull: {
            const auto& non_null = static_cast<const HirNonNull&>(expr);
            compile_expr(*non_null.operand, out);
            emit(out, OpCode::AssertNonNull, 0, 0, offset);
            break;
        }
        case HirExprKind::Local: {
            const auto& local = static_cast<const HirLocal&>(expr);
            emit(out, OpCode::GetLocal, local.slot, 0, offset);
            break;
        }
        case HirExprKind::Unary: {
            const auto& unary = static_cast<const HirUnary&>(expr);
            compile_expr(*unary.operand, out);
            emit(out, unary.op == UnaryOp::Neg ? OpCode::Neg : OpCode::Not, 0, 0, offset);
            break;
        }
        case HirExprKind::Binary:
            compile_binary(static_cast<const HirBinary&>(expr), out);
            break;
        case HirExprKind::Call:
            compile_call(static_cast<const HirCall&>(expr), out);
            break;
        case HirExprKind::ListLit: {
            const auto& list = static_cast<const HirListLit&>(expr);
            for (const HirExprPtr& element : list.elements) {
                compile_expr(*element, out);
            }
            emit(out, OpCode::MakeList, static_cast<std::int32_t>(list.elements.size()), 0, offset);
            break;
        }
        case HirExprKind::Index: {
            const auto& index = static_cast<const HirIndex&>(expr);
            compile_expr(*index.target, out);
            compile_expr(*index.index, out);
            emit(out, OpCode::ListGet, 0, 0, offset);
            break;
        }
        case HirExprKind::NewObject: {
            const auto& object = static_cast<const HirNewObject&>(expr);
            // Allocate the instance, keep one reference on the stack, then run
            // the constructor function with `this` followed by the arguments.
            emit(out, OpCode::NewObject, object.class_index, 0, offset);
            int ctor_index = -1;
            if (hir_ != nullptr && object.class_index >= 0 &&
                static_cast<std::size_t>(object.class_index) < hir_->classes.size()) {
                ctor_index =
                    hir_->classes[static_cast<std::size_t>(object.class_index)].ctor_function_index;
            }
            emit(out, OpCode::Dup, 0, 0, offset);
            for (const HirExprPtr& arg : object.args) {
                compile_expr(*arg, out);
            }
            if (ctor_index >= 0) {
                emit(out, OpCode::Call, ctor_index, static_cast<std::int32_t>(object.args.size()) + 1,
                     offset);
                emit(out, OpCode::Pop, 0, 0, offset);
            }
            break;
        }
        case HirExprKind::FieldGet: {
            const auto& field = static_cast<const HirFieldGet&>(expr);
            compile_expr(*field.receiver, out);
            emit(out, OpCode::GetField, field.field_index, 0, offset);
            break;
        }
        case HirExprKind::EnumValue: {
            const auto& enum_value = static_cast<const HirEnumValue&>(expr);
            const int index =
                add_constant(out, ConstantValue{EnumConstant{enum_value.enum_index, enum_value.value_index}});
            emit(out, OpCode::Constant, index, 0, offset);
            break;
        }
        case HirExprKind::Match:
            compile_match(static_cast<const HirMatch&>(expr), out);
            break;
        case HirExprKind::Is: {
            const auto& is_expr = static_cast<const HirIsTest&>(expr);
            compile_expr(*is_expr.operand, out);
            emit(out, OpCode::IsInstance, is_expr.target_index, is_expr.target_kind, offset);
            break;
        }
        case HirExprKind::As: {
            const auto& as_expr = static_cast<const HirAsCast&>(expr);
            compile_expr(*as_expr.operand, out);
            emit(out, OpCode::CastInstance, as_expr.target_index,
                 as_expr.target_kind + (as_expr.type.nullable ? 10 : 0), offset);
            break;
        }
        case HirExprKind::ResultConstruct: {
            const auto& construct = static_cast<const HirResultConstruct&>(expr);
            compile_expr(*construct.payload, out);
            emit(out, OpCode::MakeResult, construct.is_ok ? 0 : 1, 0, offset);
            break;
        }
        case HirExprKind::Try: {
            const auto& try_expr = static_cast<const HirTry&>(expr);
            compile_expr(*try_expr.operand, out);
            emit(out, OpCode::Dup, 0, 0, offset);
            emit(out, OpCode::ResultIsOk, 0, 0, offset);
            const std::size_t fail_jump = emit_jump(out, OpCode::JumpIfFalse, offset);
            emit(out, OpCode::ResultPayload, 0, 0, offset);
            const std::size_t done_jump = emit_jump(out, OpCode::Jump, offset);
            patch_jump(out, fail_jump, out.code.size());
            emit(out, OpCode::Return, 0, 0, offset);
            patch_jump(out, done_jump, out.code.size());
            break;
        }
        case HirExprKind::Lambda: {
            const auto& lambda = static_cast<const HirLambda&>(expr);
            for (const int slot : lambda.capture_slots) {
                emit(out, OpCode::GetLocal, slot, 0, offset);
            }
            emit(out, OpCode::MakeClosure, lambda.function_index,
                 static_cast<std::int32_t>(lambda.capture_slots.size()), offset);
            break;
        }
        case HirExprKind::CallValue: {
            const auto& call = static_cast<const HirCallValue&>(expr);
            compile_expr(*call.callee, out);
            for (const HirExprPtr& arg : call.args) {
                compile_expr(*arg, out);
            }
            emit(out, OpCode::CallValue, static_cast<std::int32_t>(call.args.size()), 0, offset);
            break;
        }
    }
}

void BytecodeCompiler::compile_match(const HirMatch& match, FunctionBytecode& out) {
    const std::uint32_t offset = offset_of(match.span);
    compile_expr(*match.scrutinee, out);
    emit(out, OpCode::SetLocal, match.scrutinee_slot, 0, offset);

    std::vector<std::size_t> end_jumps;
    bool catch_all_compiled = false;

    const auto compile_guard_and_value = [&](const HirMatchArm& arm,
                                             std::vector<std::size_t>& fail_jumps) {
        if (arm.guard) {
            compile_expr(*arm.guard, out);
            fail_jumps.push_back(emit_jump(out, OpCode::JumpIfFalse, offset));
        }
        compile_expr(*arm.value, out);
        end_jumps.push_back(emit_jump(out, OpCode::Jump, offset));
        for (const std::size_t fail_jump : fail_jumps) {
            patch_jump(out, fail_jump, out.code.size());
        }
    };

    for (const HirMatchArm& arm : match.arms) {
        if (arm.pattern.kind == HirPattern::Kind::Wildcard ||
            arm.pattern.kind == HirPattern::Kind::Binding) {
            if (arm.pattern.kind == HirPattern::Kind::Binding &&
                arm.pattern.binding_slot >= 0) {
                emit(out, OpCode::GetLocal, match.scrutinee_slot, 0, offset);
                emit(out, OpCode::SetLocal, arm.pattern.binding_slot, 0, offset);
            }
            if (arm.guard) {
                std::vector<std::size_t> fail_jumps;
                compile_guard_and_value(arm, fail_jumps);
                continue; // failed guard falls through to later arms
            }
            compile_expr(*arm.value, out);
            end_jumps.push_back(emit_jump(out, OpCode::Jump, offset));
            catch_all_compiled = true;
            break; // arms after an unguarded catch-all are unreachable
        }
        if (arm.pattern.kind == HirPattern::Kind::Type) {
            emit(out, OpCode::GetLocal, match.scrutinee_slot, 0, offset);
            emit(out, OpCode::IsInstance, arm.pattern.target_index,
                 arm.pattern.is_interface ? 1 : 0, offset);
            std::vector<std::size_t> fail_jumps;
            fail_jumps.push_back(emit_jump(out, OpCode::JumpIfFalse, offset));
            if (arm.pattern.binding_slot >= 0) {
                emit(out, OpCode::GetLocal, match.scrutinee_slot, 0, offset);
                emit(out, OpCode::SetLocal, arm.pattern.binding_slot, 0, offset);
            }
            compile_guard_and_value(arm, fail_jumps);
            continue;
        }

        if (arm.pattern.kind == HirPattern::Kind::ResultOk ||
            arm.pattern.kind == HirPattern::Kind::ResultErr) {
            emit(out, OpCode::GetLocal, match.scrutinee_slot, 0, offset);
            emit(out, OpCode::ResultIsOk, 0, 0, offset);
            std::vector<std::size_t> fail_jumps;
            fail_jumps.push_back(emit_jump(out,
                                           arm.pattern.kind == HirPattern::Kind::ResultOk
                                               ? OpCode::JumpIfFalse
                                               : OpCode::JumpIfTrue,
                                           offset));
            if (arm.pattern.binding_slot >= 0) {
                emit(out, OpCode::GetLocal, match.scrutinee_slot, 0, offset);
                emit(out, OpCode::ResultPayload, 0, 0, offset);
                emit(out, OpCode::SetLocal, arm.pattern.binding_slot, 0, offset);
            }
            compile_guard_and_value(arm, fail_jumps);
            continue;
        }

        emit(out, OpCode::GetLocal, match.scrutinee_slot, 0, offset);
        ConstantValue pattern_value;
        switch (arm.pattern.kind) {
            case HirPattern::Kind::IntLit:
                pattern_value = arm.pattern.int_value;
                break;
            case HirPattern::Kind::BoolLit:
                pattern_value = arm.pattern.bool_value;
                break;
            case HirPattern::Kind::StringLit:
                pattern_value = arm.pattern.string_value;
                break;
            case HirPattern::Kind::EnumValue:
                pattern_value =
                    EnumConstant{arm.pattern.enum_index, arm.pattern.value_index};
                break;
            case HirPattern::Kind::Wildcard:
            case HirPattern::Kind::Binding:
            case HirPattern::Kind::Type:
            case HirPattern::Kind::ResultOk:
            case HirPattern::Kind::ResultErr:
                break;
        }
        const int constant_index = add_constant(out, pattern_value);
        emit(out, OpCode::Constant, constant_index, 0, offset);
        emit(out, OpCode::Equal, 0, 0, offset);
        std::vector<std::size_t> fail_jumps;
        fail_jumps.push_back(emit_jump(out, OpCode::JumpIfFalse, offset));
        compile_guard_and_value(arm, fail_jumps);
    }

    if (!catch_all_compiled) {
        // Unreachable for exhaustive matches; keeps the stack well-formed for
        // an empty match or as defence in depth.
        push_default_value(out, match.type, offset);
    }
    const std::size_t end = out.code.size();
    for (const std::size_t jump : end_jumps) {
        patch_jump(out, jump, end);
    }
}

void BytecodeCompiler::compile_binary(const HirBinary& binary, FunctionBytecode& out) {
    const std::uint32_t offset = offset_of(binary.span);

    if (binary.op == BinaryOp::And) {
        compile_expr(*binary.lhs, out);
        const std::size_t jump_false = emit_jump(out, OpCode::JumpIfFalse, offset);
        compile_expr(*binary.rhs, out);
        const std::size_t jump_end = emit_jump(out, OpCode::Jump, offset);
        patch_jump(out, jump_false, out.code.size());
        const int false_index = add_constant(out, ConstantValue{false});
        emit(out, OpCode::Constant, false_index, 0, offset);
        patch_jump(out, jump_end, out.code.size());
        return;
    }

    if (binary.op == BinaryOp::Or) {
        compile_expr(*binary.lhs, out);
        const std::size_t jump_true = emit_jump(out, OpCode::JumpIfTrue, offset);
        compile_expr(*binary.rhs, out);
        const std::size_t jump_end = emit_jump(out, OpCode::Jump, offset);
        patch_jump(out, jump_true, out.code.size());
        const int true_index = add_constant(out, ConstantValue{true});
        emit(out, OpCode::Constant, true_index, 0, offset);
        patch_jump(out, jump_end, out.code.size());
        return;
    }

    compile_expr(*binary.lhs, out);
    compile_expr(*binary.rhs, out);

    OpCode op = OpCode::Add;
    switch (binary.op) {
        case BinaryOp::Add:
            op = OpCode::Add;
            break;
        case BinaryOp::Sub:
            op = OpCode::Sub;
            break;
        case BinaryOp::Mul:
            op = OpCode::Mul;
            break;
        case BinaryOp::Div:
            op = OpCode::Div;
            break;
        case BinaryOp::Mod:
            op = OpCode::Mod;
            break;
        case BinaryOp::Eq:
            op = OpCode::Equal;
            break;
        case BinaryOp::NotEq:
            op = OpCode::NotEqual;
            break;
        case BinaryOp::Lt:
            op = OpCode::Less;
            break;
        case BinaryOp::LtEq:
            op = OpCode::LessEq;
            break;
        case BinaryOp::Gt:
            op = OpCode::Greater;
            break;
        case BinaryOp::GtEq:
            op = OpCode::GreaterEq;
            break;
        case BinaryOp::And:
        case BinaryOp::Or:
            break; // handled above
    }
    emit(out, op, 0, 0, offset);
}

void BytecodeCompiler::compile_call(const HirCall& call, FunctionBytecode& out) {
    for (const HirExprPtr& arg : call.args) {
        compile_expr(*arg, out);
    }
    const std::uint32_t offset = offset_of(call.span);
    if (call.is_builtin) {
        emit(out, OpCode::CallBuiltin, static_cast<std::int32_t>(call.builtin),
             static_cast<std::int32_t>(call.args.size()), offset);
    } else if (call.virtual_dispatch) {
        int selector = -1;
        const auto found = selectors_.find(call.callee);
        if (found != selectors_.end()) {
            selector = found->second;
        }
        emit(out, OpCode::CallVirtual, selector, static_cast<std::int32_t>(call.args.size()), offset);
    } else {
        emit(out, OpCode::Call, call.function_index, static_cast<std::int32_t>(call.args.size()),
             offset);
    }
}

} // namespace vela
