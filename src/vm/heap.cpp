#include "vm/heap.hpp"

#include <algorithm>
#include <utility>

namespace vela {

Heap::Heap(std::size_t initial_threshold)
    : next_collection_(std::max<std::size_t>(initial_threshold, 1)),
      initial_threshold_(std::max<std::size_t>(initial_threshold, 1)) {}

StringObj* Heap::allocate_string(std::string data) {
    auto object = std::make_unique<StringObj>(std::move(data));
    StringObj* raw = object.get();
    bytes_allocated_ += object_size(*raw);
    objects_.push_back(std::move(object));
    return raw;
}

ListObj* Heap::allocate_list() {
    auto object = std::make_unique<ListObj>();
    ListObj* raw = object.get();
    bytes_allocated_ += object_size(*raw);
    objects_.push_back(std::move(object));
    return raw;
}

InstanceObj* Heap::allocate_instance(int class_id, std::size_t field_count, std::string type_name,
                                     bool is_record) {
    auto object =
        std::make_unique<InstanceObj>(class_id, field_count, std::move(type_name), is_record);
    InstanceObj* raw = object.get();
    bytes_allocated_ += object_size(*raw);
    objects_.push_back(std::move(object));
    return raw;
}

EnumObj* Heap::allocate_enum(int enum_index, int value_index, std::string display) {
    auto object = std::make_unique<EnumObj>(enum_index, value_index, std::move(display));
    EnumObj* raw = object.get();
    bytes_allocated_ += object_size(*raw);
    objects_.push_back(std::move(object));
    return raw;
}

ResultObj* Heap::allocate_result(bool ok, Value payload) {
    auto object = std::make_unique<ResultObj>(ok, std::move(payload));
    ResultObj* raw = object.get();
    bytes_allocated_ += object_size(*raw);
    objects_.push_back(std::move(object));
    return raw;
}

ClosureObj* Heap::allocate_closure(int function_index, std::vector<Value> captures) {
    auto object = std::make_unique<ClosureObj>(function_index, std::move(captures));
    ClosureObj* raw = object.get();
    bytes_allocated_ += object_size(*raw);
    objects_.push_back(std::move(object));
    return raw;
}

std::size_t Heap::object_size(const GcObject& object) {
    switch (object.kind) {
        case GcKind::String: {
            const auto& string = static_cast<const StringObj&>(object);
            return sizeof(StringObj) + string.data.capacity();
        }
        case GcKind::List: {
            const auto& list = static_cast<const ListObj&>(object);
            return sizeof(ListObj) + list.items.capacity() * sizeof(Value);
        }
        case GcKind::Instance: {
            const auto& instance = static_cast<const InstanceObj&>(object);
            return sizeof(InstanceObj) + instance.type_name.capacity() +
                   instance.fields.capacity() * sizeof(Value);
        }
        case GcKind::Enum: {
            const auto& enum_value = static_cast<const EnumObj&>(object);
            return sizeof(EnumObj) + enum_value.display.capacity();
        }
        case GcKind::Result:
            return sizeof(ResultObj);
        case GcKind::Closure: {
            const auto& closure = static_cast<const ClosureObj&>(object);
            return sizeof(ClosureObj) + closure.captures.capacity() * sizeof(Value);
        }
    }
    return sizeof(GcObject);
}

void Heap::mark_object(GcObject* object) {
    if (object == nullptr || object->marked) {
        return;
    }
    object->marked = true;
    worklist_.push_back(object);
}

void Heap::mark(const Value& value) {
    if (const auto* string = std::get_if<StringObj*>(&value)) {
        mark_object(*string);
        return;
    }
    if (const auto* list = std::get_if<ListObj*>(&value)) {
        mark_object(*list);
        return;
    }
    if (const auto* instance = std::get_if<InstanceObj*>(&value)) {
        mark_object(*instance);
        return;
    }
    if (const auto* enum_value = std::get_if<EnumObj*>(&value)) {
        mark_object(*enum_value);
        return;
    }
    if (const auto* result = std::get_if<ResultObj*>(&value)) {
        mark_object(*result);
        return;
    }
    if (const auto* closure = std::get_if<ClosureObj*>(&value)) {
        mark_object(*closure);
    }
}

void Heap::trace_worklist() {
    while (!worklist_.empty()) {
        GcObject* object = worklist_.back();
        worklist_.pop_back();
        switch (object->kind) {
            case GcKind::String:
                break;
            case GcKind::List: {
                auto& list = static_cast<ListObj&>(*object);
                for (const Value& item : list.items) {
                    mark(item);
                }
                break;
            }
            case GcKind::Instance: {
                auto& instance = static_cast<InstanceObj&>(*object);
                for (const Value& field : instance.fields) {
                    mark(field);
                }
                break;
            }
            case GcKind::Enum:
                break;
            case GcKind::Result: {
                auto& result = static_cast<ResultObj&>(*object);
                mark(result.payload);
                break;
            }
            case GcKind::Closure: {
                auto& closure = static_cast<ClosureObj&>(*object);
                for (const Value& capture : closure.captures) {
                    mark(capture);
                }
                break;
            }
        }
    }
}

void Heap::collect(const std::function<void(Heap&)>& visit_roots) {
    worklist_.clear();
    visit_roots(*this);
    trace_worklist();

    std::vector<std::unique_ptr<GcObject>> survivors;
    survivors.reserve(objects_.size());
    std::size_t live_bytes = 0;
    for (std::unique_ptr<GcObject>& object : objects_) {
        if (object->marked) {
            object->marked = false;
            live_bytes += object_size(*object);
            survivors.push_back(std::move(object));
        }
    }
    objects_.swap(survivors);
    bytes_allocated_ = live_bytes;
    const std::size_t grown = live_bytes > (static_cast<std::size_t>(-1) / 2)
                                  ? static_cast<std::size_t>(-1)
                                  : live_bytes * 2;
    next_collection_ = std::max(initial_threshold_, grown);
    ++collections_;
}

void Heap::reset() {
    objects_.clear();
    worklist_.clear();
    bytes_allocated_ = 0;
    next_collection_ = initial_threshold_;
    collections_ = 0;
}

namespace {

std::string format_value(const Value& value, int depth) {
    if (std::holds_alternative<NullValue>(value)) {
        return "null";
    }
    if (const auto* unit = std::get_if<Unit>(&value)) {
        (void)unit;
        return "()";
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*integer);
    }
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return *boolean ? "true" : "false";
    }
    if (const auto* string = std::get_if<StringObj*>(&value)) {
        return *string == nullptr ? std::string() : (*string)->data;
    }
    if (const auto* list = std::get_if<ListObj*>(&value)) {
        if (*list == nullptr) {
            return "[]";
        }
        if (depth >= 8) {
            return "[...]";
        }
        std::string out = "[";
        for (std::size_t i = 0; i < (*list)->items.size(); ++i) {
            if (i != 0) {
                out += ", ";
            }
            out += format_value((*list)->items[i], depth + 1);
        }
        out += "]";
        return out;
    }
    if (const auto* instance = std::get_if<InstanceObj*>(&value)) {
        InstanceObj* object = *instance;
        if (object == nullptr) {
            return "<instance>";
        }
        if (!object->is_record) {
            return "<instance>";
        }
        if (depth >= 8) {
            return object->type_name + "(...)";
        }
        std::string out = object->type_name + "(";
        for (std::size_t i = 0; i < object->fields.size(); ++i) {
            if (i != 0) {
                out += ", ";
            }
            out += format_value(object->fields[i], depth + 1);
        }
        out += ")";
        return out;
    }
    if (const auto* enum_value = std::get_if<EnumObj*>(&value)) {
        return *enum_value == nullptr ? std::string("<enum>") : (*enum_value)->display;
    }
    if (const auto* result = std::get_if<ResultObj*>(&value)) {
        ResultObj* object = *result;
        if (object == nullptr) {
            return "<result>";
        }
        const std::string prefix = object->ok ? "Ok(" : "Err(";
        if (depth >= 8) {
            return prefix + "...)";
        }
        return prefix + format_value(object->payload, depth + 1) + ")";
    }
    if (std::holds_alternative<ClosureObj*>(value)) {
        return "<func>";
    }
    return {};
}

