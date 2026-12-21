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
    if (std::holds_alternative<StringObj*>(value)) return "String";
    if (std::holds_alternative<ListObj*>(value)) return "List";
    if (std::holds_alternative<EnumObj*>(value)) return "Enum";
    if (std::holds_alternative<ResultObj*>(value)) return "Result";
    if (std::holds_alternative<ClosureObj*>(value)) return "Func";
    return "Instance";
}

Value materialise_constant(Heap& heap, const BytecodeProgram& program,
                           const ConstantValue& constant) {
    if (const auto* string = std::get_if<std::string>(&constant)) {
        return Value{heap.allocate_string(*string)};
    }
    if (const auto* integer = std::get_if<std::int64_t>(&constant)) {
        return Value{*integer};
    }
    if (const auto* boolean = std::get_if<bool>(&constant)) {
        return Value{*boolean};
    }
    if (std::holds_alternative<NullValue>(constant)) {
        return Value{NullValue{}};
    }
    if (const auto* enum_constant = std::get_if<EnumConstant>(&constant)) {
        std::string display = "<enum>";
        if (enum_constant->enum_index >= 0 &&
            static_cast<std::size_t>(enum_constant->enum_index) < program.enums.size()) {
            const EnumBytecode& enum_info = program.enums[static_cast<std::size_t>(enum_constant->enum_index)];
            display = enum_info.name;
            if (enum_constant->value_index >= 0 &&
                static_cast<std::size_t>(enum_constant->value_index) < enum_info.values.size()) {
                display += ".";
                display += enum_info.values[static_cast<std::size_t>(enum_constant->value_index)];
            }
        }
        return Value{heap.allocate_enum(enum_constant->enum_index, enum_constant->value_index,
                                        std::move(display))};
    }
    return Value{Unit{}};
}

} // namespace

std::optional<bool> Vm::value_matches_type(const Value& value, int kind, int target,
                                           std::string& error) const {
    if (kind < 0 || kind > 2) {
        error = "invalid type test target kind";
        return std::nullopt;
    }
    if (kind == 0 && (target < 0 || static_cast<std::size_t>(target) >= program_.classes.size())) {
        error = "class index out of range";
        return std::nullopt;
    }
    if (kind == 1 && (target < 0 || target >= program_.interface_count)) {
        error = "interface index out of range";
        return std::nullopt;
    }
    if (kind == 2 &&
        (target < 0 || static_cast<std::size_t>(target) >= program_.enums.size())) {
        error = "enum index out of range";
        return std::nullopt;
    }
    if (std::holds_alternative<NullValue>(value)) {
        return false;
    }
    if (kind == 2) {
        const auto* enum_value = std::get_if<EnumObj*>(&value);
        if (enum_value == nullptr || *enum_value == nullptr) {
            error = "type test on a non-enum value";
            return std::nullopt;
        }
        return (*enum_value)->enum_index == target;
    }
    InstanceObj* instance = as_instance(value);
    if (instance == nullptr) {
        error = "type test on a non-instance value";
        return std::nullopt;
    }
    if (instance->class_id < 0 ||
        static_cast<std::size_t>(instance->class_id) >= program_.classes.size()) {
        error = "instance class id out of range";
        return std::nullopt;
    }
    int current = instance->class_id;
    std::size_t depth = 0;
    while (current >= 0 && static_cast<std::size_t>(current) < program_.classes.size() &&
           depth <= program_.classes.size()) {
        const ClassBytecode& klass = program_.classes[static_cast<std::size_t>(current)];
        if (kind == 0 && current == target) {
            return true;
        }
        if (kind == 1 &&
            std::find(klass.interface_ids.begin(), klass.interface_ids.end(), target) !=
                klass.interface_ids.end()) {
            return true;
        }
        current = klass.parent_index;
        ++depth;
    }
    return false;
}

Vm::Vm(const BytecodeProgram& program, std::ostream& out, VmOptions options)
    : program_(program), out_(out), options_(options), heap_(options.gc_threshold) {}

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

void Vm::collect_garbage() {
    heap_.collect([this](Heap& heap) {
        for (const Value& value : stack_) {
            heap.mark(value);
        }
        for (const std::vector<Value>& pool : constants_) {
            for (const Value& value : pool) {
                heap.mark(value);
            }
        }
    });
}

