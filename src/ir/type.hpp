#pragma once

#include <string>

namespace vela {

enum class TypeKind { Error, Unit, Int, Bool, String };

inline const char* type_kind_name(TypeKind kind) {
    switch (kind) {
        case TypeKind::Error:
            return "<error>";
        case TypeKind::Unit:
            return "Void";
        case TypeKind::Int:
            return "Int";
        case TypeKind::Bool:
            return "Bool";
        case TypeKind::String:
            return "String";
    }
    return "<error>";
}

// A language-level type. M1 has only primitives and Void; generics and
// user-defined nominal types extend this later.
struct Type {
    TypeKind kind = TypeKind::Error;

    static constexpr Type error() { return Type{TypeKind::Error}; }
    static constexpr Type unit() { return Type{TypeKind::Unit}; }
    static constexpr Type int_type() { return Type{TypeKind::Int}; }
    static constexpr Type bool_type() { return Type{TypeKind::Bool}; }
    static constexpr Type string_type() { return Type{TypeKind::String}; }

    const char* name() const { return type_kind_name(kind); }
    bool is_error() const { return kind == TypeKind::Error; }
    bool is_unit() const { return kind == TypeKind::Unit; }
    bool is_valid() const { return kind != TypeKind::Error; }
    bool is_printable() const {
        return kind == TypeKind::Int || kind == TypeKind::Bool || kind == TypeKind::String;
    }

    bool operator==(const Type&) const = default;
};

} // namespace vela
