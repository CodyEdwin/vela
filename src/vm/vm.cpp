#include "vm/vm.hpp"

#include <limits>
#include <utility>

namespace vela {

namespace {

// Guest arithmetic is defined as wrapping two's-complement 64-bit arithmetic.
// Unsigned arithmetic avoids C++ signed-overflow undefined behaviour.
std::int64_t wrap_add(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}

std::int64_t wrap_sub(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b));
}

std::int64_t wrap_mul(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b));
}

std::int64_t wrap_neg(std::int64_t a) {
    return static_cast<std::int64_t>(std::uint64_t{0} - static_cast<std::uint64_t>(a));
}

std::string type_of_value(const Value& value) {
    if (std::holds_alternative<Unit>(value)) return "Void";
    if (std::holds_alternative<std::int64_t>(value)) return "Int";
    if (std::holds_alternative<bool>(value)) return "Bool";
    return "String";
}

} // namespace

Vm::Vm(const BytecodeProgram& program, std::ostream& out) : program_(program), out_(out) {}

RuntimeError Vm::make_error(const std::string& code, const std::string& message,
                            std::uint32_t top_offset) const {
    RuntimeError error{code, message, {}};
    bool innermost = true;
    for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
        const Frame& frame = *it;
        const FunctionBytecode& function = program_.functions[frame.function_index];
        std::uint32_t offset = top_offset;
        if (!innermost) {
            // A caller frame has advanced past its Call instruction.
            if (frame.ip > 0 && frame.ip - 1 < function.code.size()) {
                offset = function.code[frame.ip - 1].offset;
            } else {
                offset = 0;
            }
        }
        error.trace.push_back(TraceFrame{function.name, function.file, offset});
        innermost = false;
    }
    return error;
}

std::unexpected<RuntimeError> Vm::fail(const std::string& code, const std::string& message,
                                       std::uint32_t top_offset) const {
    return std::unexpected<RuntimeError>(make_error(code, message, top_offset));
}