std::expected<void, RuntimeError> Vm::run() {
    frames_.clear();
    stack_.clear();
    constants_.clear();
    heap_.reset();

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

    // Materialise compile-time constants as runtime values. All string
    // constants become GC-managed objects and stay rooted for the whole run.
    constants_.resize(program_.functions.size());
    for (std::size_t i = 0; i < program_.functions.size(); ++i) {
        const FunctionBytecode& function = program_.functions[i];
        auto& pool = constants_[i];
        pool.reserve(function.constants.size());
        for (const ConstantValue& constant : function.constants) {
            pool.push_back(materialise_constant(heap_, program_, constant));
        }
    }

    stack_.resize(static_cast<std::size_t>(main_function.local_count), Value{Unit{}});
    frames_.push_back(Frame{main_index, 0, 0});

    while (!frames_.empty()) {
        if (heap_.should_collect()) {
            collect_garbage();
        }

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
                const auto& pool = constants_[frame.function_index];
                if (instruction.a < 0 || static_cast<std::size_t>(instruction.a) >= pool.size()) {
                    return invalid("constant index out of range");
                }
                stack_.push_back(pool[static_cast<std::size_t>(instruction.a)]);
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
                if (std::holds_alternative<StringObj*>(lhs) &&
                    std::holds_alternative<StringObj*>(rhs)) {
                    StringObj* right = std::get<StringObj*>(rhs);
                    StringObj* left = std::get<StringObj*>(lhs);
                    if (left == nullptr || right == nullptr) {
                        return invalid("null string in Add");
                    }
                    // No collection happens inside an instruction, so `left`
                    // and `right` stay valid until the new string is stored on
                    // the stack.
                    std::string combined = left->data + right->data;
                    stack_.push_back(Value{heap_.allocate_string(std::move(combined))});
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
                const bool equal = runtime_values_equal(lhs, rhs);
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
            case OpCode::MakeList: {
                if (instruction.a < 0 || stack_.size() < static_cast<std::size_t>(instruction.a)) {
                    return invalid("stack underflow in MakeList");
                }
                const auto count = static_cast<std::size_t>(instruction.a);
                std::vector<Value> items(count);
                for (std::size_t i = count; i > 0; --i) {
                    items[i - 1] = std::move(stack_.back());
                    stack_.pop_back();
                }
                ListObj* list = heap_.allocate_list();
                list->items = std::move(items);
                stack_.push_back(Value{list});
                break;
            }
            case OpCode::ListGet: {
                if (stack_.size() < 2) {
                    return invalid("stack underflow in ListGet");
                }
                Value index_value = std::move(stack_.back());
                stack_.pop_back();
                Value list_value = std::move(stack_.back());
                stack_.pop_back();
                ListObj* list = as_list(list_value);
                const auto* index = std::get_if<std::int64_t>(&index_value);
                if (list == nullptr || index == nullptr) {
                    return invalid("ListGet on non-List or non-Int index");
                }
                if (*index < 0 || static_cast<std::uint64_t>(*index) >= list->items.size()) {
                    return fail("R003",
                                "list index " + std::to_string(*index) + " out of range (length " +
                                    std::to_string(list->items.size()) + ")",
                                offset);
                }
                stack_.push_back(list->items[static_cast<std::size_t>(*index)]);
                break;
            }
            case OpCode::ListSet: {
                if (stack_.size() < 3) {
                    return invalid("stack underflow in ListSet");
                }
                Value new_value = std::move(stack_.back());
                stack_.pop_back();
                Value index_value = std::move(stack_.back());
                stack_.pop_back();
                Value list_value = std::move(stack_.back());
                stack_.pop_back();
                ListObj* list = as_list(list_value);
                const auto* index = std::get_if<std::int64_t>(&index_value);
                if (list == nullptr || index == nullptr) {
                    return invalid("ListSet on non-List or non-Int index");
                }
                if (*index < 0 || static_cast<std::uint64_t>(*index) >= list->items.size()) {
                    return fail("R003",
                                "list index " + std::to_string(*index) + " out of range (length " +
                                    std::to_string(list->items.size()) + ")",
                                offset);
                }
                list->items[static_cast<std::size_t>(*index)] = std::move(new_value);
                break;
            }
            case OpCode::ListLen: {
                if (stack_.empty()) {
                    return invalid("stack underflow in ListLen");
                }
                Value list_value = std::move(stack_.back());
                stack_.pop_back();
                ListObj* list = as_list(list_value);
                if (list == nullptr) {
                    return invalid("ListLen on non-List value");
                }
                const auto size = static_cast<std::int64_t>(list->items.size());
                stack_.push_back(Value{size});
                break;
            }
            case OpCode::Dup: {
                if (stack_.empty()) {
                    return invalid("stack underflow in Dup");
                }
                stack_.push_back(stack_.back());
                break;
            }
            case OpCode::NewObject: {
                const int class_index = instruction.a;
                if (class_index < 0 ||
                    static_cast<std::size_t>(class_index) >= program_.classes.size()) {
                    return invalid("class index out of range in NewObject");
                }
                const ClassBytecode& klass = program_.classes[static_cast<std::size_t>(class_index)];
                if (klass.field_count < 0) {
                    return invalid("negative field count for class '" + klass.name + "'");
                }
                InstanceObj* instance = heap_.allocate_instance(
                    class_index, static_cast<std::size_t>(klass.field_count), klass.name,
                    klass.is_record);
                stack_.push_back(Value{instance});
                break;
            }
            case OpCode::GetField: {
                if (stack_.empty()) {
                    return invalid("stack underflow in GetField");
                }
                Value receiver = std::move(stack_.back());
                stack_.pop_back();
                InstanceObj* instance = as_instance(receiver);
                if (instance == nullptr) {
                    return invalid("GetField on a non-instance value");
                }
                if (instruction.a < 0 ||
                    static_cast<std::size_t>(instruction.a) >= instance->fields.size()) {
                    return invalid("field index out of range in GetField");
                }
                stack_.push_back(instance->fields[static_cast<std::size_t>(instruction.a)]);
                break;
            }
            case OpCode::AssertNonNull: {
                if (stack_.empty()) {
                    return invalid("stack underflow in AssertNonNull");
                }
                if (std::holds_alternative<NullValue>(stack_.back())) {
                    return fail("R006", "null assertion failed", offset);
                }
                break;
            }
            case OpCode::IsInstance: {
                if (stack_.empty()) {
                    return invalid("stack underflow in IsInstance");
                }
                const int target = instruction.a;
                const int kind = instruction.b;
                if (kind != 0 && kind != 1 && kind != 2) {
                    return invalid("invalid IsInstance target kind");
                }
                Value value = std::move(stack_.back());
                stack_.pop_back();
                std::string match_error;
                const std::optional<bool> matched =
                    value_matches_type(value, kind, target, match_error);
                if (!matched) {
                    return invalid(match_error);
                }
                stack_.push_back(Value{*matched});
                break;
            }
            case OpCode::CastInstance: {
                if (stack_.empty()) {
                    return invalid("stack underflow in CastInstance");
                }
                const int target = instruction.a;
                const int raw_kind = instruction.b;
                const bool allow_null = raw_kind >= 10;
                const int kind = allow_null ? raw_kind - 10 : raw_kind;
                if (kind < 0 || kind > 2) {
                    return invalid("invalid CastInstance target kind");
                }
                Value value = std::move(stack_.back());
                stack_.pop_back();
                std::string match_error;
                const std::optional<bool> matched =
                    value_matches_type(value, kind, target, match_error);
                if (!matched) {
                    return invalid(match_error); // validates target ranges even for null
                }
                if (std::holds_alternative<NullValue>(value)) {
                    if (allow_null) {
                        stack_.push_back(Value{NullValue{}});
                        break;
                    }
                    return fail("R007", "type cast failed", offset);
                }
                if (!*matched) {
                    return fail("R007", "type cast failed", offset);
                }
                stack_.push_back(std::move(value));
                break;
            }
            case OpCode::SetField: {
                if (stack_.size() < 2) {
                    return invalid("stack underflow in SetField");
                }
                Value new_value = std::move(stack_.back());
                stack_.pop_back();
                Value receiver = std::move(stack_.back());
                stack_.pop_back();
                InstanceObj* instance = as_instance(receiver);
                if (instance == nullptr) {
                    return invalid("SetField on a non-instance value");
                }
                if (instruction.a < 0 ||
                    static_cast<std::size_t>(instruction.a) >= instance->fields.size()) {
                    return invalid("field index out of range in SetField");
                }
                instance->fields[static_cast<std::size_t>(instruction.a)] = std::move(new_value);
                break;
            }
            case OpCode::CallVirtual: {
                const int selector = instruction.a;
                const int argc = instruction.b;
                if (selector < 0 ||
                    static_cast<std::size_t>(selector) >= program_.selectors.size()) {
                    return invalid("virtual method selector out of range");
                }
                if (argc < 1 || stack_.size() < static_cast<std::size_t>(argc)) {
                    return invalid("stack underflow in CallVirtual");
                }
                const Value& receiver = stack_[stack_.size() - static_cast<std::size_t>(argc)];
                InstanceObj* instance = as_instance(receiver);
                if (instance == nullptr) {
                    return invalid("CallVirtual on a non-instance receiver");
                }
                if (instance->class_id < 0 ||
                    static_cast<std::size_t>(instance->class_id) >= program_.classes.size()) {
                    return invalid("instance class id out of range");
                }
                const ClassBytecode& static_class =
                    program_.classes[static_cast<std::size_t>(instance->class_id)];
                int callee_index = -1;
                int current_class = instance->class_id;
                std::size_t depth = 0;
                while (current_class >= 0 && static_cast<std::size_t>(current_class) < program_.classes.size() &&
                       depth <= program_.classes.size()) {
                    const ClassBytecode& klass =
                        program_.classes[static_cast<std::size_t>(current_class)];
                    if (static_cast<std::size_t>(selector) < klass.method_table.size() &&
                        klass.method_table[static_cast<std::size_t>(selector)] >= 0) {
                        callee_index = klass.method_table[static_cast<std::size_t>(selector)];
                        break;
                    }
                    current_class = klass.parent_index;
                    ++depth;
                }
                if (callee_index < 0) {
                    return invalid("class '" + static_class.name +
                                   "' does not implement virtual method '" +
                                   program_.selectors[static_cast<std::size_t>(selector)] + "'");
                }
                if (static_cast<std::size_t>(callee_index) >= program_.functions.size()) {
                    return invalid("virtual call target out of range");
                }
                const FunctionBytecode& callee =
                    program_.functions[static_cast<std::size_t>(callee_index)];
                if (callee.arity != argc || callee.local_count < argc) {
                    return invalid("virtual call arity mismatch for '" + callee.name + "'");
                }
                const auto base = stack_.size() - static_cast<std::size_t>(argc);
                const auto extra = static_cast<std::size_t>(callee.local_count - argc);
                stack_.resize(stack_.size() + extra, Value{Unit{}});
                frames_.push_back(Frame{static_cast<std::size_t>(callee_index), 0, base});
                break;
            }
            case OpCode::MakeResult: {
                if (stack_.empty()) {
                    return invalid("stack underflow in MakeResult");
                }
                if (instruction.a != 0 && instruction.a != 1) {
                    return invalid("invalid MakeResult tag");
                }
                Value payload = std::move(stack_.back());
                stack_.pop_back();
                ResultObj* result = heap_.allocate_result(instruction.a == 0, std::move(payload));
                stack_.push_back(Value{result});
                break;
            }
            case OpCode::ResultIsOk: {
                if (stack_.empty()) {
                    return invalid("stack underflow in ResultIsOk");
                }
                Value value = std::move(stack_.back());
                stack_.pop_back();
                ResultObj* result = as_result(value);
                if (result == nullptr) {
                    return invalid("ResultIsOk on a non-Result value");
                }
                stack_.push_back(Value{result->ok});
                break;
            }
            case OpCode::ResultPayload: {
                if (stack_.empty()) {
                    return invalid("stack underflow in ResultPayload");
                }
                Value value = std::move(stack_.back());
                stack_.pop_back();
                ResultObj* result = as_result(value);
                if (result == nullptr) {
                    return invalid("ResultPayload on a non-Result value");
                }
                // Results are immutable values; copy the payload so aliases of
                // the same Result object remain intact for later matches/? uses.
                stack_.push_back(result->payload);
                break;
            }
            case OpCode::MakeClosure: {
                const int function_index = instruction.a;
                const int capture_count = instruction.b;
                if (function_index < 0 ||
                    static_cast<std::size_t>(function_index) >= program_.functions.size()) {
                    return invalid("MakeClosure function index out of range");
                }
                const FunctionBytecode& target =
                    program_.functions[static_cast<std::size_t>(function_index)];
                if (capture_count < 0 || target.capture_count != capture_count ||
                    target.capture_count < 0 || target.arity < target.capture_count ||
                    target.local_count < target.arity) {
                    return invalid("MakeClosure capture count mismatch");
                }
                if (stack_.size() < static_cast<std::size_t>(capture_count)) {
                    return invalid("stack underflow in MakeClosure");
                }
                std::vector<Value> captures(static_cast<std::size_t>(capture_count));
                for (std::size_t i = captures.size(); i > 0; --i) {
                    captures[i - 1] = std::move(stack_.back());
                    stack_.pop_back();
                }
                ClosureObj* closure =
                    heap_.allocate_closure(function_index, std::move(captures));
                stack_.push_back(Value{closure});
                break;
            }
            case OpCode::CallValue: {
                const int arg_count = instruction.a;
                if (arg_count < 0 ||
                    stack_.size() < static_cast<std::size_t>(arg_count) + 1) {
                    return invalid("stack underflow in CallValue");
                }
                const auto argc = static_cast<std::size_t>(arg_count);
                const std::size_t closure_pos = stack_.size() - argc - 1;
                ClosureObj* closure = as_closure(stack_[closure_pos]);
                if (closure == nullptr) {
                    return invalid("CallValue on a non-Func value");
                }
                if (closure->function_index < 0 ||
                    static_cast<std::size_t>(closure->function_index) >=
                        program_.functions.size()) {
                    return invalid("closure function index out of range");
                }
                const std::size_t callee_index =
                    static_cast<std::size_t>(closure->function_index);
                const FunctionBytecode& callee = program_.functions[callee_index];
                if (callee.capture_count < 0 || callee.arity < 0 ||
                    callee.local_count < callee.arity ||
                    closure->captures.size() !=
                        static_cast<std::size_t>(callee.capture_count) ||
                    static_cast<long long>(callee.arity) !=
                        static_cast<long long>(callee.capture_count) +
                            static_cast<long long>(arg_count)) {
                    return invalid("call arity mismatch for '" + callee.name + "'");
                }
                std::vector<Value> args(argc);
                for (std::size_t i = 0; i < argc; ++i) {
                    args[i] = stack_[closure_pos + 1 + i];
                }
                std::vector<Value> captures = closure->captures;
                stack_.resize(closure_pos);
                for (const Value& capture : captures) {
                    stack_.push_back(capture);
                }
                for (const Value& arg : args) {
                    stack_.push_back(arg);
                }
                const auto extra =
                    static_cast<std::size_t>(callee.local_count - callee.arity);
                stack_.resize(stack_.size() + extra, Value{Unit{}});
                frames_.push_back(Frame{callee_index, 0, closure_pos});
                break;
            }
            case OpCode::CallBuiltin: {
                const int builtin = instruction.a;
                const int argc = instruction.b;
                if (builtin == static_cast<int>(BuiltinKind::Len)) {
                    if (argc != 1 || stack_.empty()) {
                        return invalid("len expects 1 argument on the stack");
                    }
                    Value value = std::move(stack_.back());
                    stack_.pop_back();
                    if (ListObj* list = as_list(value)) {
                        stack_.push_back(Value{static_cast<std::int64_t>(list->items.size())});
                        break;
                    }
                    if (StringObj* string = as_string(value)) {
                        stack_.push_back(Value{static_cast<std::int64_t>(string->data.size())});
                        break;
                    }
                    return fail("R090", "invalid bytecode: len on " + type_of_value(value), offset);
                }
                if (builtin == static_cast<int>(BuiltinKind::Panic)) {
                    if (argc != 1 || stack_.empty()) {
                        return invalid("panic expects 1 argument on the stack");
                    }
                    Value message = std::move(stack_.back());
                    stack_.pop_back();
                    StringObj* text = as_string(message);
                    if (text == nullptr) {
                        return invalid("panic message is not a String");
                    }
                    return fail("R004", "panic: " + text->data, offset);
                }
                if (builtin == static_cast<int>(BuiltinKind::Assert)) {
                    if (argc != 1 || stack_.empty()) {
                        return invalid("assert expects 1 argument on the stack");
                    }
                    Value condition = std::move(stack_.back());
                    stack_.pop_back();
                    const auto* passed = std::get_if<bool>(&condition);
                    if (passed == nullptr) {
                        return invalid("assert condition is not a Bool");
                    }
                    if (!*passed) {
                        return fail("R005", "assertion failed", offset);
                    }
                    stack_.push_back(Value{Unit{}});
                    break;
                }
                if (builtin == static_cast<int>(BuiltinKind::Push)) {
                    if (argc != 2 || stack_.size() < 2) {
                        return invalid("push expects 2 arguments on the stack");
                    }
                    Value pushed_value = std::move(stack_.back());
                    stack_.pop_back();
                    Value list_value = std::move(stack_.back());
                    stack_.pop_back();
                    ListObj* list = as_list(list_value);
                    if (list == nullptr) {
                        return invalid("push on a non-List value");
                    }
                    list->items.push_back(std::move(pushed_value));
                    stack_.push_back(Value{Unit{}});
                    break;
                }
                if (builtin == static_cast<int>(BuiltinKind::ToString)) {
                    if (argc != 1 || stack_.empty()) {
                        return invalid("toString expects 1 argument on the stack");
                    }
                    Value value = std::move(stack_.back());
                    stack_.pop_back();
                    if (StringObj* existing = as_string(value)) {
                        stack_.push_back(Value{existing});
                    } else {
                        std::string text = value_to_string(value);
                        stack_.push_back(Value{heap_.allocate_string(std::move(text))});
                    }
                    break;
                }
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
