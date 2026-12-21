#include "format/bytecode_codec.hpp"

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

namespace vela {

namespace {

constexpr std::uint32_t kVersion = 6;
constexpr unsigned char kMagic[4] = {'V', 'E', 'L', 'C'};
constexpr std::uint32_t kMaxItems = 10000000U;
constexpr int kMaxTypeDepth = 64;

void put_u8(std::string& out, std::uint8_t value) {
    out.push_back(static_cast<char>(value));
}

void put_u32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFFU));
    out.push_back(static_cast<char>((value >> 8) & 0xFFU));
    out.push_back(static_cast<char>((value >> 16) & 0xFFU));
    out.push_back(static_cast<char>((value >> 24) & 0xFFU));
}

void put_i32(std::string& out, std::int32_t value) {
    put_u32(out, static_cast<std::uint32_t>(value));
}

void put_u64(std::string& out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<char>((value >> (i * 8)) & 0xFFU));
    }
}

void put_string(std::string& out, const std::string& value) {
    put_u32(out, static_cast<std::uint32_t>(value.size()));
    out += value;
}

void put_type(std::string& out, const Type& type) {
    put_u8(out, static_cast<std::uint8_t>(type.kind));
    put_u8(out, type.nullable ? 1 : 0);
    put_u8(out, type.record ? 1 : 0);
    put_string(out, type.class_name);
    if (type.kind == TypeKind::List) {
        put_type(out, type.element_type());
    } else if (type.kind == TypeKind::Result) {
        put_type(out, type.result_value_type());
        put_type(out, type.result_error_type());
    } else if (type.kind == TypeKind::Function) {
        const std::vector<Type> params = type.function_param_types();
        put_u32(out, static_cast<std::uint32_t>(params.size()));
        for (const Type& param : params) {
            put_type(out, param);
        }
        put_type(out, type.function_return_type());
    }
}

class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    bool ok() const { return ok_; }
    std::size_t remaining() const { return ok_ ? bytes_.size() - pos_ : 0; }
    const std::string& error() const { return error_; }

    std::uint8_t u8() {
        if (!require(1)) {
            return 0;
        }
        return static_cast<std::uint8_t>(bytes_[pos_++]);
    }

    std::uint32_t u32() {
        if (!require(4)) {
            return 0;
        }
        const auto value =
            static_cast<std::uint32_t>(static_cast<unsigned char>(bytes_[pos_])) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes_[pos_ + 1])) << 8) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes_[pos_ + 2])) << 16) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes_[pos_ + 3])) << 24);
        pos_ += 4;
        return value;
    }

    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }

    std::uint64_t u64() {
        if (!require(8)) {
            return 0;
        }
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            value |= static_cast<std::uint64_t>(
                         static_cast<unsigned char>(bytes_[pos_ + i]))
                     << static_cast<unsigned>(i * 8);
        }
        pos_ += 8;
        return value;
    }

    std::string str() {
        const std::uint32_t size = u32();
        if (!ok_ || size > remaining()) {
            fail("truncated bytecode string");
            return {};
        }
        std::string value(bytes_.substr(pos_, size));
        pos_ += size;
        return value;
    }

    bool boolean() {
        const std::uint8_t value = u8();
        if (!ok_) {
            return false;
        }
        if (value > 1) {
            fail("invalid boolean in bytecode");
            return false;
        }
        return value != 0;
    }

    std::uint32_t count(std::size_t min_bytes_per_item) {
        const std::uint32_t value = u32();
        if (!ok_) {
            return 0;
        }
        if (value > kMaxItems ||
            (min_bytes_per_item != 0 && value > remaining() / min_bytes_per_item)) {
            fail("bytecode count exceeds available data");
            return 0;
        }
        return value;
    }

    void fail(std::string message) {
        if (ok_) {
            ok_ = false;
            error_ = std::move(message);
        }
    }

private:
    bool require(std::size_t n) {
        if (!ok_) {
            return false;
        }
        if (n > bytes_.size() - pos_) {
            fail("truncated bytecode");
            return false;
        }
        return true;
    }

    std::string_view bytes_;
    std::size_t pos_ = 0;
    bool ok_ = true;
    std::string error_;
};

