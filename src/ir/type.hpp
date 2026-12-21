#pragma once

#include <memory>
#include <string>

namespace vela {

enum class TypeKind { Error, Unit, Int, Bool, String, List, Class, Interface, Enum, Never };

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
        case TypeKind::Class:
            return "Class";
        case TypeKind::Interface:
            return "Interface";
        case TypeKind::Enum:
            return "Enum";
        case TypeKind::Never:
            return "Never";
    }
    return "<error>";
}

// A language-level type. Primitive types are lightweight values; composite
// types (List<T>) own a shared, immutable element type; class and interface
// types carry their nominal name. Type stays cheap to copy and compares
// structurally (nominal identity is by name).
struct Type {
    TypeKind kind = TypeKind::Error;
    std::shared_ptr<const Type> element; // only meaningful when kind == List
    std::string class_name;              // class or interface name for nominal types
    bool record = false;                 // true when kind == Class names a record

    static Type error() { return Type{TypeKind::Error, {}, {}, false}; }
    static Type unit() { return Type{TypeKind::Unit, {}, {}, false}; }
    static Type int_type() { return Type{TypeKind::Int, {}, {}, false}; }
    static Type bool_type() { return Type{TypeKind::Bool, {}, {}, false}; }
    static Type string_type() { return Type{TypeKind::String, {}, {}, false}; }
    // The bottom type of expressions that never produce a value (e.g. panic).
    static Type never() { return Type{TypeKind::Never, {}, {}, false}; }

    static Type list_of(const Type& element_type) {
        return Type{TypeKind::List, std::make_shared<Type>(element_type), {}, false};
    }

    static Type class_type(std::string name, bool is_record = false) {
        return Type{TypeKind::Class, {}, std::move(name), is_record};
    }

    static Type interface_type(std::string name) {
        return Type{TypeKind::Interface, {}, std::move(name), false};
    }

    static Type enum_type(std::string name) {
        return Type{TypeKind::Enum, {}, std::move(name), false};
    }

    Type element_type() const {
        return kind == TypeKind::List && element ? *element : Type::error();
    }

    bool is_error() const { return kind == TypeKind::Error; }
    bool is_unit() const { return kind == TypeKind::Unit; }
    bool is_valid() const { return kind != TypeKind::Error; }
    bool is_list() const { return kind == TypeKind::List; }
    bool is_class() const { return kind == TypeKind::Class; }
    bool is_record() const { return kind == TypeKind::Class && record; }
    bool is_interface() const { return kind == TypeKind::Interface; }
    bool is_enum() const { return kind == TypeKind::Enum; }
    bool is_never() const { return kind == TypeKind::Never; }
    bool is_nominal() const {
        return kind == TypeKind::Class || kind == TypeKind::Interface || kind == TypeKind::Enum;
    }

    // Types that can be rendered to text by print/println/toString and string
    // interpolation.
    bool is_printable() const {
        return kind == TypeKind::Int || kind == TypeKind::Bool || kind == TypeKind::String ||
               kind == TypeKind::List || kind == TypeKind::Enum ||
               (kind == TypeKind::Class && record);
    }

    // Types that support == and !=. Lists and class instances compare by
    // identity at runtime, but reference equality is deliberately not exposed
    // until its semantics are fixed.
    bool is_equality_comparable() const {
        return kind == TypeKind::Int || kind == TypeKind::Bool || kind == TypeKind::String ||
               kind == TypeKind::Enum || (kind == TypeKind::Class && record);
    }

    std::string name() const {
        if (kind == TypeKind::List) {
            return "List<" + element_type().name() + ">";
        }
        if (kind == TypeKind::Class || kind == TypeKind::Interface || kind == TypeKind::Enum) {
            return class_name;
        }
        return type_kind_name(kind);
    }

    bool operator==(const Type& other) const {
        if (kind != other.kind) {
            return false;
        }
        if (kind == TypeKind::List) {
            return element_type() == other.element_type();
        }
        if (kind == TypeKind::Class || kind == TypeKind::Interface || kind == TypeKind::Enum) {
            return class_name == other.class_name;
        }
        return true;
    }
};

} // namespace vela
