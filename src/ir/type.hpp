#pragma once

#include <memory>
#include <string>

namespace vela {

enum class TypeKind { Error, Unit, Int, Bool, String, List };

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
    }
    return "<error>";
}

// A language-level type. Primitive types are lightweight values; composite
// types (currently List<T>) own a shared, immutable element type so Type stays
// cheap to copy and compare structurally. User-defined nominal types and
// function types will extend this in later milestones.
struct Type {
    TypeKind kind = TypeKind::Error;
    std::shared_ptr<const Type> element; // only meaningful when kind == List

    static Type error() { return Type{TypeKind::Error, {}}; }
    static Type unit() { return Type{TypeKind::Unit, {}}; }
    static Type int_type() { return Type{TypeKind::Int, {}}; }
    static Type bool_type() { return Type{TypeKind::Bool, {}}; }
    static Type string_type() { return Type{TypeKind::String, {}}; }

    static Type list_of(const Type& element_type) {
        return Type{TypeKind::List, std::make_shared<Type>(element_type)};
    }

    Type element_type() const {
        return kind == TypeKind::List && element ? *element : Type::error();
    }

    bool is_error() const { return kind == TypeKind::Error; }
    bool is_unit() const { return kind == TypeKind::Unit; }
    bool is_valid() const { return kind != TypeKind::Error; }
    bool is_list() const { return kind == TypeKind::List; }

    // Types that can be rendered to text by print/println/toString and string
    // interpolation.
    bool is_printable() const {
        return kind == TypeKind::Int || kind == TypeKind::Bool || kind == TypeKind::String ||
               kind == TypeKind::List;
    }

    // Types that support == and !=. Lists compare by identity at runtime but
    // list equality is deliberately not exposed until its semantics are fixed.
    bool is_equality_comparable() const {
        return kind == TypeKind::Int || kind == TypeKind::Bool || kind == TypeKind::String;
    }

    std::string name() const {
        if (kind == TypeKind::List) {
            return "List<" + element_type().name() + ">";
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
        return true;
    }
};

} // namespace vela