Type read_type(Reader& reader, int depth) {
    if (depth > kMaxTypeDepth) {
        reader.fail("bytecode type nesting is too deep");
        return Type::error();
    }
    const std::uint8_t kind = reader.u8();
    const bool nullable = reader.boolean();
    const bool record = reader.boolean();
    std::string class_name = reader.str();
    if (!reader.ok()) {
        return Type::error();
    }
    if (kind > static_cast<std::uint8_t>(TypeKind::Never)) {
        reader.fail("invalid type kind in bytecode");
        return Type::error();
    }
    Type type;
    type.kind = static_cast<TypeKind>(kind);
    type.nullable = nullable;
    type.record = record;
    type.class_name = std::move(class_name);
    if (type.kind == TypeKind::List) {
        Type element = read_type(reader, depth + 1);
        if (!reader.ok()) {
            return Type::error();
        }
        type.element = std::make_shared<Type>(std::move(element));
    } else if (type.kind == TypeKind::Result) {
        Type success = read_type(reader, depth + 1);
        Type error = read_type(reader, depth + 1);
        if (!reader.ok()) {
            return Type::error();
        }
        type.element = std::make_shared<Type>(std::move(success));
        type.error_element = std::make_shared<Type>(std::move(error));
    } else if (type.kind == TypeKind::Function) {
        const std::uint32_t param_count = reader.count(1);
        if (!reader.ok()) {
            return Type::error();
        }
        std::vector<Type> params;
        params.reserve(param_count);
        for (std::uint32_t i = 0; i < param_count && reader.ok(); ++i) {
            params.push_back(read_type(reader, depth + 1));
        }
        Type return_type = read_type(reader, depth + 1);
        if (!reader.ok()) {
            return Type::error();
        }
        Type function_type = Type::function_of(std::move(params), return_type);
        function_type.nullable = nullable;
        return function_type;
    }
    return type;
}

void put_constant(std::string& out, const ConstantValue& constant) {
    if (std::holds_alternative<Unit>(constant)) {
        put_u8(out, 0);
    } else if (std::holds_alternative<NullValue>(constant)) {
        put_u8(out, 1);
    } else if (const auto* integer = std::get_if<std::int64_t>(&constant)) {
        put_u8(out, 2);
        put_u64(out, static_cast<std::uint64_t>(*integer));
    } else if (const auto* boolean = std::get_if<bool>(&constant)) {
        put_u8(out, 3);
        put_u8(out, *boolean ? 1 : 0);
    } else if (const auto* string = std::get_if<std::string>(&constant)) {
        put_u8(out, 4);
        put_string(out, *string);
    } else if (const auto* enum_constant = std::get_if<EnumConstant>(&constant)) {
        put_u8(out, 5);
        put_i32(out, enum_constant->enum_index);
        put_i32(out, enum_constant->value_index);
    } else {
        put_u8(out, 0);
    }
}

ConstantValue read_constant(Reader& reader) {
    const std::uint8_t tag = reader.u8();
    if (!reader.ok()) {
        return Unit{};
    }
    switch (tag) {
        case 0:
            return Unit{};
        case 1:
            return NullValue{};
        case 2: {
            const std::uint64_t raw = reader.u64();
            std::int64_t value = 0;
            static_assert(sizeof(value) == sizeof(raw));
            std::memcpy(&value, &raw, sizeof(value));
            return value;
        }
        case 3:
            return reader.boolean();
        case 4:
            return reader.str();
        case 5: {
            const std::int32_t enum_index = reader.i32();
            const std::int32_t value_index = reader.i32();
            return EnumConstant{enum_index, value_index};
        }
        default:
            reader.fail("invalid constant tag in bytecode");
            return Unit{};
    }
}

} // namespace

