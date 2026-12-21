#pragma once

#include "ir/value.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vela {

enum class GcKind : std::uint8_t { String, List, Instance, Enum, Result, Closure };

// Base class for every heap object. Objects are owned by Heap and addressed by
// non-owning pointers inside Values; the collector frees unreachable objects.
class GcObject {
public:
    GcKind kind;
    bool marked = false;

    explicit GcObject(GcKind kind) : kind(kind) {}
    virtual ~GcObject() = default;
    GcObject(const GcObject&) = delete;
    GcObject& operator=(const GcObject&) = delete;
    GcObject(GcObject&&) = delete;
    GcObject& operator=(GcObject&&) = delete;
};

// Immutable UTF-8 byte string.
class StringObj final : public GcObject {
public:
    std::string data;

    explicit StringObj(std::string data) : GcObject(GcKind::String), data(std::move(data)) {}
};

// Growable list of runtime values. The element type, if any, is enforced by
// the type checker; the runtime stores Values.
class ListObj final : public GcObject {
public:
    std::vector<Value> items;

    ListObj() : GcObject(GcKind::List) {}
};

// A class instance: `class_id` indexes BytecodeProgram::classes, and `fields`
// holds one Value per field in declaration order.
class InstanceObj final : public GcObject {
public:
    int class_id = -1;
    bool is_record = false;
    std::string type_name;
    std::vector<Value> fields;

    InstanceObj(int class_id, std::size_t field_count, std::string type_name, bool is_record)
        : GcObject(GcKind::Instance),
          class_id(class_id),
          is_record(is_record),
          type_name(std::move(type_name)),
          fields(field_count, Value{Unit{}}) {}
};

// An enum constant value. Equality is structural by (enum_index, value_index),
// so separately materialized constants compare equal.
class EnumObj final : public GcObject {
public:
    int enum_index = -1;
    int value_index = -1;
    std::string display; // e.g. "Color.Red"

    EnumObj(int enum_index, int value_index, std::string display)
        : GcObject(GcKind::Enum),
          enum_index(enum_index),
          value_index(value_index),
          display(std::move(display)) {}
};

// A Result<T, E> value: either Ok(payload) or Err(payload). The payload is a
// runtime Value enforced by the type checker and traced by the GC.
class ResultObj final : public GcObject {
public:
    bool ok = true;
    Value payload;

    ResultObj(bool ok, Value payload)
        : GcObject(GcKind::Result), ok(ok), payload(std::move(payload)) {}
};

// A first-class function value: a reference to a compiled function plus the
// captured values passed as that function's leading parameters.
class ClosureObj final : public GcObject {
public:
    int function_index = -1;
    std::vector<Value> captures;

    ClosureObj(int function_index, std::vector<Value> captures)
        : GcObject(GcKind::Closure),
          function_index(function_index),
          captures(std::move(captures)) {}
};

// A precise, non-moving mark-and-sweep heap.
//
// Collection is driven by the VM at instruction boundaries: the VM calls
// Heap::collect with a visitor that marks its roots. During a single bytecode
// instruction the heap never collects, so raw pointers held in local C++
// variables are safe for the duration of that instruction.
//
// `objects_` owns every allocation via unique_ptr, which guarantees cleanup on
// destruction and makes sweeping a simple partition; raw pointers handed to
// callers are non-owning and remain valid for as long as the object is
// reachable from a root.
class Heap {
public:
    explicit Heap(std::size_t initial_threshold = 1024 * 1024);

    StringObj* allocate_string(std::string data);
    ListObj* allocate_list();
    InstanceObj* allocate_instance(int class_id, std::size_t field_count, std::string type_name,
                                   bool is_record);
    EnumObj* allocate_enum(int enum_index, int value_index, std::string display);
    ResultObj* allocate_result(bool ok, Value payload);
    ClosureObj* allocate_closure(int function_index, std::vector<Value> captures);

    // Marks everything reachable from the roots visited by `visit_roots`, then
    // frees unmarked objects. `visit_roots` must call `mark()` for every root.
    void collect(const std::function<void(Heap&)>& visit_roots);

    void mark(const Value& value);

    bool should_collect() const { return bytes_allocated_ >= next_collection_; }
    std::size_t object_count() const { return objects_.size(); }
    std::size_t bytes_allocated() const { return bytes_allocated_; }
    std::size_t collections() const { return collections_; }

    // Drops all objects and resets accounting. Only valid when no Values
    // referencing the heap remain alive.
    void reset();

private:
    void mark_object(GcObject* object);
    void trace_worklist();
    static std::size_t object_size(const GcObject& object);

    std::vector<std::unique_ptr<GcObject>> objects_;
    std::vector<GcObject*> worklist_;
    std::size_t bytes_allocated_ = 0;
    std::size_t next_collection_ = 0;
    std::size_t initial_threshold_ = 0;
    std::size_t collections_ = 0;
};

inline StringObj* as_string(const Value& value) {
    auto* slot = std::get_if<StringObj*>(&value);
    return slot == nullptr ? nullptr : *slot;
}

inline ListObj* as_list(const Value& value) {
    auto* slot = std::get_if<ListObj*>(&value);
    return slot == nullptr ? nullptr : *slot;
}

inline bool is_string(const Value& value) {
    return as_string(value) != nullptr;
}

inline bool is_list(const Value& value) {
    return as_list(value) != nullptr;
}

inline InstanceObj* as_instance(const Value& value) {
    auto* slot = std::get_if<InstanceObj*>(&value);
    return slot == nullptr ? nullptr : *slot;
}

inline bool is_instance(const Value& value) {
    return as_instance(value) != nullptr;
}

inline EnumObj* as_enum(const Value& value) {
    auto* slot = std::get_if<EnumObj*>(&value);
    return slot == nullptr ? nullptr : *slot;
}

inline bool is_enum(const Value& value) {
    return as_enum(value) != nullptr;
}

inline ResultObj* as_result(const Value& value) {
    auto* slot = std::get_if<ResultObj*>(&value);
    return slot == nullptr ? nullptr : *slot;
}

inline bool is_result(const Value& value) {
    return as_result(value) != nullptr;
}

inline ClosureObj* as_closure(const Value& value) {
    auto* slot = std::get_if<ClosureObj*>(&value);
    return slot == nullptr ? nullptr : *slot;
}

inline bool is_closure(const Value& value) {
    return as_closure(value) != nullptr;
}

// Value formatting for print/println and string interpolation.
std::string value_to_string(const Value& value);

// Guest-language equality: structural for strings, reference identity for
// lists, value equality for primitives.
bool runtime_values_equal(const Value& lhs, const Value& rhs);

} // namespace vela
