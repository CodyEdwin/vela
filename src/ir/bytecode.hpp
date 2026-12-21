#pragma once

#include "common/source.hpp"
#include "ir/builtins.hpp"
#include "ir/type.hpp"
#include "ir/value.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vela {

// Stack-based bytecode. Operands live in `a` and `b`; jumps use absolute
// instruction indices. `offset` is the byte offset in the function's source
// file, used for runtime error locations.
enum class OpCode : std::uint8_t {
    Constant,    // a = constant index
    Pop,         // discard top of stack
    GetLocal,    // a = slot
    SetLocal,    // a = slot; pops value
    Add,         // Int+Int or String+String
    Sub,
    Mul,
    Div,
    Mod,
    Neg,
    Not,
    Equal,
    NotEqual,
    Less,
    LessEq,
    Greater,
    GreaterEq,
    Jump,        // a = target instruction
    JumpIfFalse, // a = target instruction; pops Bool
    JumpIfTrue,  // a = target instruction; pops Bool
    Call,        // a = function index, b = argument count
    CallVirtual, // a = selector id, b = argument count (receiver is first argument)
    CallBuiltin, // a = BuiltinKind, b = argument count
    Return,      // pops the return value
    MakeList,    // a = element count; pops values into a new List
    ListGet,     // pops index then list; pushes element
    ListSet,     // pops value, index, list; mutates in place
    ListLen,     // pops list; pushes length as Int
    Dup,         // duplicate the top of the stack
    NewObject,   // a = class index, b = constructor argument count; pushes new instance
    GetField,    // a = field index; pops receiver, pushes field value
    SetField,    // a = field index; pops value then receiver
    AssertNonNull, // peeks top of stack; R006 if it is null
    IsInstance,    // pops value, pushes Bool; a = class/interface/enum id, b = 0 class / 1 interface / 2 enum
    CastInstance,  // pops value, pushes it or fails R007; a = id, b = kind (+10 allows null)
    MakeResult,    // pops payload, pushes Result; a = 0 Ok / 1 Err
    ResultIsOk,    // pops Result, pushes Bool (true for Ok)
    ResultPayload, // pops Result, pushes its payload
    MakeClosure,   // pops b capture values, pushes a closure of function a
    CallValue      // stack: closure, args...; a = argument count; calls the closure
};

inline const char* opcode_name(OpCode op) {
    switch (op) {
        case OpCode::Constant:
            return "Constant";
        case OpCode::Pop:
            return "Pop";
        case OpCode::GetLocal:
            return "GetLocal";
        case OpCode::SetLocal:
            return "SetLocal";
        case OpCode::Add:
            return "Add";
        case OpCode::Sub:
            return "Sub";
        case OpCode::Mul:
            return "Mul";
        case OpCode::Div:
            return "Div";
        case OpCode::Mod:
            return "Mod";
        case OpCode::Neg:
            return "Neg";
        case OpCode::Not:
            return "Not";
        case OpCode::Equal:
            return "Equal";
        case OpCode::NotEqual:
            return "NotEqual";
        case OpCode::Less:
            return "Less";
        case OpCode::LessEq:
            return "LessEq";
        case OpCode::Greater:
            return "Greater";
        case OpCode::GreaterEq:
            return "GreaterEq";
        case OpCode::Jump:
            return "Jump";
        case OpCode::JumpIfFalse:
            return "JumpIfFalse";
        case OpCode::JumpIfTrue:
            return "JumpIfTrue";
        case OpCode::Call:
            return "Call";
        case OpCode::CallVirtual:
            return "CallVirtual";
        case OpCode::CallBuiltin:
            return "CallBuiltin";
        case OpCode::Return:
            return "Return";
        case OpCode::MakeList:
            return "MakeList";
        case OpCode::ListGet:
            return "ListGet";
        case OpCode::ListSet:
            return "ListSet";
        case OpCode::ListLen:
            return "ListLen";
        case OpCode::Dup:
            return "Dup";
        case OpCode::NewObject:
            return "NewObject";
        case OpCode::GetField:
            return "GetField";
        case OpCode::SetField:
            return "SetField";
        case OpCode::AssertNonNull:
            return "AssertNonNull";
        case OpCode::IsInstance:
            return "IsInstance";
        case OpCode::CastInstance:
            return "CastInstance";
        case OpCode::MakeResult:
            return "MakeResult";
        case OpCode::ResultIsOk:
            return "ResultIsOk";
        case OpCode::ResultPayload:
            return "ResultPayload";
        case OpCode::MakeClosure:
            return "MakeClosure";
        case OpCode::CallValue:
            return "CallValue";
    }
    return "?";
}

struct Instruction {
    OpCode op = OpCode::Pop;
    std::int32_t a = 0;
    std::int32_t b = 0;
    std::uint32_t offset = 0; // source byte offset for diagnostics
};

struct FunctionBytecode {
    std::string name;
    int arity = 0;
    int local_count = 0;
    int capture_count = 0; // adapted function: leading parameters are closure captures
    std::vector<Instruction> code;
    std::vector<ConstantValue> constants;
    FileId file = 0;
    Type return_type = Type::unit();
};

struct ClassBytecode {
    std::string name;
    bool is_record = false;
    int parent_index = -1;
    int field_count = 0;
    int ctor_arity = 0;
    int ctor_function_index = -1;
    std::vector<int> interface_ids; // all interfaces implemented transitively
    // Indexed by selector id; -1 when this class does not define that method.
    // Inherited methods are found by walking parent_index in the VM.
    std::vector<int> method_table;
};

struct EnumBytecode {
    std::string name;
    std::vector<std::string> values;
};

struct TestInfo {
    std::string name;
    int function_index = -1;
};

struct BytecodeProgram {
    std::vector<FunctionBytecode> functions;
    std::vector<TestInfo> tests;
    std::vector<ClassBytecode> classes;
    std::vector<EnumBytecode> enums;
    std::vector<std::string> selectors; // virtual method names, indexed by selector id
    int interface_count = 0;
    int main_index = -1;
};

} // namespace vela