bool encode_artifact(const CompiledArtifact& artifact, std::string& out, std::string& error) {
    out.clear();
    out.append(reinterpret_cast<const char*>(kMagic), 4);
    put_u32(out, kVersion);

    const BytecodeProgram& program = artifact.program;
    if (program.functions.size() > kMaxItems || program.classes.size() > kMaxItems ||
        program.enums.size() > kMaxItems || program.selectors.size() > kMaxItems ||
        program.tests.size() > kMaxItems || artifact.sources.size() > kMaxItems) {
        error = "compiled artifact is too large";
        return false;
    }

    put_u32(out, static_cast<std::uint32_t>(program.functions.size()));
    for (const FunctionBytecode& function : program.functions) {
        put_string(out, function.name);
        put_i32(out, function.arity);
        put_i32(out, function.local_count);
        put_i32(out, function.capture_count);
        put_u32(out, function.file);
        put_type(out, function.return_type);
        put_u32(out, static_cast<std::uint32_t>(function.constants.size()));
        for (const ConstantValue& constant : function.constants) {
            put_constant(out, constant);
        }
        put_u32(out, static_cast<std::uint32_t>(function.code.size()));
        for (const Instruction& instruction : function.code) {
            put_u8(out, static_cast<std::uint8_t>(instruction.op));
            put_i32(out, instruction.a);
            put_i32(out, instruction.b);
            put_u32(out, instruction.offset);
        }
    }

    put_u32(out, static_cast<std::uint32_t>(program.classes.size()));
    for (const ClassBytecode& klass : program.classes) {
        put_string(out, klass.name);
        put_u8(out, klass.is_record ? 1 : 0);
        put_i32(out, klass.parent_index);
        put_i32(out, klass.field_count);
        put_i32(out, klass.ctor_arity);
        put_i32(out, klass.ctor_function_index);
        put_u32(out, static_cast<std::uint32_t>(klass.interface_ids.size()));
        for (int interface_id : klass.interface_ids) {
            put_i32(out, interface_id);
        }
        put_u32(out, static_cast<std::uint32_t>(klass.method_table.size()));
        for (int entry : klass.method_table) {
            put_i32(out, entry);
        }
    }

    put_u32(out, static_cast<std::uint32_t>(program.enums.size()));
    for (const EnumBytecode& enum_info : program.enums) {
        put_string(out, enum_info.name);
        put_u32(out, static_cast<std::uint32_t>(enum_info.values.size()));
        for (const std::string& value : enum_info.values) {
            put_string(out, value);
        }
    }

    put_u32(out, static_cast<std::uint32_t>(program.selectors.size()));
    for (const std::string& selector : program.selectors) {
        put_string(out, selector);
    }
    put_i32(out, program.interface_count);
    put_i32(out, program.main_index);

    put_u32(out, static_cast<std::uint32_t>(program.tests.size()));
    for (const TestInfo& test : program.tests) {
        put_string(out, test.name);
        put_i32(out, test.function_index);
    }

    put_u32(out, static_cast<std::uint32_t>(artifact.sources.size()));
    for (const SourceSnapshot& source : artifact.sources) {
        put_string(out, source.name);
        put_string(out, source.text);
    }
    return true;
}