bool values_equal_at(const Value& lhs, const Value& rhs, int depth) {
    if (lhs.index() != rhs.index()) {
        return false;
    }
    if (const auto* left = std::get_if<StringObj*>(&lhs)) {
        StringObj* left_obj = *left;
        StringObj* right_obj = std::get<StringObj*>(rhs);
        if (left_obj == nullptr || right_obj == nullptr) {
            return left_obj == right_obj;
        }
        return left_obj->data == right_obj->data;
    }
    if (const auto* left = std::get_if<ListObj*>(&lhs)) {
        // Lists compare by identity; structural list equality is not exposed.
        return *left == std::get<ListObj*>(rhs);
    }
    if (const auto* left = std::get_if<InstanceObj*>(&lhs)) {
        InstanceObj* left_obj = *left;
        InstanceObj* right_obj = std::get<InstanceObj*>(rhs);
        if (left_obj == right_obj) {
            return true;
        }
        if (left_obj == nullptr || right_obj == nullptr) {
            return false;
        }
        if (!left_obj->is_record || !right_obj->is_record ||
            left_obj->class_id != right_obj->class_id) {
            return false; // non-record instances keep identity semantics
        }
        if (depth >= 64 || left_obj->fields.size() != right_obj->fields.size()) {
            return false;
        }
        for (std::size_t i = 0; i < left_obj->fields.size(); ++i) {
            if (!values_equal_at(left_obj->fields[i], right_obj->fields[i], depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (const auto* left = std::get_if<EnumObj*>(&lhs)) {
        EnumObj* right = std::get<EnumObj*>(rhs);
        if (*left == nullptr || right == nullptr) {
            return *left == right;
        }
        return (*left)->enum_index == right->enum_index &&
               (*left)->value_index == right->value_index;
    }
    if (const auto* left = std::get_if<ResultObj*>(&lhs)) {
        return *left == std::get<ResultObj*>(rhs);
    }
    if (const auto* left = std::get_if<ClosureObj*>(&lhs)) {
        return *left == std::get<ClosureObj*>(rhs);
    }
    return lhs == rhs;
}

} // namespace

std::string value_to_string(const Value& value) {
    return format_value(value, 0);
}

bool runtime_values_equal(const Value& lhs, const Value& rhs) {
    return values_equal_at(lhs, rhs, 0);
}

} // namespace vela