std::expected<void, RuntimeError> Vm::run() {
    frames_.clear();
    stack_.clear();

    if (program_.main_index < 0 ||
        static_cast<std::size_t>(program_.main_index) >= program_.functions.size()) {
        return std::unexpected<RuntimeError>(
            RuntimeError{"R091", "program has no valid entry point", {}});
    }

    const auto main_index = static_cast<std::size_t>(program_.main_index);
    const FunctionBytecode& main_function = program_.functions[main_index];
    if (main_function.arity != 0 || main_function.local_count < main_function.arity) {
        return std::unexpected<RuntimeError>(
            RuntimeError{"R091", "invalid main function metadata", {}});
    }
    stack_.resize(static_cast<std::size_t>(main_function.local_count), Value{Unit{}});
    frames_.push_back(Frame{main_index, 0, 0});

    while (!frames_.empty()) {
        Frame& frame = frames_.back();
        const FunctionBytecode& function = program_.functions[frame.function_index];
        if (frame.ip >= function.code.size()) {
            const std::uint32_t offset = function.code.empty() ? 0 : function.code.back().offset;
            return fail("R090", "invalid bytecode: execution fell off the end of '" + function.name + "'",
                        offset);
        }

        const Instruction instruction = function.code[frame.ip++];
        const std::uint32_t offset = instruction.offset;
        const auto invalid = [&](const std::string& detail) {
            return fail("R090", "invalid bytecode: " + detail, offset);
        };

        switch (instruction.op) {
            case OpCode::Constant: {
                if (instruction.a < 0 ||
                    static_cast<std::size_t>(instruction.a) >= function.constants.size()) {
                    return invalid("constant index out of range");
                }
                stack_.push_back(function.constants[static_cast<std::size_t>(instruction.a)]);
                break;
            }
            case OpCode::Pop: {
                if (stack_.empty()) {
                    return invalid("stack underflow in Pop");
                }
                stack_.pop_back();
                break;
            }
            case OpCode::GetLocal: {
                if (instruction.a < 0 || static_cast<std::size_t>(instruction.a) >=
                                             static_cast<std::size_t>(function.local_count) ||
                    frame.base + static_cast<std::size_t>(instruction.a) >= stack_.size()) {
                    return invalid("local slot out of range in GetLocal");
                }
                stack_.push_back(stack_[frame.base + static_cast<std::size_t>(instruction.a)]);
                break;
            }
            case OpCode::SetLocal: {
                if (stack_.empty()) {
                    return invalid("stack underflow in SetLocal");
                }
                if (instruction.a < 0 || static_cast<std::size_t>(instruction.a) >=
                                             static_cast<std::size_t>(function.local_count) ||
                    frame.base + static_cast<std::size_t>(instruction.a) >= stack_.size()) {
                    return invalid("local slot out of range in SetLocal");
                }
                Value value = std::move(stack_.back());
                stack_.pop_back();
                stack_[frame.base + static_cast<std::size_t>(instruction.a)] = std::move(value);
                break;
            }
            case OpCode::Add: {
                if (stack_.size() < 2) {
                    return invalid("stack underflow in Add");
                }
                Value rhs = std::move(stack_.back());
                stack_.pop_back();
                Value lhs = std::move(stack_.back());
                stack_.pop_back();
                if (const auto* left = std::get_if<std::int64_t>(&lhs)) {
                    if (const auto* right = std::get_if<std::int64_t>(&rhs)) {
                        stack_.push_back(Value{wrap_add(*left, *right)});
                        break;
                    }
                }
                if (std::holds_alternative<std::string>(lhs) &&
                    std::holds_alternative<std::string>(rhs)) {
                    std::string right = std::get<std::string>(std::move(rhs));
                    std::string left = std::get<std::string>(std::move(lhs));
                    stack_.push_back(Value{std::move(left) + right});
                    break;
                }
                return fail("R090", "invalid bytecode: Add on " + type_of_value(lhs) + " and " +
                                         type_of_value(rhs),
                            offset);
            }
            case OpCode::Sub:
            case OpCode::Mul:
            case OpCode::Div:
            case OpCode::Mod: {
                if (stack_.size() < 2) {
                    return invalid("stack underflow in integer arithmetic");
                }
                Value rhs_value = std::move(stack_.back());
                stack_.pop_back();
                Value lhs_value = std::move(stack_.back());
                stack_.pop_back();
                const auto* left = std::get_if<std::int64_t>(&lhs_value);
                const auto* right = std::get_if<std::int64_t>(&rhs_value);
                if (left == nullptr || right == nullptr) {
                    return fail("R090", "invalid bytecode: integer arithmetic on " +
                                             type_of_value(lhs_value) + " and " +
                                             type_of_value(rhs_value),
                                offset);
                }
                const std::int64_t a = *left;
                const std::int64_t b = *right;
                constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
                switch (instruction.op) {
                    case OpCode::Sub:
                        stack_.push_back(Value{wrap_sub(a, b)});
                        break;
                    case OpCode::Mul:
                        stack_.push_back(Value{wrap_mul(a, b)});
                        break;
                    case OpCode::Div:
                        if (b == 0) {
                            return fail("R001", "division by zero", offset);
                        }
                        stack_.push_back(Value{(a == kMin && b == -1) ? kMin : a / b});
                        break;
                    case OpCode::Mod:
                        if (b == 0) {
                            return fail("R002", "remainder by zero", offset);
                        }
                        stack_.push_back(Value{(a == kMin && b == -1) ? 0 : a % b});
                        break;
                    default:
                        break;
                }
                break;
            }
            case OpCode::Neg: {
                if (stack_.empty()) {
                    return invalid("stack underflow in Neg");
                }
                Value operand = std::move(stack_.back());
                stack_.pop_back();
                if (const auto* value = std::get_if<std::int64_t>(&operand)) {
                    stack_.push_back(Value{wrap_neg(*value)});
                    break;
                }
                return fail("R090", "invalid bytecode: Neg on " + type_of_value(operand), offset);
            }
            case OpCode::Not: {
                if (stack_.empty()) {
                    return invalid("stack underflow in Not");
                }
                Value operand = std::move(stack_.back());
                stack_.pop_back();
                if (const auto* value = std::get_if<bool>(&operand)) {
                    stack_.push_back(Value{!*value});
                    break;
                }
                return fail("R090", "invalid bytecode: Not on " + type_of_value(operand), offset);
            }
            case OpCode::Equal:
            case OpCode::NotEqual: {
                if (stack_.size() < 2) {
                    return invalid("stack underflow in equality");
                }
                Value rhs = std::move(stack_.back());
                stack_.pop_back();
                Value lhs = std::move(stack_.back());
                stack_.pop_back();
                const bool equal = values_equal(lhs, rhs);
                stack_.push_back(Value{instruction.op == OpCode::Equal ? equal : !equal});
                break;
            }
            case OpCode::Less:
            case OpCode::LessEq:
            case OpCode::Greater:
            case OpCode::GreaterEq: {
                if (stack_.size() < 2) {
                    return invalid("stack underflow in comparison");
                }
                Value rhs_value = std::move(stack_.back());
                stack_.pop_back();
                Value lhs_value = std::move(stack_.back());
                stack_.pop_back();
                const auto* left = std::get_if<std::int64_t>(&lhs_value);
                const auto* right = std::get_if<std::int64_t>(&rhs_value);
                if (left == nullptr || right == nullptr) {
                    return invalid("comparison on non-Int operands");
                }
                bool result = false;
                switch (instruction.op) {
                    case OpCode::Less:
                        result = *left < *right;
                        break;
                    case OpCode::LessEq:
                        result = *left <= *right;
                        break;
                    case OpCode::Greater:
                        result = *left > *right;
                        break;
                    case OpCode::GreaterEq:
                        result = *left >= *right;
                        break;
                    default:
                        break;
                }
                stack_.push_back(Value{result});
                break;
            }
            case OpCode::Jump: {
                const std::int32_t target = instruction.a;
                if (target < 0 || static_cast<std::size_t>(target) > function.code.size()) {
                    return invalid("jump target out of range");
                }
                frame.ip = static_cast<std::size_t>(target);
                break;
            }
            case OpCode::JumpIfFalse:
            case OpCode::JumpIfTrue: {
                if (stack_.empty()) {
                    return invalid("stack underflow in conditional jump");
                }
                Value condition = std::move(stack_.back());
                stack_.pop_back();
                const auto* value = std::get_if<bool>(&condition);
                if (value == nullptr) {
                    return invalid("conditional jump on non-Bool value");
                }
                const bool jump = instruction.op == OpCode::JumpIfTrue ? *value : !*value;
                if (jump) {
                    const std::int32_t target = instruction.a;
                    if (target < 0 || static_cast<std::size_t>(target) > function.code.size()) {
                        return invalid("jump target out of range");
                    }
                    frame.ip = static_cast<std::size_t>(target);
                }
                break;
            }
            case OpCode::Call: {
                const int callee_index = instruction.a;
                const int argc = instruction.b;
                if (callee_index < 0 ||
                    static_cast<std::size_t>(callee_index) >= program_.functions.size()) {
                    return invalid("call target out of range");
                }
                const FunctionBytecode& callee =
                    program_.functions[static_cast<std::size_t>(callee_index)];
                if (argc < 0 || callee.arity != argc || callee.local_count < argc ||
                    stack_.size() < static_cast<std::size_t>(argc)) {
                    return invalid("call arity mismatch for '" + callee.name + "'");
                }
                const auto base = stack_.size() - static_cast<std::size_t>(argc);
                const auto extra = static_cast<std::size_t>(callee.local_count - argc);
                stack_.resize(stack_.size() + extra, Value{Unit{}});
                frames_.push_back(Frame{static_cast<std::size_t>(callee_index), 0, base});
                break;
            }
            case OpCode::CallBuiltin: {
                const int builtin = instruction.a;
                const int argc = instruction.b;
                if (builtin == static_cast<int>(BuiltinKind::Print)) {
                    if (argc != 1 || stack_.empty()) {
                        return invalid("print expects 1 argument on the stack");
                    }
                    Value value = std::move(stack_.back());
                    stack_.pop_back();
                    out_ << value_to_string(value);
                } else if (builtin == static_cast<int>(BuiltinKind::Println)) {
                    if (argc == 0) {
                        out_ << '\n';
                    } else if (argc == 1 && !stack_.empty()) {
                        Value value = std::move(stack_.back());
                        stack_.pop_back();
                        out_ << value_to_string(value) << '\n';
                    } else {
                        return invalid("println expects 0 or 1 argument on the stack");
                    }
                } else {
                    return invalid("unknown builtin id");
                }
                stack_.push_back(Value{Unit{}});
                break;
            }
            case OpCode::Return: {
                if (stack_.size() <= frame.base) {
                    return invalid("stack underflow in Return");
                }
                Value result = std::move(stack_.back());
                stack_.pop_back();
                const std::size_t base = frame.base;
                stack_.resize(base);
                frames_.pop_back();
                if (frames_.empty()) {
                    return {};
                }
                stack_.push_back(std::move(result));
                break;
            }
        }
    }
    return {};
}

} // namespace vela
