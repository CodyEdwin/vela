#pragma once

#include <memory>
#include <string>

namespace vela {

enum class TypeKind { Error, Unit, Int, Bool, String, List, Result, Class, Interface, Enum, Null, Never };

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
        case TypeKind::List:
            return "List";
        case TypeKind::Result:
            return "Result";
        case TypeKind::Class:
            return "Class";
        case TypeKind::Interface:
            return "Interface";
        case TypeKind::Enum:
            return "Enum";
        case TypeKind::Null:
            return "null";
        case TypeKind::Never:
            return "Never";
    }
    return "<error>";
}

// A language-level type. Primitive types are lightweight values; composite
// types (List<T>) own a shared, immutable element type; class and interface
// types carry their nominal name. Type stays cheap to copy and compares
// structurally (nominal identity is by name).
//
// Nullable reference types (e.g. `String?`) share the base kind with their
// non-nullable counterpart and set `nullable`. A nullable type cannot be used
// directly where a non-nullable value is required; `is_list()`, `is_class()`,
// etc. therefore report false for nullable types, while `kind` still identifies
// the underlying family for assignability and printing names.
struct Type {
    TypeKind kind = TypeKind::Error;
    std::shared_ptr<const Type> element; // List<T> element or Result<T, E> success type
    std::string class_name;              // class or interface name for nominal types
    bool record = false;                 // true when kind == Class names a record
    bool nullable = false;               // true for reference types written with '?'
    std::shared_ptr<const Type> error_element; // Result<T, E> error type

    static Type error() { return Type{TypeKind::Error, {}, {}, false, false, {}}; }
    static Type unit() { return Type{TypeKind::Unit, {}, {}, false, false, {}}; }
    static Type int_type() { return Type{TypeKind::Int, {}, {}, false, false, {}}; }
    static Type bool_type() { return Type{TypeKind::Bool, {}, {}, false, false, {}}; }
    static Type string_type() { return Type{TypeKind::String, {}, {}, false, false, {}}; }
    static Type null_type() { return Type{TypeKind::Null, {}, {}, false, false, {}}; }
    // The bottom type of expressions that never produce a value (e.g. panic).
    static Type never() { return Type{TypeKind::Never, {}, {}, false, false, {}}; }

    static Type list_of(const Type& element_type) {
        return Type{TypeKind::List, std::make_shared<Type>(element_type), {}, false, false, {}};
    }

    static Type result_of(const Type& success_type, const Type& error_type) {
        Type type{TypeKind::Result, std::make_shared<Type>(success_type), {}, false, false, {}};
        type.error_element = std::make_shared<Type>(error_type);
        return type;
    }

    static Type class_type(std::string name, bool is_record = false) {
        return Type{TypeKind::Class, {}, std::move(name), is_record, false, {}};
    }

    static Type interface_type(std::string name) {
        return Type{TypeKind::Interface, {}, std::move(name), false, false, {}};
    }

    static Type enum_type(std::string name) {
        return Type{TypeKind::Enum, {}, std::move(name), false, false, {}};
    }

    Type non_nullable() const {
        Type copy = *this;
        copy.nullable = false;
        return copy;
    }

    Type as_nullable() const {
        Type copy = *this;
        if (can_be_nullable()) {
            copy.nullable = true;
        }
        return copy;
    }

    Type element_type() const {
        return kind == TypeKind::List && element ? *element : Type::error();
    }

    Type result_value_type() const {
        return kind == TypeKind::Result && element ? *element : Type::error();
    }

    Type result_error_type() const {
        return kind == TypeKind::Result && error_element ? *error_element : Type::error();
    }

    bool is_error() const { return kind == TypeKind::Error; }
    bool is_unit() const { return kind == TypeKind::Unit && !nullable; }
    bool is_valid() const { return kind != TypeKind::Error; }
    bool is_null() const { return kind == TypeKind::Null; }
    bool is_nullable() const { return nullable; }
    bool is_never() const { return kind == TypeKind::Never; }
    // Whether a trailing '?' may be written on this type.
    bool can_be_nullable() const {
        return kind == TypeKind::String || kind == TypeKind::List || kind == TypeKind::Result ||
               kind == TypeKind::Class || kind == TypeKind::Interface || kind == TypeKind::Enum;
    }
    // Nullable or not, this is a reference-like type that can hold null.
    bool is_nullable_reference() const { return nullable && can_be_nullable(); }

    // The accessors below only succeed for non-nullable values; callers that
    // need to report nullable misuse should check is_nullable() first.
    bool is_list() const { return kind == TypeKind::List && !nullable; }
    bool is_result() const { return kind == TypeKind::Result && !nullable; }
    bool is_class() const { return kind == TypeKind::Class && !nullable; }
    bool is_record() const { return kind == TypeKind::Class && record && !nullable; }
    bool is_interface() const { return kind == TypeKind::Interface && !nullable; }
    bool is_enum() const { return kind == TypeKind::Enum && !nullable; }
    bool is_nominal() const {
        return kind == TypeKind::Class || kind == TypeKind::Interface || kind == TypeKind::Enum;
    }

    // Types that can be rendered to text by print/println/toString and string
    // interpolation. Nullable types must be narrowed or unwrapped first.
    bool is_printable() const {
        return !nullable && (kind == TypeKind::Int || kind == TypeKind::Bool ||
                             kind == TypeKind::String || kind == TypeKind::List ||
                             kind == TypeKind::Result || kind == TypeKind::Enum ||
                             (kind == TypeKind::Class && record));
    }

    // Types that support == and !=. Lists and class instances compare by
    // identity at runtime, but reference equality is deliberately not exposed
    // until its semantics are fixed. Nullable equality is handled separately by
    // the type checker for null tests and nullable value comparisons.
    bool is_equality_comparable() const {
        return !nullable && (kind == TypeKind::Int || kind == TypeKind::Bool ||
                             kind == TypeKind::String || kind == TypeKind::Enum ||
                             (kind == TypeKind::Class && record));
    }

    std::string name() const {
        std::string base;
        if (kind == TypeKind::List) {
            base = "List<" + element_type().name() + ">";
        } else if (kind == TypeKind::Result) {
            base = "Result<" + result_value_type().name() + ", " +
                   result_error_type().name() + ">";
        } else if (kind == TypeKind::Class || kind == TypeKind::Interface ||
                   kind == TypeKind::Enum) {
            base = class_name;
        } else {
            base = type_kind_name(kind);
        }
        if (nullable) {
            base += "?";
        }
        return base;
    }

    bool operator==(const Type& other) const {
        if (kind != other.kind || nullable != other.nullable) {
            return false;
        }
        if (kind == TypeKind::List) {
            return element_type() == other.element_type();
        }
        if (kind == TypeKind::Result) {
            return result_value_type() == other.result_value_type() &&
                   result_error_type() == other.result_error_type();
        }
        if (kind == TypeKind::Class || kind == TypeKind::Interface || kind == TypeKind::Enum) {
            return class_name == other.class_name && record == other.record;
        }
        return true;
    }
};

} // namespace vela