std::optional<CompiledArtifact> decode_artifact(std::string_view bytes, std::string& error) {
    if (bytes.size() < 8) {
        error = "truncated bytecode artifact";
        return std::nullopt;
    }
    if (std::memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0) {
        error = "not a Vela bytecode artifact (bad magic)";
        return std::nullopt;
    }
    for (std::size_t i = 0; i < sizeof(kMagic); ++i) {
        if (bytes[i] != static_cast<char>(kMagic[i])) {
            error = "not a Vela bytecode artifact (bad magic)";
            return std::nullopt;
        }
    }
    // Re-read from byte 4 after the magic check.
    Reader body(bytes.substr(4));
    const std::uint32_t version = body.u32();
    if (!body.ok()) {
        error = body.error();
        return std::nullopt;
    }
    if (version != kVersion) {
        error = "unsupported Vela bytecode version " + std::to_string(version);
        return std::nullopt;
    }
    CompiledArtifact artifact;
    BytecodeProgram& program = artifact.program;

    const std::uint32_t function_count = body.count(1);
    program.functions.reserve(function_count);
    for (std::uint32_t i = 0; i < function_count; ++i) {
        FunctionBytecode function;
        function.name = body.str();
        function.arity = body.i32();
        function.local_count = body.i32();
        function.capture_count = body.i32();
        function.file = body.u32();
        function.return_type = read_type(body, 0);
        const std::uint32_t constant_count = body.count(1);
        function.constants.reserve(constant_count);
        for (std::uint32_t c = 0; c < constant_count && body.ok(); ++c) {
            function.constants.push_back(read_constant(body));
        }
        const std::uint32_t code_count = body.count(13);
        function.code.reserve(code_count);
        for (std::uint32_t c = 0; c < code_count && body.ok(); ++c) {
            Instruction instruction;
            const std::uint8_t op = body.u8();
            if (!body.ok()) {
                break;
            }
            if (op > static_cast<std::uint8_t>(OpCode::CallValue)) {
                body.fail("invalid opcode in bytecode");
                break;
            }
            instruction.op = static_cast<OpCode>(op);
            instruction.a = body.i32();
            instruction.b = body.i32();
            instruction.offset = body.u32();
            function.code.push_back(instruction);
        }
        program.functions.push_back(std::move(function));
    }

    const std::uint32_t class_count = body.count(1);
    program.classes.reserve(class_count);
    for (std::uint32_t i = 0; i < class_count; ++i) {
        ClassBytecode klass;
        klass.name = body.str();
        klass.is_record = body.boolean();
        klass.parent_index = body.i32();
        klass.field_count = body.i32();
        klass.ctor_arity = body.i32();
        klass.ctor_function_index = body.i32();
        const std::uint32_t interface_count = body.count(4);
        klass.interface_ids.reserve(interface_count);
        for (std::uint32_t j = 0; j < interface_count && body.ok(); ++j) {
            klass.interface_ids.push_back(body.i32());
        }
        const std::uint32_t table_size = body.count(4);
        klass.method_table.reserve(table_size);
        for (std::uint32_t m = 0; m < table_size && body.ok(); ++m) {
            klass.method_table.push_back(body.i32());
        }
        program.classes.push_back(std::move(klass));
    }

    const std::uint32_t enum_count = body.count(1);
    program.enums.reserve(enum_count);
    for (std::uint32_t i = 0; i < enum_count; ++i) {
        EnumBytecode enum_info;
        enum_info.name = body.str();
        const std::uint32_t value_count = body.count(1);
        enum_info.values.reserve(value_count);
        for (std::uint32_t v = 0; v < value_count && body.ok(); ++v) {
            enum_info.values.push_back(body.str());
        }
        program.enums.push_back(std::move(enum_info));
    }

    const std::uint32_t selector_count = body.count(1);
    program.selectors.reserve(selector_count);
    for (std::uint32_t i = 0; i < selector_count && body.ok(); ++i) {
        program.selectors.push_back(body.str());
    }
    program.interface_count = body.i32();
    if (program.interface_count < 0 ||
        static_cast<std::uint32_t>(program.interface_count) > kMaxItems) {
        body.fail("invalid interface count in bytecode");
    }
    program.main_index = body.i32();

    const std::uint32_t test_count = body.count(1);
    program.tests.reserve(test_count);
    for (std::uint32_t i = 0; i < test_count && body.ok(); ++i) {
        TestInfo test;
        test.name = body.str();
        test.function_index = body.i32();
        if (!body.ok()) {
            break;
        }
        if (test.function_index < 0 ||
            static_cast<std::size_t>(test.function_index) >= program.functions.size()) {
            body.fail("test function index out of range in bytecode");
            break;
        }
        program.tests.push_back(std::move(test));
    }

    const std::uint32_t source_count = body.count(1);
    artifact.sources.reserve(source_count);
    for (std::uint32_t i = 0; i < source_count && body.ok(); ++i) {
        SourceSnapshot source;
        source.name = body.str();
        source.text = body.str();
        artifact.sources.push_back(std::move(source));
    }

    if (body.ok()) {
        for (const ClassBytecode& klass : program.classes) {
            for (int interface_id : klass.interface_ids) {
                if (interface_id < 0 || interface_id >= program.interface_count) {
                    body.fail("class interface id out of range in bytecode");
                    break;
                }
            }
            if (!body.ok()) {
                break;
            }
        }
    }
    if (!body.ok()) {
        error = body.error();
        return std::nullopt;
    }
    if (body.remaining() != 0) {
        error = "trailing bytes after compiled artifact";
        return std::nullopt;
    }
    return artifact;
}

} // namespace vela
