#include "front/sema.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <unordered_set>
#include <string_view>
#include <utility>

namespace vela {

namespace {

std::size_t edit_distance(std::string_view a, std::string_view b) {
    const std::size_t n = a.size();
    const std::size_t m = b.size();
    std::vector<std::size_t> previous(m + 1);
    std::vector<std::size_t> current(m + 1);
    for (std::size_t j = 0; j <= m; ++j) {
        previous[j] = j;
    }
    for (std::size_t i = 1; i <= n; ++i) {
        current[0] = i;
        for (std::size_t j = 1; j <= m; ++j) {
            const std::size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost});
        }
        std::swap(previous, current);
    }
    return previous[m];
}

std::string suggest(std::string_view target, const std::vector<std::string>& candidates) {
    if (target.empty()) {
        return {};
    }
    const std::size_t max_distance = target.size() <= 4 ? 1 : 2;
    std::string best;
    std::size_t best_distance = max_distance + 1;
    for (const std::string& candidate : candidates) {
        const std::size_t distance = edit_distance(target, candidate);
        if (distance < best_distance || (distance == best_distance && !best.empty() && candidate < best)) {
            best_distance = distance;
            best = candidate;
        }
    }
    return best_distance <= max_distance ? best : std::string{};
}

std::optional<BuiltinKind> builtin_kind(std::string_view name) {
    if (name == "print") {
        return BuiltinKind::Print;
    }
    if (name == "println") {
        return BuiltinKind::Println;
    }
    if (name == "toString") {
        return BuiltinKind::ToString;
    }
    if (name == "len") {
        return BuiltinKind::Len;
    }
    if (name == "push") {
        return BuiltinKind::Push;
    }
    if (name == "panic") {
        return BuiltinKind::Panic;
    }
    if (name == "assert") {
        return BuiltinKind::Assert;
    }
    if (name == "Ok") {
        return BuiltinKind::Ok;
    }
    if (name == "Err") {
        return BuiltinKind::Err;
    }
    return std::nullopt;
}

std::string generic_specialization_name(const std::string& base,
                                         const std::vector<Type>& type_args) {
    std::string out = base + "<";
    for (std::size_t i = 0; i < type_args.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += type_args[i].name();
    }
    out += ">";
    return out;
}

std::string plural_arguments(std::size_t count) {
    return std::to_string(count) + (count == 1 ? " argument" : " arguments");
}

const char* printable_types() {
    return "Int, Bool, String, List, Result, Enum, or Record";
}

std::string package_of(const std::string& qualified_name) {
    const std::size_t dot = qualified_name.rfind('.');
    return dot == std::string::npos ? std::string{} : qualified_name.substr(0, dot);
}

} // namespace

TypeChecker::TypeChecker(const SourceManager& sources, DiagnosticBag& diagnostics)
    : sources_(sources), diagnostics_(diagnostics) {}

std::optional<HirProgram> TypeChecker::check(const Program& program, bool require_main,
                                             const std::string& main_name) {
    main_name_ = main_name;
    functions_.clear();
    function_index_.clear();
    classes_.clear();
    class_index_.clear();
    interfaces_.clear();
    interface_index_.clear();
    enums_.clear();
    enum_index_.clear();
    record_class_indices_.clear();
    lambda_functions_.clear();
    next_lambda_id_ = 0;
    generic_instances_.clear();
    pending_generic_calls_.clear();
    generic_instance_cache_.clear();
    next_generic_instance_to_check_ = 0;
    type_substitutions_.clear();
    main_index_ = -1;

    // Pass 1: register enum, interface, class, and record names so types and
    // constructors can refer to declarations later in the file.
    for (const EnumDecl& decl : program.enums) {
        register_enum_shell(decl);
    }
    for (const InterfaceDecl& decl : program.interfaces) {
        register_interface_shell(decl);
    }
    for (const ClassDecl& decl : program.classes) {
        register_class_shell(decl);
    }
    for (const RecordDecl& decl : program.records) {
        record_class_indices_.push_back(static_cast<int>(classes_.size()));
        register_record_shell(decl);
    }
    // Pass 2: top-level functions.
    for (const FunctionDecl& decl : program.functions) {
        register_function(decl);
    }
    // Pass 3: enum values, interface signatures, then class/record members.
    for (std::size_t i = 0; i < program.enums.size(); ++i) {
        register_enum_values(program.enums[i], static_cast<int>(i));
    }
    for (std::size_t i = 0; i < program.interfaces.size(); ++i) {
        register_interface_members(program.interfaces[i], static_cast<int>(i));
    }
    for (std::size_t i = 0; i < program.classes.size(); ++i) {
        register_class_members(program.classes[i], static_cast<int>(i));
    }
    for (std::size_t i = 0; i < program.records.size(); ++i) {
        register_record_members(program.records[i], record_class_indices_[i]);
    }
    finalize_interfaces();
    finalize_class_hierarchy();
    finalize_sealed_types();
    check_program_main(require_main);

    HirProgram hir;
    hir.functions.reserve(functions_.size());
    for (const FunctionInfo& info : functions_) {
        switch (info.kind) {
            case FunctionKind::TopLevel:
                if (info.is_generic) {
                    HirFunction placeholder;
                    placeholder.name = "<generic:" + info.name + ">";
                    placeholder.name_span = info.name_span;
                    placeholder.span = info.span;
                    placeholder.return_type = Type::unit();
                    hir.functions.push_back(std::move(placeholder));
                } else {
                    hir.functions.push_back(check_function(*info.decl, info.index));
                }
                break;
            case FunctionKind::Method:
                hir.functions.push_back(check_method_function(info));
                break;
            case FunctionKind::InterfaceDefault:
                hir.functions.push_back(check_interface_default_function(info));
                break;
            case FunctionKind::Initializer:
                hir.functions.push_back(check_constructor_function(info));
                break;
        }
    }
    struct PendingTest {
        const TestDecl* decl = nullptr;
        HirFunction function;
    };
    std::unordered_set<std::string> test_names;
    std::vector<PendingTest> pending_tests;
    pending_tests.reserve(program.tests.size());
    for (const TestDecl& test : program.tests) {
        if (!test_names.insert(test.name).second) {
            diagnostics_.error("T009", test.name_span, "duplicate test '" + test.name + "'");
        }
        pending_tests.push_back(PendingTest{&test, check_test_function(test)});
    }
    process_generic_instances();
    hir.functions.reserve(functions_.size() + lambda_functions_.size() +
                          pending_tests.size() + generic_instances_.size());
    for (HirFunction& lambda_function : lambda_functions_) {
        hir.functions.push_back(std::move(lambda_function));
    }
    const int test_base = static_cast<int>(hir.functions.size());
    hir.tests.reserve(pending_tests.size());
    for (std::size_t i = 0; i < pending_tests.size(); ++i) {
        const int function_index = test_base + static_cast<int>(i);
        hir.tests.push_back(HirTest{pending_tests[i].decl->name, function_index,
                                    pending_tests[i].decl->span});
        hir.functions.push_back(std::move(pending_tests[i].function));
    }
    const int generic_base = static_cast<int>(hir.functions.size());
    for (GenericInstance& instance : generic_instances_) {
        if (instance.function) {
            hir.functions.push_back(std::move(*instance.function));
        }
    }
    for (const PendingGenericCall& pending : pending_generic_calls_) {
        pending.call->function_index = generic_base + static_cast<int>(pending.instance_slot);
    }
    hir.classes.reserve(classes_.size());
    for (const ClassInfo& cls : classes_) {
        HirClassInfo class_info;
        class_info.name = cls.name;
        class_info.is_record = cls.is_record;
        class_info.parent_index = cls.parent_index;
        class_info.field_count = cls.field_count();
        class_info.ctor_arity = cls.ctor_arity;
        class_info.ctor_function_index = cls.ctor_function_index;
        class_info.methods.reserve(cls.methods.size());
        for (const MethodInfo& method : cls.methods) {
            if (method.is_private) {
                continue; // private methods bind directly, never via selector tables
            }
            class_info.methods.emplace_back(method.name, method.function_index);
        }
        std::vector<std::pair<std::string, int>> defaults;
        defaults.reserve(cls.effective_defaults.size());
        for (const auto& entry : cls.effective_defaults) {
            defaults.emplace_back(entry.first, entry.second.function_index);
        }
        std::sort(defaults.begin(), defaults.end());
        class_info.default_methods = std::move(defaults);
        for (std::size_t j = 0; j < interfaces_.size(); ++j) {
            if (class_implements_interface(cls.name, interfaces_[j].name)) {
                class_info.interface_ids.push_back(static_cast<int>(j));
            }
        }
        hir.classes.push_back(std::move(class_info));
    }
    hir.interface_count = static_cast<int>(interfaces_.size());
    for (const InterfaceInfo& iface : interfaces_) {
        for (const MethodInfo& method : iface.methods) {
            hir.interface_methods.push_back(method.name);
        }
    }
    hir.enums.reserve(enums_.size());
    for (const EnumInfo& enum_info : enums_) {
        HirEnumInfo info;
        info.name = enum_info.name;
        info.values = enum_info.values;
        hir.enums.push_back(std::move(info));
    }
    hir.main_index = main_index_;

    if (diagnostics_.has_errors()) {
        return std::nullopt;
    }
    return hir;
}

namespace {

bool is_builtin_type_name(const std::string& name) {
    return name == "Int" || name == "Bool" || name == "String" || name == "Void" ||
           name == "List" || name == "Result" || name == "Func";
}

} // namespace

void TypeChecker::register_enum_shell(const EnumDecl& decl) {
    EnumInfo info;
    info.name = decl.name;
    info.name_span = decl.name_span;
    info.span = decl.span;

    const int index = static_cast<int>(enums_.size());
    bool conflict = false;
    if (builtin_kind(decl.name) || is_builtin_type_name(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "enum name '" + decl.name + "' conflicts with a built-in name");
        conflict = true;
    }
    const auto existing = enum_index_.find(decl.name);
    if (existing != enum_index_.end()) {
        Diagnostic& diagnostic =
            diagnostics_.error("T009", decl.name_span, "duplicate enum '" + decl.name + "'");
        const EnumInfo& previous = enums_[static_cast<std::size_t>(existing->second)];
        const LineCol where = sources_.has(previous.name_span.file)
                                  ? sources_.get(previous.name_span.file).line_col(previous.name_span.begin)
                                  : LineCol{};
        diagnostic.notes.push_back("previous definition of '" + decl.name + "' was at line " +
                                   std::to_string(where.line));
        conflict = true;
    }
    if (!conflict) {
        enum_index_.emplace(decl.name, index);
    }
    enums_.push_back(std::move(info));
}

void TypeChecker::register_enum_values(const EnumDecl& decl, int enum_index) {
    EnumInfo& entry = enums_[static_cast<std::size_t>(enum_index)];
    for (const EnumValueDecl& value : decl.values) {
        const auto existing = entry.value_index.find(value.name);
        if (existing != entry.value_index.end()) {
            diagnostics_.error("T009", value.name_span,
                               "duplicate enum value '" + value.name + "' in enum '" + entry.name + "'");
            continue;
        }
        entry.value_index.emplace(value.name, static_cast<int>(entry.values.size()));
        entry.values.push_back(value.name);
    }
    (void)decl;
}

void TypeChecker::register_interface_shell(const InterfaceDecl& decl) {
    InterfaceInfo info;
    info.name = decl.name;
    info.name_span = decl.name_span;
    info.span = decl.span;
    info.is_sealed = decl.is_sealed;
    info.permits = decl.permits;
    info.parents = decl.parents;

    const int index = static_cast<int>(interfaces_.size());
    bool conflict = false;
    if (builtin_kind(decl.name) || is_builtin_type_name(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "interface name '" + decl.name + "' conflicts with a built-in name");
        conflict = true;
    }
    if (enum_index_.find(decl.name) != enum_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "interface '" + decl.name + "' conflicts with enum '" + decl.name + "'");
        conflict = true;
    }
    const auto existing = interface_index_.find(decl.name);
    if (existing != interface_index_.end()) {
        Diagnostic& diagnostic =
            diagnostics_.error("T009", decl.name_span, "duplicate interface '" + decl.name + "'");
        const InterfaceInfo& previous = interfaces_[static_cast<std::size_t>(existing->second)];
        const LineCol where = sources_.has(previous.name_span.file)
                                  ? sources_.get(previous.name_span.file).line_col(previous.name_span.begin)
                                  : LineCol{};
        diagnostic.notes.push_back("previous definition of '" + decl.name + "' was at line " +
                                   std::to_string(where.line));
        conflict = true;
    }
    if (!conflict) {
        interface_index_.emplace(decl.name, index);
    }
    interfaces_.push_back(std::move(info));
}

void TypeChecker::register_interface_members(const InterfaceDecl& decl, int interface_index) {
    InterfaceInfo& entry = interfaces_[static_cast<std::size_t>(interface_index)];
    for (const InterfaceMethodDecl& method : decl.methods) {
        if (method.is_private) {
            diagnostics_.error("T035", method.name_span,
                               "interface method '" + entry.name + "." + method.name +
                                   "' cannot be private");
        }
        MethodInfo info;
        info.name = method.name;
        info.function_index = -1;
        info.name_span = method.name_span;
        info.span = method.span;
        info.declaring_interface = interface_index;
        info.has_default = method.body != nullptr;
        if (method.return_type) {
            std::optional<Type> return_type = resolve_type(*method.return_type, true);
            info.return_type = return_type.value_or(Type::error());
        } else {
            info.return_type = Type::unit();
        }
        for (const Param& param : method.params) {
            std::optional<Type> param_type = resolve_type(param.type, false);
            info.param_types.push_back(param_type.value_or(Type::error()));
            for (std::size_t i = 0; i < info.param_types.size() - 1; ++i) {
                if (method.params[i].name == param.name) {
                    diagnostics_.error("T009", param.name_span,
                                       "duplicate parameter '" + param.name + "' in method '" +
                                           entry.name + "." + method.name + "'");
                    break;
                }
            }
        }
        if (method.body != nullptr) {
            FunctionInfo fn_info;
            fn_info.name = entry.name + "." + method.name;
            fn_info.index = static_cast<int>(functions_.size());
            fn_info.return_type = info.return_type;
            fn_info.param_types = info.param_types;
            fn_info.name_span = method.name_span;
            fn_info.span = method.span;
            fn_info.kind = FunctionKind::InterfaceDefault;
            fn_info.interface_index = interface_index;
            fn_info.interface_decl = &method;
            info.function_index = fn_info.index;
            functions_.push_back(std::move(fn_info));
        }

        const auto existing = entry.method_index.find(method.name);
        if (existing != entry.method_index.end()) {
            Diagnostic& diagnostic = diagnostics_.error(
                "T009", method.name_span,
                "duplicate method '" + method.name + "' in interface '" + entry.name + "'");
            const Span previous_span =
                entry.methods[static_cast<std::size_t>(existing->second)].name_span;
            const LineCol where = sources_.has(previous_span.file)
                                      ? sources_.get(previous_span.file).line_col(previous_span.begin)
                                      : LineCol{};
            diagnostic.notes.push_back("previous method was at line " + std::to_string(where.line));
        } else {
            entry.method_index.emplace(method.name, static_cast<int>(entry.methods.size()));
        }
        entry.methods.push_back(std::move(info));
    }
}

void TypeChecker::register_class_shell(const ClassDecl& decl) {
    ClassInfo info;
    info.name = decl.name;
    info.name_span = decl.name_span;
    info.span = decl.span;
    info.decl = &decl;
    info.is_sealed = decl.is_sealed;
    info.permits = decl.permits;

    const int index = static_cast<int>(classes_.size());
    bool conflict = false;
    if (builtin_kind(decl.name) || is_builtin_type_name(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "class name '" + decl.name + "' conflicts with a built-in name");
        conflict = true;
    }
    if (interface_index_.find(decl.name) != interface_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "class '" + decl.name + "' conflicts with interface '" + decl.name + "'");
        conflict = true;
    }
    if (enum_index_.find(decl.name) != enum_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "class '" + decl.name + "' conflicts with enum '" + decl.name + "'");
        conflict = true;
    }
    const auto existing = class_index_.find(decl.name);
    if (existing != class_index_.end()) {
        Diagnostic& diagnostic =
            diagnostics_.error("T009", decl.name_span, "duplicate class '" + decl.name + "'");
        const ClassInfo& previous = classes_[static_cast<std::size_t>(existing->second)];
        const LineCol where = sources_.has(previous.name_span.file)
                                  ? sources_.get(previous.name_span.file).line_col(previous.name_span.begin)
                                  : LineCol{};
        diagnostic.notes.push_back("previous definition of '" + decl.name + "' was at line " +
                                   std::to_string(where.line));
        conflict = true;
    }
    if (!conflict) {
        class_index_.emplace(decl.name, index);
    }
    classes_.push_back(std::move(info));
}

void TypeChecker::register_record_shell(const RecordDecl& decl) {
    ClassInfo info;
    info.name = decl.name;
    info.name_span = decl.name_span;
    info.span = decl.span;
    info.record_decl = &decl;
    info.is_record = true;

    const int index = static_cast<int>(classes_.size());
    bool conflict = false;
    if (builtin_kind(decl.name) || is_builtin_type_name(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "record name '" + decl.name + "' conflicts with a built-in name");
        conflict = true;
    }
    if (interface_index_.find(decl.name) != interface_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "record '" + decl.name + "' conflicts with interface '" + decl.name + "'");
        conflict = true;
    }
    if (enum_index_.find(decl.name) != enum_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "record '" + decl.name + "' conflicts with enum '" + decl.name + "'");
        conflict = true;
    }
    const auto existing = class_index_.find(decl.name);
    if (existing != class_index_.end()) {
        const ClassInfo& previous = classes_[static_cast<std::size_t>(existing->second)];
        Diagnostic& diagnostic =
            previous.is_record
                ? diagnostics_.error("T009", decl.name_span, "duplicate record '" + decl.name + "'")
                : diagnostics_.error("T009", decl.name_span,
                                     "record '" + decl.name + "' conflicts with class '" + decl.name +
                                         "'");
        const LineCol where = sources_.has(previous.name_span.file)
                                  ? sources_.get(previous.name_span.file).line_col(previous.name_span.begin)
                                  : LineCol{};
        diagnostic.notes.push_back("previous definition of '" + decl.name + "' was at line " +
                                   std::to_string(where.line));
        conflict = true;
    }
    if (!conflict) {
        class_index_.emplace(decl.name, index);
    }
    classes_.push_back(std::move(info));
}

void TypeChecker::register_record_members(const RecordDecl& decl, int class_index) {
    ClassInfo& entry = classes_[static_cast<std::size_t>(class_index)];
    for (const RecordComponent& component : decl.components) {
        std::optional<Type> type = resolve_type(component.type, false);
        const Type field_type = type.value_or(Type::error());
        const auto existing = entry.field_index.find(component.name);
        if (existing != entry.field_index.end()) {
            diagnostics_.error("T009", component.name_span,
                               "duplicate record component '" + component.name + "' in record '" +
                                   entry.name + "'");
        } else {
            entry.field_index.emplace(component.name, static_cast<int>(entry.fields.size()));
        }
        entry.fields.push_back(
            FieldInfo{component.name, field_type, false, component.name_span, true, nullptr});
        entry.ctor_param_types.push_back(field_type);
    }
    entry.ctor_arity = static_cast<int>(entry.ctor_param_types.size());
    entry.primary_field_count = entry.ctor_arity;

    FunctionInfo constructor;
    constructor.name = entry.name + ".<init>";
    constructor.name_span = decl.name_span;
    constructor.span = decl.span;
    constructor.kind = FunctionKind::Initializer;
    constructor.class_index = class_index;
    constructor.return_type = Type::unit();
    constructor.param_types = entry.ctor_param_types;
    constructor.index = static_cast<int>(functions_.size());
    entry.ctor_function_index = constructor.index;
    functions_.push_back(std::move(constructor));
}

void TypeChecker::register_function(const FunctionDecl& decl) {
    FunctionInfo info;
    info.name = decl.name;
    info.index = static_cast<int>(functions_.size());
    info.name_span = decl.name_span;
    info.span = decl.span;
    info.kind = FunctionKind::TopLevel;
    info.decl = &decl;
    info.is_generic = !decl.type_params.empty();
    info.type_params = decl.type_params;

    if (builtin_kind(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "function name '" + decl.name + "' is reserved for a builtin");
    } else if (is_builtin_type_name(decl.name)) {
        diagnostics_.error("T009", decl.name_span,
                           "function name '" + decl.name + "' conflicts with a built-in name");
    } else if (class_index_.find(decl.name) != class_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "function '" + decl.name + "' conflicts with class '" + decl.name + "'");
    } else if (interface_index_.find(decl.name) != interface_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "function '" + decl.name + "' conflicts with interface '" + decl.name + "'");
    } else if (enum_index_.find(decl.name) != enum_index_.end()) {
        diagnostics_.error("T009", decl.name_span,
                           "function '" + decl.name + "' conflicts with enum '" + decl.name + "'");
    } else {
        const auto existing = function_index_.find(decl.name);
        if (existing != function_index_.end()) {
            Diagnostic& diagnostic = diagnostics_.error(
                "T009", decl.name_span, "duplicate function '" + decl.name + "'");
            const FunctionInfo& previous = functions_[static_cast<std::size_t>(existing->second)];
            const LineCol where = sources_.has(previous.name_span.file)
                                      ? sources_.get(previous.name_span.file).line_col(previous.name_span.begin)
                                      : LineCol{};
            diagnostic.notes.push_back("previous definition of '" + decl.name + "' was at line " +
                                       std::to_string(where.line));
        } else {
            function_index_.emplace(decl.name, info.index);
        }
    }

    if (info.is_generic) {
        std::unordered_set<std::string> seen;
        for (const std::string& type_param : decl.type_params) {
            if (!seen.insert(type_param).second) {
                diagnostics_.error("T043", decl.name_span,
                                   "duplicate type parameter '" + type_param + "'");
            } else if (is_builtin_type_name(type_param)) {
                diagnostics_.error("T043", decl.name_span,
                                   "type parameter '" + type_param +
                                       "' conflicts with a built-in type name");
            }
        }
        auto saved_substitutions = std::move(type_substitutions_);
        type_substitutions_.clear();
        for (const std::string& type_param : decl.type_params) {
            if (type_substitutions_.find(type_param) == type_substitutions_.end()) {
                type_substitutions_.emplace(type_param, Type::string_type());
            }
        }
        if (decl.return_type) {
            (void)resolve_type(*decl.return_type, true);
        }
        for (const Param& param : decl.params) {
            (void)resolve_type(param.type, false);
        }
        type_substitutions_ = std::move(saved_substitutions);
        info.return_type = Type::unit();
        info.param_types.assign(decl.params.size(), Type::error());
    } else {
        if (decl.return_type) {
            std::optional<Type> return_type = resolve_type(*decl.return_type, true);
            info.return_type = return_type.value_or(Type::error());
        } else {
            info.return_type = Type::unit();
        }

        for (const Param& param : decl.params) {
            std::optional<Type> param_type = resolve_type(param.type, false);
            info.param_types.push_back(param_type.value_or(Type::error()));
        }
    }

    functions_.push_back(std::move(info));
}

void TypeChecker::register_class_members(const ClassDecl& decl, int class_index) {
    ClassInfo& entry = classes_[static_cast<std::size_t>(class_index)];
    entry.decl = &decl;

    const auto note_previous = [&](Span previous_span) {
        return sources_.has(previous_span.file)
                   ? sources_.get(previous_span.file).line_col(previous_span.begin).line
                   : 0U;
    };

    if (decl.has_parent) {
        entry.has_parent = true;
        entry.parent_name = decl.parent_name;
        entry.parent_span = decl.parent_span;
        if (decl.parent_name == decl.name) {
            diagnostics_.error("T029", decl.parent_span,
                               "class '" + decl.name + "' cannot extend itself");
        } else if (find_interface(decl.parent_name) != nullptr) {
            diagnostics_.error("T029", decl.parent_span,
                               "'" + decl.parent_name +
                                   "' is an interface, not a class; class '" + decl.name +
                                   "' cannot extend it");
        } else {
            const auto parent = class_index_.find(decl.parent_name);
            if (parent == class_index_.end()) {
                diagnostics_.error("T029", decl.parent_span,
                                   "unknown parent class '" + decl.parent_name + "'");
            } else {
                entry.parent_index = parent->second;
            }
        }
    }

    for (const InterfaceRef& ref : decl.interfaces) {
        if (find_interface(ref.name) == nullptr) {
            diagnostics_.error("T027", ref.span, "unknown interface '" + ref.name + "'");
            continue;
        }
        if (std::find(entry.implements.begin(), entry.implements.end(), ref.name) !=
            entry.implements.end()) {
            diagnostics_.error("T027", ref.span,
                               "class '" + entry.name + "' implements interface '" + ref.name +
                                   "' more than once");
            continue;
        }
        entry.implements.push_back(ref.name);
    }

    // Constructor parameters become the first fields (final = immutable).
    for (const ClassCtorParam& param : decl.ctor_params) {
        std::optional<Type> type = resolve_type(param.type, false);
        const Type param_type = type.value_or(Type::error());
        entry.ctor_param_types.push_back(param_type);
        const auto existing = entry.field_index.find(param.name);
        if (existing != entry.field_index.end()) {
            Diagnostic& diagnostic = diagnostics_.error(
                "T009", param.name_span,
                "duplicate field '" + param.name + "' in class '" + entry.name + "'");
            diagnostic.notes.push_back("previous field was at line " +
                                       std::to_string(note_previous(
                                           entry.fields[static_cast<std::size_t>(existing->second)].span)));
        } else {
            entry.field_index.emplace(param.name, static_cast<int>(entry.fields.size()));
        }
        entry.fields.push_back(FieldInfo{param.name, param_type, !param.is_final, param.name_span,
                                         true, nullptr, param.is_private});
    }
    entry.ctor_arity = static_cast<int>(entry.ctor_param_types.size());
    entry.primary_field_count = static_cast<int>(entry.fields.size());

    // Body fields (all require explicit types and initializers).
    for (const ClassFieldDecl& field : decl.fields) {
        std::optional<Type> type = resolve_type(field.type, false);
        const Type field_type = type.value_or(Type::error());
        const auto existing = entry.field_index.find(field.name);
        if (existing != entry.field_index.end()) {
            Diagnostic& diagnostic = diagnostics_.error(
                "T009", field.name_span,
                "duplicate field '" + field.name + "' in class '" + entry.name + "'");
            diagnostic.notes.push_back("previous field was at line " +
                                       std::to_string(note_previous(
                                           entry.fields[static_cast<std::size_t>(existing->second)].span)));
        } else {
            entry.field_index.emplace(field.name, static_cast<int>(entry.fields.size()));
        }
        entry.fields.push_back(FieldInfo{field.name, field_type, !field.is_final, field.name_span,
                                         false, field.init.get(), field.is_private});
    }

    // Methods.
    for (const FunctionDecl& method : decl.methods) {
        FunctionInfo info;
        info.name = entry.name + "." + method.name;
        info.name_span = method.name_span;
        info.span = method.span;
        info.kind = FunctionKind::Method;
        info.class_index = class_index;
        info.decl = &method;
        if (method.return_type) {
            std::optional<Type> return_type = resolve_type(*method.return_type, true);
            info.return_type = return_type.value_or(Type::error());
        } else {
            info.return_type = Type::unit();
        }
        std::vector<Type> method_param_types;
        for (const Param& param : method.params) {
            std::optional<Type> param_type = resolve_type(param.type, false);
            const Type resolved = param_type.value_or(Type::error());
            info.param_types.push_back(resolved);
            method_param_types.push_back(resolved);
        }
        info.index = static_cast<int>(functions_.size());

        MethodInfo method_info;
        method_info.name = method.name;
        method_info.function_index = info.index;
        method_info.return_type = info.return_type;
        method_info.param_types = method_param_types;
        method_info.name_span = method.name_span;
        method_info.span = method.span;
        method_info.is_private = method.is_private;

        const auto existing = entry.method_index.find(method.name);
        if (existing != entry.method_index.end()) {
            Diagnostic& diagnostic = diagnostics_.error(
                "T009", method.name_span,
                "duplicate method '" + method.name + "' in class '" + entry.name + "'");
            diagnostic.notes.push_back("previous method was at line " +
                                       std::to_string(note_previous(
                                           entry.methods[static_cast<std::size_t>(existing->second)].name_span)));
        } else {
            entry.method_index.emplace(method.name, static_cast<int>(entry.methods.size()));
        }
        entry.methods.push_back(std::move(method_info));
        functions_.push_back(std::move(info));
    }

    // Constructor function: initialises the parent (if any), stores the
    // primary fields from its parameters, then runs the body-field
    // initializers. Interface/override verification happens later, once every
    // class has registered its members.
    FunctionInfo constructor;
    constructor.name = entry.name + ".<init>";
    constructor.name_span = decl.name_span;
    constructor.span = decl.span;
    constructor.kind = FunctionKind::Initializer;
    constructor.class_index = class_index;
    constructor.return_type = Type::unit();
    constructor.param_types = entry.ctor_param_types;
    constructor.index = static_cast<int>(functions_.size());
    entry.ctor_function_index = constructor.index;
    functions_.push_back(std::move(constructor));
}

void TypeChecker::finalize_interfaces() {
    const int count = static_cast<int>(interfaces_.size());

    // Resolve declared parents, rejecting unknown, self, duplicate, and
    // non-interface parents.
    for (int i = 0; i < count; ++i) {
        InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(i)];
        for (const InterfaceRef& parent : iface.parents) {
            const auto found = interface_index_.find(parent.name);
            if (found == interface_index_.end()) {
                if (class_index_.find(parent.name) != class_index_.end()) {
                    diagnostics_.error(
                        "T029", parent.span,
                        "'" + parent.name + "' is a class, not an interface; interface '" +
                            iface.name + "' cannot extend it");
                } else {
                    diagnostics_.error("T029", parent.span,
                                       "unknown parent interface '" + parent.name + "'");
                }
                continue;
            }
            if (found->second == i) {
                diagnostics_.error("T029", parent.span,
                                   "interface '" + iface.name + "' cannot extend itself");
                continue;
            }
            if (std::find(iface.parent_indices.begin(), iface.parent_indices.end(),
                          found->second) != iface.parent_indices.end()) {
                diagnostics_.error("T029", parent.span,
                                   "interface '" + iface.name + "' extends interface '" +
                                       parent.name + "' more than once");
                continue;
            }
            iface.parent_indices.push_back(found->second);
        }
    }

    // Postorder walk detects cycles and guarantees parents are flattened
    // before their children.
    std::vector<int> state(static_cast<std::size_t>(count), 0);
    std::vector<int> order;
    order.reserve(interfaces_.size());
    std::function<void(int)> visit = [&](int i) {
        const std::size_t idx = static_cast<std::size_t>(i);
        if (state[idx] == 1) {
            diagnostics_.error("T029", interfaces_[idx].name_span,
                               "cyclic interface inheritance involving '" + interfaces_[idx].name + "'");
            return;
        }
        if (state[idx] == 2) {
            return;
        }
        state[idx] = 1;
        for (int parent : interfaces_[idx].parent_indices) {
            if (parent >= 0 && parent < count) {
                visit(parent);
            }
        }
        state[idx] = 2;
        order.push_back(i);
    };
    for (int i = 0; i < count; ++i) {
        visit(i);
    }

    const auto signatures_match = [](const MethodInfo& impl, const MethodInfo& required) {
        if (impl.param_types.size() != required.param_types.size()) {
            return false;
        }
        if (impl.return_type != required.return_type) {
            return false;
        }
        for (std::size_t i = 0; i < required.param_types.size(); ++i) {
            if (impl.param_types[i] != required.param_types[i]) {
                return false;
            }
        }
        return true;
    };

    const auto interface_name = [&](int index) -> std::string {
        if (index < 0 || index >= count) {
            return "<unknown>";
        }
        return interfaces_[static_cast<std::size_t>(index)].name;
    };

    for (int i : order) {
        InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(i)];
        std::vector<std::string> reported;
        for (int parent : iface.parent_indices) {
            if (parent < 0 || parent >= count) {
                continue;
            }
            // Copy the parent's flattened method list so cycles/self cannot
            // invalidate iteration.
            const std::vector<MethodInfo> inherited = interfaces_[static_cast<std::size_t>(parent)].methods;
            for (const MethodInfo& method : inherited) {
                const auto existing = iface.method_index.find(method.name);
                if (existing == iface.method_index.end()) {
                    iface.method_index.emplace(method.name, static_cast<int>(iface.methods.size()));
                    iface.methods.push_back(method);
                    continue;
                }
                MethodInfo& current = iface.methods[static_cast<std::size_t>(existing->second)];
                if (!signatures_match(current, method)) {
                    if (std::find(reported.begin(), reported.end(), method.name) == reported.end()) {
                        reported.push_back(method.name);
                        diagnostics_.error(
                            "T030", current.name_span,
                            "interface method '" + iface.name + "." + method.name +
                                "' conflicts with inherited method from '" +
                                interfaces_[static_cast<std::size_t>(parent)].name +
                                "' with an incompatible signature");
                    }
                    continue;
                }
                if (current.declaring_interface == method.declaring_interface) {
                    continue;
                }
                if (current.declaring_interface == i) {
                    continue; // the interface's own declaration overrides inherited methods
                }
                const std::string current_name = interface_name(current.declaring_interface);
                const std::string method_name = interface_name(method.declaring_interface);
                const bool current_more_specific =
                    current.declaring_interface >= 0 && method.declaring_interface >= 0 &&
                    interface_extends(current_name, method_name);
                if (current_more_specific) {
                    continue;
                }
                const bool method_more_specific =
                    current.declaring_interface >= 0 && method.declaring_interface >= 0 &&
                    interface_extends(method_name, current_name);
                if (method_more_specific) {
                    current = method;
                    continue;
                }
                if ((current.has_default || method.has_default) &&
                    std::find(reported.begin(), reported.end(), method.name) == reported.end()) {
                    reported.push_back(method.name);
                    const bool both_default = current.has_default && method.has_default;
                    diagnostics_.error(
                        "T039", current.name_span,
                        "interface '" + iface.name + "' inherits " +
                            std::string(both_default ? "conflicting default methods"
                                                     : "abstract and default declarations") +
                            " for '" + method.name + "' from '" + current_name + "' and '" +
                            method_name + "'; override '" + method.name + "' in '" + iface.name +
                            "'");
                }
            }
        }
    }
}

void TypeChecker::finalize_class_hierarchy() {
    const auto count = static_cast<int>(classes_.size());

    // Compute inherited field offsets (parents before children), breaking and
    // reporting inheritance cycles.
    std::vector<int> state(classes_.size(), 0); // 0 unvisited, 1 visiting, 2 done
    std::function<void(int)> compute_layout = [&](int class_index) {
        if (class_index < 0 || class_index >= count) {
            return;
        }
        ClassInfo& cls = classes_[static_cast<std::size_t>(class_index)];
        if (state[static_cast<std::size_t>(class_index)] == 2) {
            return;
        }
        if (state[static_cast<std::size_t>(class_index)] == 1) {
            diagnostics_.error("T029", cls.parent_span,
                               "cyclic inheritance involving '" + cls.name + "'");
            cls.parent_index = -1;
            cls.base_offset = 0;
            state[static_cast<std::size_t>(class_index)] = 2;
            return;
        }
        state[static_cast<std::size_t>(class_index)] = 1;
        if (cls.parent_index >= 0) {
            const int parent = cls.parent_index;
            compute_layout(parent);
            if (cls.parent_index >= 0) {
                const ClassInfo& parent_info = classes_[static_cast<std::size_t>(parent)];
                cls.base_offset = parent_info.base_offset +
                                  static_cast<int>(parent_info.fields.size());
            } else {
                cls.base_offset = 0;
            }
        } else {
            cls.base_offset = 0;
        }
        state[static_cast<std::size_t>(class_index)] = 2;
    };
    for (int i = 0; i < count; ++i) {
        compute_layout(i);
    }

    const auto signatures_match = [](const MethodInfo& impl, const MethodInfo& required) {
        if (impl.param_types.size() != required.param_types.size()) {
            return false;
        }
        if (impl.return_type != required.return_type) {
            return false;
        }
        for (std::size_t i = 0; i < required.param_types.size(); ++i) {
            if (impl.param_types[i] != required.param_types[i]) {
                return false;
            }
        }
        return true;
    };
    const auto binding_matches = [](const DefaultMethodBinding& binding,
                                    const MethodInfo& required) {
        if (binding.param_types.size() != required.param_types.size()) {
            return false;
        }
        if (binding.return_type != required.return_type) {
            return false;
        }
        for (std::size_t i = 0; i < required.param_types.size(); ++i) {
            if (binding.param_types[i] != required.param_types[i]) {
                return false;
            }
        }
        return true;
    };
    const auto iface_display_name = [&](int index) -> std::string {
        if (index < 0 || static_cast<std::size_t>(index) >= interfaces_.size()) {
            return "<unknown>";
        }
        return interfaces_[static_cast<std::size_t>(index)].name;
    };

    // Compute effective interface-default fallbacks for each class, parents
    // first. Class methods (including inherited ones) always take precedence.
    std::vector<int> default_state(classes_.size(), 0);
    std::function<void(int)> compute_defaults = [&](int class_index) {
        if (class_index < 0 || class_index >= count) {
            return;
        }
        if (default_state[static_cast<std::size_t>(class_index)] != 0) {
            return;
        }
        default_state[static_cast<std::size_t>(class_index)] = 1;
        ClassInfo& cls = classes_[static_cast<std::size_t>(class_index)];
        if (cls.parent_index >= 0 && cls.parent_index < count) {
            compute_defaults(cls.parent_index);
            const ClassInfo& parent = classes_[static_cast<std::size_t>(cls.parent_index)];
            cls.effective_defaults = parent.effective_defaults;
            cls.default_conflicts = parent.default_conflicts;
        }

        std::unordered_map<std::string, std::vector<const MethodInfo*>> candidates;
        for (const std::string& implemented : cls.implements) {
            const auto iface_found = interface_index_.find(implemented);
            if (iface_found == interface_index_.end()) {
                continue;
            }
            const InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(iface_found->second)];
            for (const MethodInfo& method : iface.methods) {
                if (lookup_inheritable_method(class_index, method.name).has_value()) {
                    continue; // a class method overrides interface defaults
                }
                if (cls.effective_defaults.find(method.name) != cls.effective_defaults.end()) {
                    continue; // an inherited superclass default takes precedence
                }
                candidates[method.name].push_back(&method);
            }
        }

        for (auto& [name, list] : candidates) {
            std::vector<const MethodInfo*> reduced;
            for (const MethodInfo* candidate : list) {
                bool dominated = false;
                for (const MethodInfo* other : list) {
                    if (other == candidate || candidate->declaring_interface < 0 ||
                        other->declaring_interface < 0 ||
                        candidate->declaring_interface == other->declaring_interface) {
                        continue;
                    }
                    if (interface_extends(iface_display_name(other->declaring_interface),
                                          iface_display_name(candidate->declaring_interface))) {
                        dominated = true;
                        break;
                    }
                }
                if (dominated) {
                    continue;
                }
                bool duplicate = false;
                for (const MethodInfo* kept : reduced) {
                    if (kept->declaring_interface == candidate->declaring_interface) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) {
                    reduced.push_back(candidate);
                }
            }
            if (reduced.empty()) {
                continue;
            }
            if (reduced.size() == 1) {
                const MethodInfo& method = *reduced.front();
                if (method.has_default) {
                    DefaultMethodBinding binding;
                    binding.info = &method;
                    binding.function_index = method.function_index;
                    binding.declaring_interface = method.declaring_interface;
                    binding.return_type = method.return_type;
                    binding.param_types = method.param_types;
                    cls.effective_defaults[name] = std::move(binding);
                }
                continue;
            }
            const bool any_default =
                std::any_of(reduced.begin(), reduced.end(),
                            [](const MethodInfo* method) { return method->has_default; });
            if (!any_default) {
                continue; // all abstract: normal missing-implementation checks apply
            }
            bool same_signature = true;
            for (std::size_t k = 1; k < reduced.size(); ++k) {
                if (!signatures_match(*reduced.front(), *reduced[k])) {
                    same_signature = false;
                    break;
                }
            }
            const bool all_default =
                std::all_of(reduced.begin(), reduced.end(),
                            [](const MethodInfo* method) { return method->has_default; });
            std::string source_names;
            for (std::size_t k = 0; k < reduced.size(); ++k) {
                if (k != 0) {
                    source_names += (k + 1 == reduced.size()) ? " and " : ", ";
                }
                source_names += "'" + iface_display_name(reduced[k]->declaring_interface) + "'";
            }
            const char* description =
                !same_signature ? "incompatible declarations"
                                : (all_default ? "conflicting default methods"
                                               : "abstract and default declarations");
            if (cls.default_conflicts.insert(name).second) {
                diagnostics_.error("T039", cls.name_span,
                                   "class '" + cls.name + "' inherits " + description + " for '" +
                                       name + "' from " + source_names + "; override '" + name +
                                       "' in '" + cls.name + "'");
            }
        }
        default_state[static_cast<std::size_t>(class_index)] = 2;
    };
    for (int i = 0; i < count; ++i) {
        compute_defaults(i);
    }

    for (int i = 0; i < count; ++i) {
        ClassInfo& cls = classes_[static_cast<std::size_t>(i)];

        // Overriding methods must keep the inherited signature exactly.
        if (cls.parent_index >= 0) {
            for (const MethodInfo& method : cls.methods) {
                const std::optional<ResolvedMethod> inherited =
                    lookup_method(cls.parent_index, method.name);
                if (!inherited) {
                    continue;
                }
                if (inherited->info->is_private) {
                    continue; // private methods are not inherited
                }
                if (method.is_private) {
                    const ClassInfo& owner =
                        classes_[static_cast<std::size_t>(inherited->owner_class)];
                    diagnostics_.error(
                        "T035", method.name_span,
                        "method '" + cls.name + "." + method.name + "' cannot reduce visibility of inherited method '" +
                            owner.name + "." + inherited->info->name + "'");
                    continue;
                }
                if (!signatures_match(method, *inherited->info)) {
                    const ClassInfo& owner =
                        classes_[static_cast<std::size_t>(inherited->owner_class)];
                    diagnostics_.error(
                        "T030", method.name_span,
                        "method '" + cls.name + "." + method.name + "' overrides '" + owner.name +
                            "." + inherited->info->name + "' with an incompatible signature");
                }
            }
        }

        // Every directly implemented interface method must be provided by this
        // class or inherited, with an exact signature match.
        for (const std::string& interface_name : cls.implements) {
            const InterfaceInfo* iface = find_interface(interface_name);
            if (iface == nullptr) {
                continue;
            }
            for (const MethodInfo& required : iface->methods) {
                if (cls.default_conflicts.count(required.name) != 0) {
                    continue; // already reported as a default-method conflict (T039)
                }
                const std::optional<ResolvedMethod> resolved =
                    lookup_inheritable_method(i, required.name);
                if (!resolved) {
                    const auto binding = cls.effective_defaults.find(required.name);
                    if (binding != cls.effective_defaults.end()) {
                        if (!binding_matches(binding->second, required)) {
                            diagnostics_.error(
                                "T028", cls.name_span,
                                "class '" + cls.name + "' does not implement method '" +
                                    required.name + "' required by interface '" + iface->name +
                                    "'");
                        }
                        continue;
                    }
                    diagnostics_.error("T028", cls.name_span,
                                       "class '" + cls.name + "' does not implement method '" +
                                           required.name + "' required by interface '" + iface->name +
                                           "'");
                    continue;
                }
                if (!signatures_match(*resolved->info, required)) {
                    const ClassInfo& owner =
                        classes_[static_cast<std::size_t>(resolved->owner_class)];
                    diagnostics_.error(
                        "T028", resolved->info->name_span,
                        "method '" + owner.name + "." + resolved->info->name +
                            "' does not match the signature required by interface '" +
                            iface->name + "." + required.name + "'");
                }
            }
        }
    }
}

void TypeChecker::finalize_sealed_types() {
    const int class_count = static_cast<int>(classes_.size());
    const int interface_count = static_cast<int>(interfaces_.size());

    for (int i = 0; i < class_count; ++i) {
        ClassInfo& cls = classes_[static_cast<std::size_t>(i)];
        if (!cls.is_sealed) {
            continue;
        }
        cls.permitted_class_indices.clear();
        cls.permitted_interface_indices.clear();

        std::vector<int> direct_classes;
        for (int c = 0; c < class_count; ++c) {
            if (classes_[static_cast<std::size_t>(c)].parent_index == i) {
                direct_classes.push_back(c);
            }
        }

        if (!cls.permits.empty()) {
            std::unordered_set<std::string> seen_permits;
            for (const InterfaceRef& permit : cls.permits) {
                if (!seen_permits.insert(permit.name).second) {
                    diagnostics_.error("T038", permit.span,
                                       "duplicate permitted type '" + permit.name + "' in sealed class '" +
                                           cls.name + "'");
                    continue;
                }
                const auto class_found = class_index_.find(permit.name);
                if (class_found == class_index_.end()) {
                    if (interface_index_.find(permit.name) != interface_index_.end()) {
                        diagnostics_.error("T038", permit.span,
                                           "sealed class '" + cls.name + "' cannot permit interface '" +
                                               permit.name + "'");
                    } else if (enum_index_.find(permit.name) != enum_index_.end()) {
                        diagnostics_.error("T038", permit.span,
                                           "sealed class '" + cls.name + "' cannot permit enum '" +
                                               permit.name + "'");
                    } else {
                        diagnostics_.error("T038", permit.span,
                                           "unknown permitted type '" + permit.name +
                                               "' in sealed class '" + cls.name + "'");
                    }
                    continue;
                }
                const int sub = class_found->second;
                if (classes_[static_cast<std::size_t>(sub)].parent_index != i) {
                    diagnostics_.error("T038", permit.span,
                                       "'" + permit.name + "' does not directly extend sealed class '" +
                                           cls.name + "'");
                    continue;
                }
                cls.permitted_class_indices.push_back(sub);
            }
            for (int sub : direct_classes) {
                if (std::find(cls.permitted_class_indices.begin(), cls.permitted_class_indices.end(),
                              sub) == cls.permitted_class_indices.end()) {
                    diagnostics_.error(
                        "T038", classes_[static_cast<std::size_t>(sub)].name_span,
                        "class '" + classes_[static_cast<std::size_t>(sub)].name +
                            "' extends sealed class '" + cls.name +
                            "' but is not permitted; add it to 'permits'");
                }
            }
        } else {
            const std::string sealed_package = package_of(cls.name);
            for (int sub : direct_classes) {
                const ClassInfo& sub_info = classes_[static_cast<std::size_t>(sub)];
                if (package_of(sub_info.name) == sealed_package) {
                    cls.permitted_class_indices.push_back(sub);
                } else {
                    diagnostics_.error(
                        "T038", sub_info.name_span,
                        "class '" + sub_info.name + "' extends sealed class '" + cls.name +
                            "' from another package; list it in 'permits'");
                }
            }
        }
    }

    for (int i = 0; i < interface_count; ++i) {
        InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(i)];
        if (!iface.is_sealed) {
            continue;
        }
        iface.permitted_class_indices.clear();
        iface.permitted_interface_indices.clear();

        std::vector<int> direct_classes;
        for (int c = 0; c < class_count; ++c) {
            const ClassInfo& candidate = classes_[static_cast<std::size_t>(c)];
            if (std::find(candidate.implements.begin(), candidate.implements.end(), iface.name) !=
                candidate.implements.end()) {
                direct_classes.push_back(c);
            }
        }
        std::vector<int> direct_interfaces;
        for (int j = 0; j < interface_count; ++j) {
            const InterfaceInfo& candidate = interfaces_[static_cast<std::size_t>(j)];
            if (std::find(candidate.parent_indices.begin(), candidate.parent_indices.end(), i) !=
                candidate.parent_indices.end()) {
                direct_interfaces.push_back(j);
            }
        }

        if (!iface.permits.empty()) {
            std::unordered_set<std::string> seen_permits;
            for (const InterfaceRef& permit : iface.permits) {
                if (!seen_permits.insert(permit.name).second) {
                    diagnostics_.error("T038", permit.span,
                                       "duplicate permitted type '" + permit.name +
                                           "' in sealed interface '" + iface.name + "'");
                    continue;
                }
                const auto class_found = class_index_.find(permit.name);
                if (class_found != class_index_.end()) {
                    const int sub = class_found->second;
                    const ClassInfo& sub_info = classes_[static_cast<std::size_t>(sub)];
                    const bool direct =
                        !sub_info.is_record &&
                        std::find(sub_info.implements.begin(), sub_info.implements.end(),
                                  iface.name) != sub_info.implements.end();
                    if (!direct) {
                        diagnostics_.error(
                            "T038", permit.span,
                            "'" + permit.name + "' does not directly implement sealed interface '" +
                                iface.name + "'");
                    } else {
                        iface.permitted_class_indices.push_back(sub);
                    }
                    continue;
                }
                const auto interface_found = interface_index_.find(permit.name);
                if (interface_found != interface_index_.end()) {
                    const int sub = interface_found->second;
                    const InterfaceInfo& sub_info = interfaces_[static_cast<std::size_t>(sub)];
                    if (std::find(sub_info.parent_indices.begin(), sub_info.parent_indices.end(), i) ==
                        sub_info.parent_indices.end()) {
                        diagnostics_.error(
                            "T038", permit.span,
                            "'" + permit.name + "' does not directly extend sealed interface '" +
                                iface.name + "'");
                    } else {
                        if (!sub_info.is_sealed) {
                            diagnostics_.error(
                                "T038", permit.span,
                                "permitted interface '" + permit.name + "' of sealed interface '" +
                                    iface.name + "' must also be sealed");
                        }
                        iface.permitted_interface_indices.push_back(sub);
                    }
                    continue;
                }
                if (enum_index_.find(permit.name) != enum_index_.end()) {
                    diagnostics_.error("T038", permit.span,
                                       "sealed interface '" + iface.name + "' cannot permit enum '" +
                                           permit.name + "'");
                } else {
                    diagnostics_.error("T038", permit.span,
                                       "unknown permitted type '" + permit.name +
                                           "' in sealed interface '" + iface.name + "'");
                }
            }
            for (int sub : direct_classes) {
                if (std::find(iface.permitted_class_indices.begin(),
                              iface.permitted_class_indices.end(), sub) ==
                    iface.permitted_class_indices.end()) {
                    diagnostics_.error(
                        "T038", classes_[static_cast<std::size_t>(sub)].name_span,
                        "class '" + classes_[static_cast<std::size_t>(sub)].name +
                            "' implements sealed interface '" + iface.name +
                            "' but is not permitted; add it to 'permits'");
                }
            }
            for (int sub : direct_interfaces) {
                if (std::find(iface.permitted_interface_indices.begin(),
                              iface.permitted_interface_indices.end(), sub) ==
                    iface.permitted_interface_indices.end()) {
                    diagnostics_.error(
                        "T038", interfaces_[static_cast<std::size_t>(sub)].name_span,
                        "interface '" + interfaces_[static_cast<std::size_t>(sub)].name +
                            "' extends sealed interface '" + iface.name +
                            "' but is not permitted; add it to 'permits'");
                }
            }
        } else {
            const std::string sealed_package = package_of(iface.name);
            for (int sub : direct_classes) {
                const ClassInfo& sub_info = classes_[static_cast<std::size_t>(sub)];
                if (package_of(sub_info.name) == sealed_package) {
                    iface.permitted_class_indices.push_back(sub);
                } else {
                    diagnostics_.error(
                        "T038", sub_info.name_span,
                        "class '" + sub_info.name + "' implements sealed interface '" + iface.name +
                            "' from another package; list it in 'permits'");
                }
            }
            for (int sub : direct_interfaces) {
                const InterfaceInfo& sub_info = interfaces_[static_cast<std::size_t>(sub)];
                if (package_of(sub_info.name) == sealed_package) {
                    if (!sub_info.is_sealed) {
                        diagnostics_.error(
                            "T038", sub_info.name_span,
                            "permitted interface '" + sub_info.name + "' of sealed interface '" +
                                iface.name + "' must also be sealed");
                    } else {
                        iface.permitted_interface_indices.push_back(sub);
                    }
                } else {
                    diagnostics_.error(
                        "T038", sub_info.name_span,
                        "interface '" + sub_info.name + "' extends sealed interface '" + iface.name +
                            "' from another package; list it in 'permits'");
                }
            }
        }
    }
}

std::optional<Type> TypeChecker::lookup_named_type_quiet(const TypeRef& ref) const {
    Type base = Type::error();
    if (const auto found = class_index_.find(ref.name); found != class_index_.end()) {
        base = class_type_of(classes_[static_cast<std::size_t>(found->second)]);
    } else if (interface_index_.find(ref.name) != interface_index_.end()) {
        base = Type::interface_type(ref.name);
    } else if (enum_index_.find(ref.name) != enum_index_.end()) {
        base = Type::enum_type(ref.name);
    } else {
        return std::nullopt;
    }
    if (ref.nullable) {
        base = base.as_nullable();
    }
    return base;
}

bool TypeChecker::types_may_overlap(const Type& a, const Type& b) const {
    const Type left = a.non_nullable();
    const Type right = b.non_nullable();
    if (is_assignable(left, right) || is_assignable(right, left)) {
        return true;
    }
    if (left.is_interface() || right.is_interface()) {
        const Type& other = left.is_interface() ? right : left;
        if (other.is_interface()) {
            return true; // a class may implement both interfaces
        }
        if (other.is_class() && !other.is_record()) {
            return true; // a subclass may implement the interface
        }
        return false; // records and enums cannot implement interfaces
    }
    return false; // unrelated classes/records/enums have disjoint hierarchies
}

bool TypeChecker::is_sealed_type(const Type& type) const {
    if (type.is_class()) {
        const auto found = class_index_.find(type.class_name);
        if (found == class_index_.end()) {
            return false;
        }
        return classes_[static_cast<std::size_t>(found->second)].is_sealed;
    }
    if (type.is_interface()) {
        const auto found = interface_index_.find(type.class_name);
        if (found == interface_index_.end()) {
            return false;
        }
        return interfaces_[static_cast<std::size_t>(found->second)].is_sealed;
    }
    return false;
}

bool TypeChecker::pattern_type_covers(const Type& candidate,
                                      const std::vector<Type>& patterns) const {
    for (const Type& pattern : patterns) {
        if (is_assignable(candidate, pattern)) {
            return true;
        }
    }
    return false;
}

bool TypeChecker::sealed_type_covered(const Type& type, const std::vector<Type>& patterns,
                                      int depth) const {
    if (depth > 64) {
        return false;
    }
    if (pattern_type_covers(type, patterns)) {
        return true;
    }
    if (type.is_class()) {
        const auto found = class_index_.find(type.class_name);
        if (found == class_index_.end()) {
            return false;
        }
        const ClassInfo& cls = classes_[static_cast<std::size_t>(found->second)];
        if (!cls.is_sealed) {
            return false;
        }
        for (int sub : cls.permitted_class_indices) {
            if (!sealed_type_covered(class_type_of(classes_[static_cast<std::size_t>(sub)]),
                                     patterns, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (type.is_interface()) {
        const auto found = interface_index_.find(type.class_name);
        if (found == interface_index_.end()) {
            return false;
        }
        const InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(found->second)];
        if (!iface.is_sealed) {
            return false;
        }
        for (int sub : iface.permitted_class_indices) {
            if (!sealed_type_covered(class_type_of(classes_[static_cast<std::size_t>(sub)]),
                                     patterns, depth + 1)) {
                return false;
            }
        }
        for (int sub : iface.permitted_interface_indices) {
            if (!sealed_type_covered(
                    Type::interface_type(interfaces_[static_cast<std::size_t>(sub)].name), patterns,
                    depth + 1)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

void TypeChecker::collect_missing_subtypes(const Type& type, const std::vector<Type>& patterns,
                                           std::vector<std::string>& missing, int depth) const {
    if (depth > 64) {
        return;
    }
    const auto add_missing = [&](const Type& subtype) {
        if (pattern_type_covers(subtype, patterns)) {
            return;
        }
        if (is_sealed_type(subtype)) {
            std::vector<std::string> nested;
            collect_missing_subtypes(subtype, patterns, nested, depth + 1);
            missing.insert(missing.end(), nested.begin(), nested.end());
        } else {
            missing.push_back(subtype.name());
        }
    };
    if (type.is_class()) {
        const auto found = class_index_.find(type.class_name);
        if (found == class_index_.end()) {
            return;
        }
        const ClassInfo& cls = classes_[static_cast<std::size_t>(found->second)];
        for (int sub : cls.permitted_class_indices) {
            add_missing(class_type_of(classes_[static_cast<std::size_t>(sub)]));
        }
    } else if (type.is_interface()) {
        const auto found = interface_index_.find(type.class_name);
        if (found == interface_index_.end()) {
            return;
        }
        const InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(found->second)];
        for (int sub : iface.permitted_class_indices) {
            add_missing(class_type_of(classes_[static_cast<std::size_t>(sub)]));
        }
        for (int sub : iface.permitted_interface_indices) {
            add_missing(Type::interface_type(interfaces_[static_cast<std::size_t>(sub)].name));
        }
    }
}

const TypeChecker::ClassInfo* TypeChecker::find_class(const std::string& name) const {
    const auto found = class_index_.find(name);
    if (found == class_index_.end()) {
        return nullptr;
    }
    return &classes_[static_cast<std::size_t>(found->second)];
}

const TypeChecker::ClassInfo* TypeChecker::class_at(int class_index) const {
    if (class_index < 0 || static_cast<std::size_t>(class_index) >= classes_.size()) {
        return nullptr;
    }
    return &classes_[static_cast<std::size_t>(class_index)];
}

const TypeChecker::InterfaceInfo* TypeChecker::find_interface(const std::string& name) const {
    const auto found = interface_index_.find(name);
    if (found == interface_index_.end()) {
        return nullptr;
    }
    return &interfaces_[static_cast<std::size_t>(found->second)];
}

const TypeChecker::EnumInfo* TypeChecker::find_enum(const std::string& name) const {
    const auto found = enum_index_.find(name);
    if (found == enum_index_.end()) {
        return nullptr;
    }
    return &enums_[static_cast<std::size_t>(found->second)];
}

std::optional<TypeChecker::ResolvedField> TypeChecker::lookup_field(
    int class_index, const std::string& name) const {
    int current = class_index;
    std::size_t guard = 0;
    while (current >= 0 && guard <= classes_.size()) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(current)];
        const auto found = cls.field_index.find(name);
        if (found != cls.field_index.end()) {
            return ResolvedField{&cls.fields[static_cast<std::size_t>(found->second)],
                                 cls.base_offset + found->second, current};
        }
        current = cls.parent_index;
        ++guard;
    }
    return std::nullopt;
}

std::optional<TypeChecker::ResolvedMethod> TypeChecker::lookup_method(
    int class_index, const std::string& name) const {
    int current = class_index;
    std::size_t guard = 0;
    while (current >= 0 && guard <= classes_.size()) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(current)];
        const auto found = cls.method_index.find(name);
        if (found != cls.method_index.end()) {
            return ResolvedMethod{&cls.methods[static_cast<std::size_t>(found->second)], current};
        }
        current = cls.parent_index;
        ++guard;
    }
    return std::nullopt;
}

std::optional<TypeChecker::ResolvedMethod> TypeChecker::lookup_effective_method(
    int class_index, const std::string& name) const {
    if (const std::optional<ResolvedMethod> found = lookup_method(class_index, name)) {
        return found;
    }
    if (class_index >= 0 && static_cast<std::size_t>(class_index) < classes_.size()) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(class_index)];
        const auto binding = cls.effective_defaults.find(name);
        if (binding != cls.effective_defaults.end() && binding->second.info != nullptr) {
            return ResolvedMethod{binding->second.info, class_index};
        }
    }
    return std::nullopt;
}

std::optional<TypeChecker::ResolvedMethod> TypeChecker::lookup_inheritable_method(
    int class_index, const std::string& name) const {
    int current = class_index;
    std::size_t guard = 0;
    while (current >= 0 && guard <= classes_.size()) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(current)];
        const auto found = cls.method_index.find(name);
        if (found != cls.method_index.end()) {
            const MethodInfo& method = cls.methods[static_cast<std::size_t>(found->second)];
            if (!method.is_private) {
                return ResolvedMethod{&method, current};
            }
        }
        current = cls.parent_index;
        ++guard;
    }
    return std::nullopt;
}

bool TypeChecker::class_derives_from(const std::string& derived,
                                     const std::string& base) const {
    const auto start = class_index_.find(derived);
    if (start == class_index_.end()) {
        return false;
    }
    int current = start->second;
    std::size_t guard = 0;
    while (current >= 0 && guard <= classes_.size()) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(current)];
        if (cls.name == base) {
            return true;
        }
        current = cls.parent_index;
        ++guard;
    }
    return false;
}

bool TypeChecker::interface_extends(const std::string& derived,
                                    const std::string& base) const {
    if (derived == base) {
        return true;
    }
    const auto start = interface_index_.find(derived);
    if (start == interface_index_.end()) {
        return false;
    }
    std::vector<int> stack{start->second};
    std::vector<bool> seen(interfaces_.size(), false);
    while (!stack.empty()) {
        const int current = stack.back();
        stack.pop_back();
        if (current < 0 || static_cast<std::size_t>(current) >= interfaces_.size()) {
            continue;
        }
        if (seen[static_cast<std::size_t>(current)]) {
            continue;
        }
        seen[static_cast<std::size_t>(current)] = true;
        const InterfaceInfo& iface = interfaces_[static_cast<std::size_t>(current)];
        if (iface.name == base) {
            return true;
        }
        for (int parent : iface.parent_indices) {
            stack.push_back(parent);
        }
    }
    return false;
}

bool TypeChecker::class_implements_interface(const std::string& class_name,
                                             const std::string& interface_name) const {
    const auto start = class_index_.find(class_name);
    if (start == class_index_.end()) {
        return false;
    }
    int current = start->second;
    std::size_t guard = 0;
    while (current >= 0 && guard <= classes_.size()) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(current)];
        for (const std::string& implemented : cls.implements) {
            if (interface_extends(implemented, interface_name)) {
                return true;
            }
        }
        current = cls.parent_index;
        ++guard;
    }
    return false;
}

bool TypeChecker::is_assignable(const Type& from, const Type& to) const {
    if (from == to) {
        return true;
    }
    if (!from.is_valid() || !to.is_valid() || from.is_error() || to.is_error()) {
        return false;
    }
    if (from.is_never()) {
        return true; // an expression that never produces a value fits any type
    }
    if (from.is_null()) {
        return to.is_nullable_reference();
    }
    if (to.is_nullable_reference()) {
        if (from.is_nullable_reference()) {
            return is_assignable(from.non_nullable(), to.non_nullable());
        }
        if (from.can_be_nullable() && !from.is_nullable()) {
            return is_assignable(from, to.non_nullable());
        }
        return false;
    }
    if (from.is_nullable_reference() || to.is_nullable()) {
        return false; // a nullable value cannot flow into a non-nullable type
    }
    if (to.kind == TypeKind::Result && from.kind == TypeKind::Result) {
        return is_assignable(from.result_value_type(), to.result_value_type()) &&
               is_assignable(from.result_error_type(), to.result_error_type());
    }
    if (to.kind == TypeKind::Function && from.kind == TypeKind::Function) {
        const std::vector<Type> from_params = from.function_param_types();
        const std::vector<Type> to_params = to.function_param_types();
        if (from_params.size() != to_params.size()) {
            return false;
        }
        for (std::size_t i = 0; i < from_params.size(); ++i) {
            if (!is_assignable(to_params[i], from_params[i])) {
                return false; // parameters are contravariant
            }
        }
        return is_assignable(from.function_return_type(), to.function_return_type());
    }
    if (to.is_interface() && from.is_interface()) {
        return interface_extends(from.class_name, to.class_name);
    }
    if (to.is_interface() && from.is_class()) {
        return class_implements_interface(from.class_name, to.class_name);
    }
    if (to.is_class() && from.is_class()) {
        return class_derives_from(from.class_name, to.class_name);
    }
    // Lists are invariant; interfaces do not extend other interfaces yet.
    return false;
}

void TypeChecker::reset_function_state() {
    scopes_.clear();
    locals_.clear();
    narrowed_.clear();
    next_slot_ = 0;
    loop_depth_ = 0;
    current_return_type_ = Type::unit();
    current_this_slot_ = 0;
    current_class_ = -1;
    current_interface_ = -1;
    current_is_initializer_ = false;
    checking_parent_args_ = false;
    allowed_fields_ = 0;
}

void TypeChecker::check_program_main(bool require_main) {
    if (!require_main) {
        return;
    }
    const auto found = function_index_.find(main_name_);
    main_index_ = found == function_index_.end() ? -1 : found->second;
    if (main_index_ < 0) {
        diagnostics_.error("T010", Span{}, "program must define 'Void main()'");
        return;
    }
    const FunctionInfo& main = functions_[static_cast<std::size_t>(main_index_)];
    const bool bad_params = main.is_generic || !main.param_types.empty();
    const bool bad_return = main.is_generic ||
                            (main.return_type.is_valid() && !main.return_type.is_unit());
    if (bad_params || bad_return) {
        diagnostics_.error("T010", main.name_span,
                           "main must be declared as 'Void main()' with no parameters and return type Void");
    }
}

HirFunction TypeChecker::check_function(const FunctionDecl& decl, int function_index) {
    return check_function_decl(decl, functions_[static_cast<std::size_t>(function_index)]);
}

HirFunction TypeChecker::check_function_decl(const FunctionDecl& decl, const FunctionInfo& info) {
    reset_function_state();
    current_return_type_ = info.return_type;

    push_scope();

    HirFunction function;
    function.name = decl.name;
    function.name_span = decl.name_span;
    function.span = decl.span;
    function.return_type = info.return_type;

    for (std::size_t i = 0; i < decl.params.size(); ++i) {
        const Param& param = decl.params[i];
        const Type type = info.param_types[i];
        (void)declare_local(param.name, type, false, param.name_span);
        function.params.push_back(HirParam{param.name, type, param.span});
    }

    bool always_returns = false;
    if (decl.body) {
        always_returns = check_statements(decl.body->statements, function.body);
    }

    if (info.return_type.is_valid() && !info.return_type.is_unit() && !always_returns) {
        diagnostics_.error("T008", info.name_span,
                           "function '" + info.name + "' must return a value of type " +
                               info.return_type.name() + " on all paths");
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    return function;
}

HirFunction TypeChecker::check_test_function(const TestDecl& test) {
    reset_function_state();
    current_return_type_ = Type::unit();
    push_scope();

    HirFunction function;
    function.name = "<test:" + test.name + ">";
    function.name_span = test.name_span;
    function.span = test.span;
    function.return_type = Type::unit();

    if (test.body) {
        (void)check_statements(test.body->statements, function.body);
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    return function;
}

HirFunction TypeChecker::check_method_function(const FunctionInfo& info) {
    reset_function_state();
    const ClassInfo& cls = classes_[static_cast<std::size_t>(info.class_index)];
    const FunctionDecl& decl = *info.decl;

    current_return_type_ = info.return_type;
    current_class_ = info.class_index;
    current_is_initializer_ = false;
    push_scope();

    HirFunction function;
    function.name = info.name;
    function.name_span = info.name_span;
    function.span = info.span;
    function.return_type = info.return_type;

    // Slot 0 is the receiver; bytecode calls pass `this` as the first argument.
    const Type this_type = class_type_of(cls);
    (void)next_slot_++;
    locals_.push_back(LocalInfo{"this", this_type, false, info.name_span});
    function.params.push_back(HirParam{"this", this_type, info.name_span});

    for (std::size_t i = 0; i < decl.params.size(); ++i) {
        const Param& param = decl.params[i];
        const Type type = info.param_types[i];
        (void)declare_local(param.name, type, false, param.name_span);
        function.params.push_back(HirParam{param.name, type, param.span});
    }

    const bool always_returns = check_statements(decl.body->statements, function.body);
    if (info.return_type.is_valid() && !info.return_type.is_unit() && !always_returns) {
        diagnostics_.error("T008", info.name_span,
                           "function '" + info.name + "' must return a value of type " +
                               info.return_type.name() + " on all paths");
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    current_class_ = -1;
    return function;
}

HirFunction TypeChecker::check_interface_default_function(const FunctionInfo& info) {
    reset_function_state();
    const InterfaceInfo& iface =
        interfaces_[static_cast<std::size_t>(info.interface_index)];
    const InterfaceMethodDecl& decl = *info.interface_decl;

    current_return_type_ = info.return_type;
    current_interface_ = info.interface_index;
    push_scope();

    HirFunction function;
    function.name = info.name;
    function.name_span = info.name_span;
    function.span = info.span;
    function.return_type = info.return_type;

    const Type this_type = Type::interface_type(iface.name);
    (void)next_slot_++;
    locals_.push_back(LocalInfo{"this", this_type, false, info.name_span});
    function.params.push_back(HirParam{"this", this_type, info.name_span});

    for (std::size_t i = 0; i < decl.params.size(); ++i) {
        const Param& param = decl.params[i];
        const Type type = info.param_types[i];
        (void)declare_local(param.name, type, false, param.name_span);
        function.params.push_back(HirParam{param.name, type, param.span});
    }

    const bool always_returns = check_statements(decl.body->statements, function.body);
    if (info.return_type.is_valid() && !info.return_type.is_unit() && !always_returns) {
        diagnostics_.error("T008", info.name_span,
                           "function '" + info.name + "' must return a value of type " +
                               info.return_type.name() + " on all paths");
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    current_interface_ = -1;
    return function;
}

HirFunction TypeChecker::check_constructor_function(const FunctionInfo& info) {
    reset_function_state();
    const ClassInfo& cls = classes_[static_cast<std::size_t>(info.class_index)];
    if (cls.is_record) {
        return check_record_constructor_function(info);
    }
    const ClassDecl& decl = *cls.decl;
    current_return_type_ = Type::unit();
    current_class_ = info.class_index;
    current_is_initializer_ = true;
    push_scope();

    HirFunction function;
    function.name = info.name;
    function.name_span = info.name_span;
    function.span = info.span;
    function.return_type = Type::unit();

    const Type this_type = class_type_of(cls);
    (void)next_slot_++;
    locals_.push_back(LocalInfo{"this", this_type, false, info.name_span});
    function.params.push_back(HirParam{"this", this_type, info.name_span});

    const auto make_this = [&]() {
        return std::make_unique<HirLocal>(info.name_span, this_type, 0, "this");
    };

    // Constructor parameters are ordinary (immutable) locals in scope for
    // parent-constructor arguments and field initializers.
    for (std::size_t i = 0; i < decl.ctor_params.size(); ++i) {
        const ClassCtorParam& param = decl.ctor_params[i];
        const Type type = cls.ctor_param_types[i];
        (void)declare_local(param.name, type, false, param.name_span);
        function.params.push_back(HirParam{param.name, type, param.span});
    }

    // 1. Initialise the parent first: parent fields must be ready before this
    //    class's body-field initializers run.
    if (cls.parent_index >= 0) {
        const ClassInfo& parent = classes_[static_cast<std::size_t>(cls.parent_index)];
        const Span parent_span = decl.parent_span;
        const std::size_t expected = parent.ctor_param_types.size();
        const std::size_t actual = decl.parent_args.size();
        if (actual != expected) {
            diagnostics_.error("T004", parent_span,
                               "parent constructor '" + parent.name + "' expects " +
                                   plural_arguments(expected) + ", found " + std::to_string(actual));
        }
        std::vector<HirExprPtr> call_args;
        call_args.reserve(decl.parent_args.size() + 1);
        call_args.push_back(make_this());
        checking_parent_args_ = true;
        allowed_fields_ = 0;
        for (std::size_t i = 0; i < decl.parent_args.size(); ++i) {
            const Type expected_type =
                i < parent.ctor_param_types.size() ? parent.ctor_param_types[i] : Type::error();
            HirExprPtr arg = check_expr(*decl.parent_args[i], expected_type);
            if (expected_type.is_valid() && !expected_type.is_error() && arg->type.is_valid() &&
                !arg->type.is_error() && !is_assignable(arg->type, expected_type)) {
                diagnostics_.error("T001", arg->span,
                                   "parent constructor argument " + std::to_string(i + 1) + " of '" +
                                       parent.name + "' expects " + expected_type.name() + ", found " +
                                       arg->type.name());
            }
            call_args.push_back(std::move(arg));
        }
        checking_parent_args_ = false;

        auto parent_call =
            std::make_unique<HirCall>(parent_span, Type::unit(), parent.name + ".<init>");
        parent_call->is_builtin = false;
        parent_call->virtual_dispatch = false;
        parent_call->function_index = parent.ctor_function_index;
        parent_call->args = std::move(call_args);
        function.body.push_back(
            std::make_unique<HirExprStmt>(parent_span, std::move(parent_call)));
    }

    // 2. Store the primary fields from the constructor parameter locals.
    for (std::size_t i = 0; i < static_cast<std::size_t>(cls.ctor_arity); ++i) {
        const ClassCtorParam& param = decl.ctor_params[i];
        const Type type = cls.ctor_param_types[i];
        auto value = std::make_unique<HirLocal>(param.name_span, type, static_cast<int>(i) + 1,
                                                param.name);
        function.body.push_back(std::make_unique<HirFieldSet>(
            param.span, make_this(), cls.base_offset + static_cast<int>(i), param.name,
            std::move(value)));
    }

    // 3. Body-field initializers, in declaration order. During field k only
    //    inherited fields, primary fields, and earlier body fields are readable.
    allowed_fields_ = cls.base_offset + cls.primary_field_count;
    for (std::size_t k = static_cast<std::size_t>(cls.primary_field_count);
         k < cls.fields.size(); ++k) {
        const FieldInfo& field = cls.fields[k];
        const int absolute_index = cls.base_offset + static_cast<int>(k);
        allowed_fields_ = absolute_index;
        HirExprPtr init = check_expr(*field.init_expr, field.type);
        if (init->type.is_valid() && !init->type.is_error() && field.type.is_valid() &&
            !field.type.is_error() && !is_assignable(init->type, field.type)) {
            diagnostics_.error("T001", field.init_expr->span,
                               "field '" + field.name + "' initializer type mismatch: expected " +
                                   field.type.name() + ", found " + init->type.name());
        }
        function.body.push_back(std::make_unique<HirFieldSet>(
            field.span, make_this(), absolute_index, field.name, std::move(init)));
        allowed_fields_ = absolute_index + 1;
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    current_class_ = -1;
    current_is_initializer_ = false;
    checking_parent_args_ = false;
    allowed_fields_ = 0;
    return function;
}

HirFunction TypeChecker::check_record_constructor_function(const FunctionInfo& info) {
    reset_function_state();
    const ClassInfo& cls = classes_[static_cast<std::size_t>(info.class_index)];
    const RecordDecl& decl = *cls.record_decl;
    current_return_type_ = Type::unit();
    current_class_ = info.class_index;
    current_is_initializer_ = true;
    push_scope();

    HirFunction function;
    function.name = info.name;
    function.name_span = info.name_span;
    function.span = info.span;
    function.return_type = Type::unit();

    const Type this_type = class_type_of(cls);
    (void)next_slot_++;
    locals_.push_back(LocalInfo{"this", this_type, false, info.name_span});
    function.params.push_back(HirParam{"this", this_type, info.name_span});

    for (std::size_t i = 0; i < decl.components.size(); ++i) {
        const RecordComponent& component = decl.components[i];
        const Type type = cls.ctor_param_types[i];
        // Component names were validated for duplicates during registration;
        // constructor parameters only need slots, not a lookup scope.
        (void)next_slot_++;
        locals_.push_back(LocalInfo{component.name, type, false, component.name_span});
        function.params.push_back(HirParam{component.name, type, component.span});
    }

    for (std::size_t i = 0; i < decl.components.size(); ++i) {
        const RecordComponent& component = decl.components[i];
        const Type type = cls.ctor_param_types[i];
        auto receiver = std::make_unique<HirLocal>(component.name_span, this_type, 0, "this");
        auto value = std::make_unique<HirLocal>(component.name_span, type,
                                                static_cast<int>(i) + 1, component.name);
        function.body.push_back(std::make_unique<HirFieldSet>(
            component.span, std::move(receiver), cls.base_offset + static_cast<int>(i),
            component.name, std::move(value)));
    }

    function.local_count = next_slot_;
    function.locals = std::move(locals_);
    pop_scope();
    current_class_ = -1;
    current_is_initializer_ = false;
    allowed_fields_ = 0;
    return function;
}

std::optional<Type> TypeChecker::resolve_type(const TypeRef& ref, bool allow_void) {
    const auto substitution = type_substitutions_.find(ref.name);
    if (substitution != type_substitutions_.end()) {
        if (!ref.args.empty()) {
            diagnostics_.error("T003", ref.span,
                               "type parameter '" + ref.name + "' does not take type arguments");
            return std::nullopt;
        }
        Type resolved = substitution->second;
        if (ref.nullable) {
            if (!resolved.can_be_nullable()) {
                diagnostics_.error(
                    "T036", ref.span,
                    "type '" + resolved.name() +
                        "?' is invalid: only String, List, Result, Func, class, interface, "
                        "enum, and record types can be nullable");
                return std::nullopt;
            }
            resolved = resolved.as_nullable();
        }
        return resolved;
    }
    const auto reject_args = [&](const char* type_name) -> bool {
        if (ref.args.empty()) {
            return false;
        }
        diagnostics_.error("T003", ref.span,
                           std::string("type '") + type_name + "' does not take type arguments");
        return true;
    };

    Type resolved = Type::error();
    if (ref.name == "Int") {
        if (reject_args("Int")) return std::nullopt;
        resolved = Type::int_type();
    } else if (ref.name == "Bool") {
        if (reject_args("Bool")) return std::nullopt;
        resolved = Type::bool_type();
    } else if (ref.name == "String") {
        if (reject_args("String")) return std::nullopt;
        resolved = Type::string_type();
    } else if (ref.name == "Void") {
        if (reject_args("Void")) return std::nullopt;
        if (!allow_void) {
            diagnostics_.error("T013", ref.span, "type Void is only allowed as a function return type");
            return std::nullopt;
        }
        resolved = Type::unit();
    } else if (ref.name == "List") {
        if (ref.args.size() != 1) {
            diagnostics_.error("T003", ref.span,
                               "type 'List' requires exactly one type argument, e.g. List<Int>");
            return std::nullopt;
        }
        std::optional<Type> element = resolve_type(ref.args[0], false);
        if (!element) {
            return std::nullopt;
        }
        resolved = Type::list_of(*element);
    } else if (ref.name == "Result") {
        if (ref.args.size() != 2) {
            diagnostics_.error("T003", ref.span,
                               "type 'Result' requires exactly two type arguments, e.g. Result<Int, String>");
            return std::nullopt;
        }
        std::optional<Type> success = resolve_type(ref.args[0], false);
        std::optional<Type> error = resolve_type(ref.args[1], false);
        if (!success || !error) {
            return std::nullopt;
        }
        resolved = Type::result_of(*success, *error);
    } else if (ref.name == "Func") {
        if (ref.args.empty()) {
            diagnostics_.error("T003", ref.span,
                               "type 'Func' requires at least one type argument (parameters..., return "
                               "type), e.g. Func<Int, String>");
            return std::nullopt;
        }
        std::vector<Type> params;
        params.reserve(ref.args.size() - 1);
        for (std::size_t i = 0; i + 1 < ref.args.size(); ++i) {
            std::optional<Type> param = resolve_type(ref.args[i], false);
            if (!param) {
                return std::nullopt;
            }
            params.push_back(*param);
        }
        std::optional<Type> return_type = resolve_type(ref.args.back(), true);
        if (!return_type) {
            return std::nullopt;
        }
        resolved = Type::function_of(std::move(params), *return_type);
    } else if (const auto class_found = class_index_.find(ref.name);
               class_found != class_index_.end()) {
        if (!ref.args.empty()) {
            diagnostics_.error("T003", ref.span,
                               "type '" + ref.name + "' does not take type arguments");
            return std::nullopt;
        }
        resolved = class_type_of(classes_[static_cast<std::size_t>(class_found->second)]);
    } else if (interface_index_.find(ref.name) != interface_index_.end()) {
        if (!ref.args.empty()) {
            diagnostics_.error("T003", ref.span,
                               "type '" + ref.name + "' does not take type arguments");
            return std::nullopt;
        }
        resolved = Type::interface_type(ref.name);
    } else if (enum_index_.find(ref.name) != enum_index_.end()) {
        if (!ref.args.empty()) {
            diagnostics_.error("T003", ref.span,
                               "type '" + ref.name + "' does not take type arguments");
            return std::nullopt;
        }
        resolved = Type::enum_type(ref.name);
    } else {
        std::vector<std::string> candidates = {"Int", "Bool", "String", "Void", "List", "Result", "Func"};
        for (const std::string& class_name : class_names()) {
            candidates.push_back(class_name);
        }
        for (const std::string& interface_name : interface_names()) {
            candidates.push_back(interface_name);
        }
        for (const std::string& enum_name : enum_names()) {
            candidates.push_back(enum_name);
        }
        const std::string suggestion = suggest(ref.name, candidates);
        std::string message = "unknown type '" + ref.name + "'";
        if (!suggestion.empty()) {
            message += "; did you mean '" + suggestion + "'?";
        }
        diagnostics_.error("T003", ref.span, std::move(message));
        return std::nullopt;
    }

    if (ref.nullable) {
        if (!resolved.can_be_nullable()) {
            diagnostics_.error("T036", ref.span,
                               "type '" + resolved.name() +
                                   "?' is invalid: only String, List, Result, Func, class, interface, "
                                   "enum, and record types can be nullable");
            return std::nullopt;
        }
        return resolved.as_nullable();
    }
    return resolved;
}

int TypeChecker::declare_local(const std::string& name, Type type, bool is_mutable, Span span) {
    const int slot = next_slot_++;
    locals_.push_back(LocalInfo{name, type, is_mutable, span});

    auto& scope = scopes_.back();
    const auto existing = scope.find(name);
    if (existing != scope.end()) {
        Diagnostic& diagnostic =
            diagnostics_.error("T009", span, "duplicate declaration of '" + name + "' in the same scope");
        const LineCol where = sources_.has(existing->second.span.file)
                                  ? sources_.get(existing->second.span.file)
                                        .line_col(existing->second.span.begin)
                                  : LineCol{};
        diagnostic.notes.push_back("previous declaration was at line " + std::to_string(where.line));
    }
    scope[name] = LocalVar{slot, type, is_mutable, name, span};
    return slot;
}

int TypeChecker::allocate_hidden_local(Type type, Span span) {
    const int slot = next_slot_++;
    locals_.push_back(LocalInfo{"", type, false, span});
    return slot;
}

const TypeChecker::LocalVar* TypeChecker::lookup_local(const std::string& name) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        const auto found = scope->find(name);
        if (found != scope->end()) {
            return &found->second;
        }
    }
    return nullptr;
}

Type TypeChecker::effective_local_type(const LocalVar& var) const {
    const auto found = narrowed_.find(var.slot);
    return found != narrowed_.end() ? found->second : var.type;
}

std::vector<TypeChecker::NarrowFact> TypeChecker::null_facts(const Expr& expr,
                                                             bool truthy) const {
    std::vector<NarrowFact> facts;
    if (expr.kind == ExprKind::Is) {
        if (!truthy) {
            return facts;
        }
        const auto& is_expr = static_cast<const IsExpr&>(expr);
        if (is_expr.operand->kind != ExprKind::Name) {
            return facts;
        }
        const auto& name = static_cast<const NameExpr&>(*is_expr.operand);
        const LocalVar* var = lookup_local(name.name);
        if (var == nullptr || !var->type.is_valid() || var->type.is_error()) {
            return facts;
        }
        const std::optional<Type> target = lookup_named_type_quiet(is_expr.type);
        if (!target) {
            return facts;
        }
        const Type target_base = target->non_nullable();
        const Type current = effective_local_type(*var);
        const Type current_base = current.non_nullable();
        const bool current_nominal = current_base.is_class() || current_base.is_interface() ||
                                     current_base.is_enum();
        const bool target_nominal = target_base.is_class() || target_base.is_interface() ||
                                    target_base.is_enum();
        if (!current_nominal || !target_nominal || !types_may_overlap(current_base, target_base)) {
            return facts;
        }
        Type narrowed = Type::error();
        if (is_assignable(target_base, current_base)) {
            narrowed = target_base;
        } else if (is_assignable(current_base, target_base)) {
            narrowed = current_base;
        } else {
            narrowed = target_base;
        }
        facts.push_back(NarrowFact{var->slot, narrowed});
        return facts;
    }
    if (expr.kind != ExprKind::Binary) {
        return facts;
    }
    const auto& binary = static_cast<const BinaryExpr&>(expr);
    const auto append = [&](const std::vector<NarrowFact>& more) {
        facts.insert(facts.end(), more.begin(), more.end());
    };
    if (binary.op == BinaryOp::And) {
        if (truthy) {
            append(null_facts(*binary.lhs, true));
            append(null_facts(*binary.rhs, true));
        }
        return facts;
    }
    if (binary.op == BinaryOp::Or) {
        if (!truthy) {
            append(null_facts(*binary.lhs, false));
            append(null_facts(*binary.rhs, false));
        }
        return facts;
    }
    if (binary.op != BinaryOp::Eq && binary.op != BinaryOp::NotEq) {
        return facts;
    }
    const Expr* name_expr = nullptr;
    if (binary.rhs->kind == ExprKind::NullLit && binary.lhs->kind == ExprKind::Name) {
        name_expr = binary.lhs.get();
    } else if (binary.lhs->kind == ExprKind::NullLit && binary.rhs->kind == ExprKind::Name) {
        name_expr = binary.rhs.get();
    }
    if (name_expr == nullptr) {
        return facts;
    }
    // `x != null` narrows when truthy; `x == null` narrows when falsy.
    const bool narrow_when = binary.op == BinaryOp::Eq ? !truthy : truthy;
    if (!narrow_when) {
        return facts;
    }
    const auto& name = static_cast<const NameExpr&>(*name_expr);
    const LocalVar* var = lookup_local(name.name);
    if (var != nullptr && var->type.is_nullable_reference()) {
        facts.push_back(NarrowFact{var->slot, var->type.non_nullable()});
    }
    return facts;
}

void TypeChecker::apply_facts(const std::vector<NarrowFact>& facts) {
    for (const NarrowFact& fact : facts) {
        narrowed_[fact.slot] = fact.type;
    }
}

void TypeChecker::push_scope() {
    scopes_.emplace_back();
}

void TypeChecker::pop_scope() {
    if (!scopes_.empty()) {
        scopes_.pop_back();
    }
}

std::vector<std::string> TypeChecker::visible_local_names() const {
    std::vector<std::string> names;
    for (const auto& scope : scopes_) {
        for (const auto& entry : scope) {
            names.push_back(entry.first);
        }
    }
    return names;
}

std::vector<std::string> TypeChecker::function_names() const {
    std::vector<std::string> names;
    names.reserve(function_index_.size());
    for (const auto& entry : function_index_) {
        names.push_back(entry.first);
    }
    return names;
}

std::vector<std::string> TypeChecker::class_names() const {
    std::vector<std::string> names;
    names.reserve(class_index_.size());
    for (const auto& entry : class_index_) {
        names.push_back(entry.first);
    }
    return names;
}

std::vector<std::string> TypeChecker::interface_names() const {
    std::vector<std::string> names;
    names.reserve(interface_index_.size());
    for (const auto& entry : interface_index_) {
        names.push_back(entry.first);
    }
    return names;
}

std::vector<std::string> TypeChecker::enum_names() const {
    std::vector<std::string> names;
    names.reserve(enum_index_.size());
    for (const auto& entry : enum_index_) {
        names.push_back(entry.first);
    }
    return names;
}

bool TypeChecker::check_statements(const std::vector<StmtPtr>& statements,
                                   std::vector<HirStmtPtr>& out) {
    bool always_returns = false;
    for (const StmtPtr& statement : statements) {
        if (check_stmt(*statement, out)) {
            always_returns = true;
        }
    }
    return always_returns;
}

bool TypeChecker::check_block_into(const BlockStmt& block, std::vector<HirStmtPtr>& out) {
    push_scope();
    const bool result = check_statements(block.statements, out);
    pop_scope();
    return result;
}

bool TypeChecker::check_stmt(const Stmt& stmt, std::vector<HirStmtPtr>& out) {
    switch (stmt.kind) {
        case StmtKind::Block: {
            const auto& block = static_cast<const BlockStmt&>(stmt);
            return check_block_into(block, out);
        }
        case StmtKind::VarDecl: {
            const auto& decl = static_cast<const VarDeclStmt&>(stmt);
            Type declared = Type::error();
            const bool has_annotation = decl.type.has_value();
            if (has_annotation) {
                std::optional<Type> annotated = resolve_type(*decl.type, false);
                if (annotated) {
                    declared = *annotated;
                }
            }

            HirExprPtr init = check_expr(*decl.init, declared);

            if (has_annotation) {
                if (declared.is_valid() && !init->type.is_error() && init->type.is_valid() &&
                    !is_assignable(init->type, declared)) {
                    diagnostics_.error("T001", decl.init->span,
                                       "type mismatch: expected " + declared.name() + ", found " +
                                           init->type.name());
                }
            } else if (init->type.is_valid() && !init->type.is_error()) {
                if (init->type.is_unit()) {
                    diagnostics_.error("T011", decl.init->span,
                                       "cannot bind a Void value to a variable; '" + decl.name +
                                           "' needs a value");
                    declared = Type::error();
                } else {
                    declared = init->type;
                }
            }

            const int slot = declare_local(decl.name, declared, !decl.is_final, decl.name_span);
            out.push_back(std::make_unique<HirVarDecl>(decl.span, slot, decl.name, declared,
                                                       std::move(init)));
            return false;
        }
        case StmtKind::Assign: {
            const auto& assign = static_cast<const AssignStmt&>(stmt);
            const LocalVar* var = lookup_local(assign.name);
            if (var != nullptr) {
                HirExprPtr value = check_expr(*assign.value, var->type);
                if (!var->is_mutable) {
                    Diagnostic& diagnostic = diagnostics_.error(
                        "T006", assign.name_span,
                        "cannot assign to immutable variable '" + assign.name + "'");
                    diagnostic.notes.push_back(
                        "variables declared with 'final' and function parameters cannot be reassigned; "
                        "remove 'final' or declare the variable inside the method");
                }
                if (value->type.is_valid() && !value->type.is_error() && var->type.is_valid() &&
                    !var->type.is_error() && !is_assignable(value->type, var->type)) {
                    diagnostics_.error("T001", assign.value->span,
                                       "type mismatch in assignment: expected " + var->type.name() +
                                           ", found " + value->type.name());
                }
                narrowed_.erase(var->slot);
                out.push_back(std::make_unique<HirAssign>(assign.span, var->slot, assign.name,
                                                          std::move(value)));
                return false;
            }

            // Inside a method, a bare name may refer to a field of `this`.
            if (current_class_ >= 0) {
                const std::optional<ResolvedField> resolved =
                    lookup_field(current_class_, assign.name);
                if (resolved) {
                    const FieldInfo& field = *resolved->info;
                    if (field.is_private && !can_access_private(resolved->owner_class)) {
                        const ClassInfo& owner =
                            classes_[static_cast<std::size_t>(resolved->owner_class)];
                        diagnostics_.error(
                            "T034", assign.name_span,
                            "field '" + field.name + "' of class '" + owner.name + "' is private");
                        return false;
                    }
                    const ClassInfo& cls = classes_[static_cast<std::size_t>(current_class_)];
                    HirExprPtr value = check_expr(*assign.value, field.type);
                    if (!field.is_mutable) {
                        diagnostics_.error("T025", assign.name_span,
                                           "cannot assign to immutable field '" + field.name + "'");
                    }
                    if (value->type.is_valid() && !value->type.is_error() && field.type.is_valid() &&
                        !field.type.is_error() && !is_assignable(value->type, field.type)) {
                        diagnostics_.error("T001", assign.value->span,
                                           "type mismatch in assignment: expected " + field.type.name() +
                                               ", found " + value->type.name());
                    }
                    auto receiver = std::make_unique<HirLocal>(
                        assign.name_span, class_type_of(cls), current_this_slot_, "this");
                    out.push_back(std::make_unique<HirFieldSet>(
                        assign.span, std::move(receiver), resolved->absolute_index, field.name,
                        std::move(value)));
                    return false;
                }
            }

            HirExprPtr value = check_expr(*assign.value);
            std::string message = "undefined variable '" + assign.name + "'";
            const auto found_function = function_index_.find(assign.name);
            if (found_function != function_index_.end()) {
                message += "; '" + assign.name + "' is a function, not a variable";
            } else {
                const std::string candidate = suggest(assign.name, visible_local_names());
                if (!candidate.empty()) {
                    message += "; did you mean '" + candidate + "'?";
                }
            }
            diagnostics_.error("T002", assign.name_span, std::move(message));
            out.push_back(std::make_unique<HirAssign>(assign.span, -1, assign.name, std::move(value)));
            return false;
        }
        case StmtKind::MemberAssign: {
            const auto& assign = static_cast<const MemberAssignStmt&>(stmt);
            HirExprPtr receiver = check_expr(*assign.receiver);
            const Type receiver_type = receiver->type;
            if (receiver_type.is_valid() && !receiver_type.is_error() &&
                receiver_type.is_nullable_reference()) {
                diagnostics_.error("T037", assign.member_span,
                                   "cannot assign to field '" + assign.member +
                                       "' on nullable type " + receiver_type.name() +
                                       "; check for null or use '!'");
                HirExprPtr value = check_expr(*assign.value);
                out.push_back(std::make_unique<HirFieldSet>(assign.span, std::move(receiver), -1,
                                                            assign.member, std::move(value)));
                return false;
            }
            const ClassInfo* cls = receiver_type.is_valid() && !receiver_type.is_error() &&
                                           receiver_type.is_class()
                                       ? find_class(receiver_type.class_name)
                                       : nullptr;
            if (receiver_type.is_valid() && !receiver_type.is_error() && !cls) {
                diagnostics_.error("T023", assign.member_span,
                                   "cannot assign to field '" + assign.member + "' on type " +
                                       receiver_type.name());
                HirExprPtr value = check_expr(*assign.value);
                out.push_back(std::make_unique<HirFieldSet>(assign.span, std::move(receiver), -1,
                                                            assign.member, std::move(value)));
                return false;
            }
            if (cls == nullptr) {
                HirExprPtr value = check_expr(*assign.value);
                out.push_back(std::make_unique<HirFieldSet>(assign.span, std::move(receiver), -1,
                                                            assign.member, std::move(value)));
                return false;
            }
            const auto class_it = class_index_.find(receiver_type.class_name);
            const int receiver_class_index = class_it != class_index_.end() ? class_it->second : -1;
            const std::optional<ResolvedField> resolved =
                lookup_field(receiver_class_index, assign.member);
            if (!resolved) {
                diagnostics_.error("T023", assign.member_span,
                                   "type '" + cls->name + "' has no field '" + assign.member + "'");
                HirExprPtr value = check_expr(*assign.value);
                out.push_back(std::make_unique<HirFieldSet>(assign.span, std::move(receiver), -1,
                                                            assign.member, std::move(value)));
                return false;
            }
            const FieldInfo& field = *resolved->info;
            if (field.is_private && !can_access_private(resolved->owner_class)) {
                const ClassInfo& owner = classes_[static_cast<std::size_t>(resolved->owner_class)];
                diagnostics_.error(
                    "T034", assign.member_span,
                    "field '" + field.name + "' of class '" + owner.name + "' is private");
                HirExprPtr value = check_expr(*assign.value, field.type);
                out.push_back(std::make_unique<HirFieldSet>(assign.span, std::move(receiver), -1,
                                                            assign.member, std::move(value)));
                return false;
            }
            HirExprPtr value = check_expr(*assign.value, field.type);
            if (!field.is_mutable) {
                diagnostics_.error("T025", assign.member_span,
                                   "cannot assign to immutable field '" + field.name + "'");
            }
            if (value->type.is_valid() && !value->type.is_error() && field.type.is_valid() &&
                !field.type.is_error() && !is_assignable(value->type, field.type)) {
                diagnostics_.error("T001", assign.value->span,
                                   "type mismatch in assignment: expected " + field.type.name() +
                                       ", found " + value->type.name());
            }
            out.push_back(std::make_unique<HirFieldSet>(
                assign.span, std::move(receiver), resolved->absolute_index, field.name,
                std::move(value)));
            return false;
        }
        case StmtKind::IndexAssign: {
            const auto& assign = static_cast<const IndexAssignStmt&>(stmt);
            HirExprPtr target = check_expr(*assign.target);
            const Type target_type = target->type;
            const bool target_is_list = target_type.is_valid() && !target_type.is_error() &&
                                        target_type.is_list();
            const Type element = target_is_list ? target_type.element_type() : Type::error();

            HirExprPtr index = check_expr(*assign.index, Type::int_type());
            if (target_type.is_valid() && !target_type.is_error() &&
                target_type.is_nullable_reference()) {
                diagnostics_.error("T037", assign.target->span,
                                   "cannot assign to an element of nullable type " +
                                       target_type.name() + "; check for null or use '!'");
            } else if (target_type.is_valid() && !target_type.is_error() && !target_type.is_list()) {
                diagnostics_.error("T015", assign.target->span,
                                   "cannot assign to an element of type " + target_type.name() +
                                       "; only List supports index assignment");
            }
            if (index->type.is_valid() && !index->type.is_error() &&
                index->type != Type::int_type()) {
                diagnostics_.error("T016", assign.index->span,
                                   "list index must be Int, found " + index->type.name());
            }

            HirExprPtr value = check_expr(*assign.value, element);
            if (value->type.is_valid() && !value->type.is_error()) {
                if (target_is_list && value->type.is_unit()) {
                    diagnostics_.error("T011", assign.value->span,
                                       "cannot store a Void value in a list");
                } else if (target_is_list && !is_assignable(value->type, element)) {
                    diagnostics_.error("T001", assign.value->span,
                                       "list element type mismatch: expected " + element.name() +
                                           ", found " + value->type.name());
                }
            }
            out.push_back(std::make_unique<HirIndexAssign>(assign.span, std::move(target),
                                                           std::move(index), std::move(value)));
            return false;
        }
        case StmtKind::If: {
            const auto& branch = static_cast<const IfStmt&>(stmt);
            HirExprPtr cond = check_expr(*branch.cond, Type::bool_type());
            if (cond->type.is_valid() && !cond->type.is_error() && cond->type != Type::bool_type()) {
                diagnostics_.error("T007", branch.cond->span,
                                   "condition must be Bool, found " + cond->type.name());
            }
            const std::vector<NarrowFact> true_facts = null_facts(*branch.cond, true);
            const std::vector<NarrowFact> false_facts = null_facts(*branch.cond, false);
            const auto saved = narrowed_;
            apply_facts(true_facts);
            auto hir_if = std::make_unique<HirIf>(branch.span, std::move(cond),
                                                  branch.else_branch != nullptr);
            const bool then_returns = check_block_into(*branch.then_block, hir_if->then_body);
            narrowed_ = saved;
            apply_facts(false_facts);
            bool else_returns = false;
            if (branch.else_branch) {
                if (branch.else_branch->kind == StmtKind::Block) {
                    else_returns = check_block_into(
                        static_cast<const BlockStmt&>(*branch.else_branch), hir_if->else_body);
                } else {
                    else_returns = check_stmt(*branch.else_branch, hir_if->else_body);
                }
            }
            narrowed_ = saved;
            // After the if, only facts on the continuing path survive: a
            // branch that always returns removes its path from consideration.
            if (branch.else_branch == nullptr) {
                if (then_returns) {
                    apply_facts(false_facts);
                }
            } else if (then_returns && !else_returns) {
                apply_facts(false_facts);
            } else if (else_returns && !then_returns) {
                apply_facts(true_facts);
            }
            const bool always = branch.else_branch != nullptr && then_returns && else_returns;
            out.push_back(std::move(hir_if));
            return always;
        }
        case StmtKind::While: {
            const auto& loop = static_cast<const WhileStmt&>(stmt);
            HirExprPtr cond = check_expr(*loop.cond, Type::bool_type());
            if (cond->type.is_valid() && !cond->type.is_error() && cond->type != Type::bool_type()) {
                diagnostics_.error("T007", loop.cond->span,
                                   "condition must be Bool, found " + cond->type.name());
            }
            auto hir_while = std::make_unique<HirWhile>(loop.span, std::move(cond));
            const auto saved = narrowed_;
            apply_facts(null_facts(*loop.cond, true));
            ++loop_depth_;
            check_block_into(*loop.body, hir_while->body);
            --loop_depth_;
            narrowed_ = saved;
            out.push_back(std::move(hir_while));
            return false;
        }
        case StmtKind::For: {
            const auto& loop = static_cast<const ForStmt&>(stmt);
            const std::optional<Type> resolved_var_type = resolve_type(loop.var_type, false);
            const Type loop_var_type = resolved_var_type.value_or(Type::error());
            const bool loop_var_valid = loop_var_type.is_valid() && !loop_var_type.is_error();
            if (loop.is_range) {
                HirExprPtr start = check_expr(*loop.range_start, Type::int_type());
                HirExprPtr end = check_expr(*loop.range_end, Type::int_type());
                if (start->type.is_valid() && !start->type.is_error() &&
                    start->type != Type::int_type()) {
                    diagnostics_.error("T018", loop.range_start->span,
                                       "for range start must be Int, found " + start->type.name());
                }
                if (end->type.is_valid() && !end->type.is_error() &&
                    end->type != Type::int_type()) {
                    diagnostics_.error("T018", loop.range_end->span,
                                       "for range end must be Int, found " + end->type.name());
                }
                if (loop_var_valid && loop_var_type != Type::int_type()) {
                    diagnostics_.error("T018", loop.var_type.span,
                                       "for range loop variable must be Int, found " +
                                           loop_var_type.name());
                }

                push_scope();
                const int loop_slot = declare_local(
                    loop.name, loop_var_valid ? loop_var_type : Type::error(), false, loop.name_span);
                const int end_slot = allocate_hidden_local(Type::int_type(), loop.span);
                auto hir_for = std::make_unique<HirFor>(loop.span, HirFor::Mode::Range, loop_slot);
                hir_for->start = std::move(start);
                hir_for->end = std::move(end);
                hir_for->end_slot = end_slot;
                ++loop_depth_;
                check_statements(loop.body->statements, hir_for->body);
                --loop_depth_;
                pop_scope();
                out.push_back(std::move(hir_for));
                return false;
            }

            HirExprPtr iterable = check_expr(*loop.iterable);
            const Type iterable_type = iterable->type;
            Type element = Type::error();
            const bool iterable_ok = iterable_type.is_valid() && !iterable_type.is_error();
            if (iterable_ok) {
                if (!iterable_type.is_list()) {
                    diagnostics_.error("T019", loop.iterable->span,
                                       "for-in expects a List, found " + iterable_type.name());
                } else {
                    element = iterable_type.element_type();
                }
            }
            if (iterable_ok && iterable_type.is_list() && loop_var_valid &&
                element.is_valid() && !element.is_error() &&
                !is_assignable(element, loop_var_type)) {
                diagnostics_.error("T001", loop.var_type.span,
                                   "for-in loop variable of type " + loop_var_type.name() +
                                       " cannot hold list element type " + element.name());
            }

            push_scope();
            const int loop_slot = declare_local(
                loop.name, loop_var_valid ? loop_var_type : Type::error(), false, loop.name_span);
            const int iterable_slot = allocate_hidden_local(iterable_ok ? iterable_type : Type::error(),
                                                            loop.span);
            const int index_slot = allocate_hidden_local(Type::int_type(), loop.span);
            auto hir_for = std::make_unique<HirFor>(loop.span, HirFor::Mode::List, loop_slot);
            hir_for->start = std::move(iterable);
            hir_for->iterable_slot = iterable_slot;
            hir_for->index_slot = index_slot;
            ++loop_depth_;
            check_statements(loop.body->statements, hir_for->body);
            --loop_depth_;
            pop_scope();
            out.push_back(std::move(hir_for));
            return false;
        }
        case StmtKind::Break: {
            if (loop_depth_ == 0) {
                diagnostics_.error("T020", stmt.span, "'break' can only be used inside a loop");
            }
            out.push_back(std::make_unique<HirBreak>(stmt.span));
            return false;
        }
        case StmtKind::Continue: {
            if (loop_depth_ == 0) {
                diagnostics_.error("T020", stmt.span, "'continue' can only be used inside a loop");
            }
            out.push_back(std::make_unique<HirContinue>(stmt.span));
            return false;
        }
        case StmtKind::Return: {
            const auto& ret = static_cast<const ReturnStmt&>(stmt);
            HirExprPtr value;
            if (current_return_type_.is_valid() && current_return_type_.is_unit()) {
                if (ret.value) {
                    value = check_expr(*ret.value);
                    diagnostics_.error("T008", ret.value->span,
                                       "cannot return a value from a function with return type Void");
                    value.reset();
                }
            } else if (current_return_type_.is_error()) {
                if (ret.value) {
                    value = check_expr(*ret.value);
                }
            } else {
                if (!ret.value) {
                    diagnostics_.error("T008", ret.span,
                                       "missing return value; expected " +
                                           current_return_type_.name());
                } else {
                    value = check_expr(*ret.value, current_return_type_);
                    if (value->type.is_valid() && !value->type.is_error()) {
                        if (value->type.is_unit()) {
                            diagnostics_.error("T008", ret.value->span,
                                               "cannot return a Void value from a function returning " +
                                                   current_return_type_.name());
                        } else if (!is_assignable(value->type, current_return_type_)) {
                            diagnostics_.error("T008", ret.value->span,
                                               "cannot return a value of type " + value->type.name() +
                                                   " from a function returning " +
                                                   current_return_type_.name());
                        }
                    }
                }
            }
            out.push_back(std::make_unique<HirReturn>(ret.span, std::move(value)));
            return true;
        }
        case StmtKind::Expr: {
            const auto& expr_stmt = static_cast<const ExprStmt&>(stmt);
            HirExprPtr expr = check_expr(*expr_stmt.expr);
            // Expressions of the bottom type (e.g. panic) never fall through.
            const bool never_returns = expr->type.is_never();
            out.push_back(std::make_unique<HirExprStmt>(expr_stmt.span, std::move(expr)));
            return never_returns;
        }
    }
    return false;
}

HirExprPtr TypeChecker::check_expr(const Expr& expr, const Type& expected) {
    switch (expr.kind) {
        case ExprKind::IntLit: {
            const auto& lit = static_cast<const IntLitExpr&>(expr);
            return std::make_unique<HirIntLit>(lit.span, lit.value);
        }
        case ExprKind::BoolLit: {
            const auto& lit = static_cast<const BoolLitExpr&>(expr);
            return std::make_unique<HirBoolLit>(lit.span, lit.value);
        }
        case ExprKind::StringLit: {
            const auto& lit = static_cast<const StringLitExpr&>(expr);
            return std::make_unique<HirStringLit>(lit.span, lit.value);
        }
        case ExprKind::NullLit:
            return std::make_unique<HirNullLit>(expr.span);
        case ExprKind::NonNull: {
            const auto& non_null = static_cast<const NonNullExpr&>(expr);
            HirExprPtr operand = check_expr(*non_null.operand);
            if (!operand->type.is_valid() || operand->type.is_error()) {
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (operand->type.is_null()) {
                diagnostics_.error("T037", expr.span, "cannot apply '!' to null");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (operand->type.is_unit()) {
                diagnostics_.error("T037", expr.span,
                                   "operator '!' cannot be applied to a Void value");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (operand->type.is_nullable_reference()) {
                return std::make_unique<HirNonNull>(expr.span, operand->type.non_nullable(),
                                                    std::move(operand));
            }
            return operand; // redundant assertion on a non-null value
        }
        case ExprKind::Is: {
            const auto& is_expr = static_cast<const IsExpr&>(expr);
            HirExprPtr operand = check_expr(*is_expr.operand);
            std::optional<Type> target = resolve_type(is_expr.type, false);
            if (!operand->type.is_valid() || operand->type.is_error() || !target) {
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            const Type operand_base = operand->type.non_nullable();
            const Type target_base = target->non_nullable();
            const bool operand_nominal = operand_base.is_class() || operand_base.is_interface() ||
                                         operand_base.is_enum();
            const bool target_nominal = target_base.is_class() || target_base.is_interface() ||
                                        target_base.is_enum();
            if (!operand_nominal) {
                diagnostics_.error("T040", is_expr.operand->span,
                                   "type test requires a nominal class, interface, enum, or record "
                                   "operand, found " +
                                       operand->type.name());
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (!target_nominal) {
                diagnostics_.error("T040", is_expr.type.span,
                                   "type test target must be a class, interface, enum, or record "
                                   "type, found " +
                                       target->name());
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (target->nullable) {
                diagnostics_.error("T040", is_expr.type.span,
                                   "type test target cannot be nullable; test for null separately");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (!types_may_overlap(operand_base, target_base)) {
                diagnostics_.error("T040", expr.span,
                                   "type test between '" + operand->type.name() + "' and '" +
                                       target->name() + "' can never succeed");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            int kind = 0;
            int index = -1;
            if (target_base.is_enum()) {
                kind = 2;
                const auto found = enum_index_.find(target_base.class_name);
                index = found != enum_index_.end() ? found->second : -1;
            } else if (target_base.is_class()) {
                kind = 0;
                const auto found = class_index_.find(target_base.class_name);
                index = found != class_index_.end() ? found->second : -1;
            } else {
                kind = 1;
                const auto found = interface_index_.find(target_base.class_name);
                index = found != interface_index_.end() ? found->second : -1;
            }
            return std::make_unique<HirIsTest>(expr.span, std::move(operand), kind, index);
        }
        case ExprKind::As: {
            const auto& as_expr = static_cast<const AsExpr&>(expr);
            HirExprPtr operand = check_expr(*as_expr.operand);
            std::optional<Type> target = resolve_type(as_expr.type, false);
            if (!operand->type.is_valid() || operand->type.is_error() || !target) {
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            const Type operand_base = operand->type.non_nullable();
            const Type target_base = target->non_nullable();
            const bool operand_nominal = operand_base.is_class() || operand_base.is_interface() ||
                                         operand_base.is_enum();
            const bool target_nominal = target_base.is_class() || target_base.is_interface() ||
                                        target_base.is_enum();
            if (!operand_nominal) {
                diagnostics_.error("T040", as_expr.operand->span,
                                   "type cast requires a nominal class, interface, enum, or record "
                                   "operand, found " +
                                       operand->type.name());
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (!target_nominal) {
                diagnostics_.error("T040", as_expr.type.span,
                                   "type cast target must be a class, interface, enum, or record "
                                   "type, found " +
                                       target->name());
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (!types_may_overlap(operand_base, target_base)) {
                diagnostics_.error("T040", expr.span,
                                   "type cast between '" + operand->type.name() + "' and '" +
                                       target->name() + "' can never succeed");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            int kind = 0;
            int index = -1;
            if (target_base.is_enum()) {
                kind = 2;
                const auto found = enum_index_.find(target_base.class_name);
                index = found != enum_index_.end() ? found->second : -1;
            } else if (target_base.is_class()) {
                kind = 0;
                const auto found = class_index_.find(target_base.class_name);
                index = found != class_index_.end() ? found->second : -1;
            } else {
                kind = 1;
                const auto found = interface_index_.find(target_base.class_name);
                index = found != interface_index_.end() ? found->second : -1;
            }
            return std::make_unique<HirAsCast>(expr.span, *target, std::move(operand), kind,
                                               index);
        }
        case ExprKind::Name: {
            const auto& name = static_cast<const NameExpr&>(expr);
            const LocalVar* var = lookup_local(name.name);
            if (var != nullptr) {
                const Type effective = effective_local_type(*var);
                return std::make_unique<HirLocal>(name.span, effective, var->slot, name.name);
            }
            if (current_class_ >= 0) {
                const std::optional<ResolvedField> resolved =
                    lookup_field(current_class_, name.name);
                if (resolved) {
                    const FieldInfo& field = *resolved->info;
                    if (field.is_private && !can_access_private(resolved->owner_class)) {
                        const ClassInfo& owner =
                            classes_[static_cast<std::size_t>(resolved->owner_class)];
                        diagnostics_.error(
                            "T034", name.span,
                            "field '" + field.name + "' of class '" + owner.name + "' is private");
                        return std::make_unique<HirErrorExpr>(name.span);
                    }
                    if (current_is_initializer_ &&
                        resolved->absolute_index >= allowed_fields_) {
                        diagnostics_.error("T022", name.span,
                                           "field '" + field.name + "' is used before it is initialized");
                        return std::make_unique<HirErrorExpr>(name.span);
                    }
                    const ClassInfo& cls = classes_[static_cast<std::size_t>(current_class_)];
                    auto receiver = std::make_unique<HirLocal>(
                        name.span, class_type_of(cls), current_this_slot_, "this");
                    return std::make_unique<HirFieldGet>(
                        name.span, field.type, std::move(receiver), resolved->absolute_index,
                        field.name);
                }
            }
            const auto function_found = function_index_.find(name.name);
            if (function_found != function_index_.end()) {
                const FunctionInfo& info =
                    functions_[static_cast<std::size_t>(function_found->second)];
                if (info.is_generic) {
                    diagnostics_.error(
                        "T043", name.span,
                        "generic function '" + name.name + "' cannot be used as a value");
                    return std::make_unique<HirErrorExpr>(name.span);
                }
                const Type function_type =
                    Type::function_of(info.param_types, info.return_type);
                return std::make_unique<HirLambda>(name.span, function_type, info.index,
                                                   std::vector<int>{});
            }
            std::string message = "undefined variable '" + name.name + "'";
            {
                const std::string candidate = suggest(name.name, visible_local_names());
                if (!candidate.empty()) {
                    message += "; did you mean '" + candidate + "'?";
                }
            }
            diagnostics_.error("T002", name.span, std::move(message));
            return std::make_unique<HirErrorExpr>(name.span);
        }
        case ExprKind::This: {
            if (current_class_ < 0 && current_interface_ < 0) {
                diagnostics_.error("T021", expr.span, "'this' is only valid inside a method");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (current_class_ >= 0 && current_is_initializer_) {
                diagnostics_.error("T021", expr.span,
                                   checking_parent_args_
                                       ? "'this' cannot be used in a parent constructor call"
                                       : "'this' cannot be used in a field initializer");
                return std::make_unique<HirErrorExpr>(expr.span);
            }
            if (current_interface_ >= 0) {
                const InterfaceInfo& iface =
                    interfaces_[static_cast<std::size_t>(current_interface_)];
                return std::make_unique<HirLocal>(
                    expr.span, Type::interface_type(iface.name), current_this_slot_, "this");
            }
            const ClassInfo& cls = classes_[static_cast<std::size_t>(current_class_)];
            return std::make_unique<HirLocal>(expr.span, class_type_of(cls), current_this_slot_, "this");
        }
        case ExprKind::Unary:
            return check_unary(static_cast<const UnaryExpr&>(expr));
        case ExprKind::Binary:
            return check_binary(static_cast<const BinaryExpr&>(expr));
        case ExprKind::Call:
            return check_call(static_cast<const CallExpr&>(expr), expected);
        case ExprKind::CallValue:
            return check_call_value(static_cast<const CallValueExpr&>(expr));
        case ExprKind::Lambda:
            return check_lambda(static_cast<const LambdaExpr&>(expr), expected);
        case ExprKind::Try:
            return check_try(static_cast<const TryExpr&>(expr));
        case ExprKind::ListLit:
            return check_list_literal(static_cast<const ListLitExpr&>(expr), expected);
        case ExprKind::Index:
            return check_index(static_cast<const IndexExpr&>(expr));
        case ExprKind::Member:
            return check_member(static_cast<const MemberExpr&>(expr));
        case ExprKind::MethodCall:
            return check_method_call(static_cast<const MethodCallExpr&>(expr));
        case ExprKind::Match:
            return check_match(static_cast<const MatchExpr&>(expr), expected);
    }
    return std::make_unique<HirErrorExpr>(expr.span);
}

HirExprPtr TypeChecker::check_list_literal(const ListLitExpr& list, const Type& expected) {
    const bool expected_known = expected.is_valid() && !expected.is_error();
    const bool expected_is_list = expected_known && expected.kind == TypeKind::List;
    const Type required = expected_is_list ? expected.element_type() : Type::error();
    const bool have_required = required.is_valid() && !required.is_error();

    if (list.elements.empty()) {
        if (expected_is_list) {
            return std::make_unique<HirListLit>(list.span, expected.non_nullable(),
                                                std::vector<HirExprPtr>{});
        }
        if (expected_known) {
            diagnostics_.error("T014", list.span,
                               "an empty list literal cannot have type " + expected.name() +
                                   "; expected a List<T> type or an element");
        } else {
            diagnostics_.error("T014", list.span,
                               "cannot infer the type of an empty list; add an element or a List<T> annotation");
        }
        return std::make_unique<HirListLit>(list.span, Type::error(), std::vector<HirExprPtr>{});
    }

    std::vector<HirExprPtr> elements;
    elements.reserve(list.elements.size());
    Type inferred = have_required ? required : Type::error();
    bool have_type = have_required;
    bool had_error = false;

    for (const ExprPtr& element : list.elements) {
        HirExprPtr checked = check_expr(*element, have_type ? inferred : Type::error());
        if (checked->type.is_error()) {
            had_error = true;
        } else if (checked->type.is_unit()) {
            diagnostics_.error("T011", element->span, "cannot store a Void value in a list");
            had_error = true;
        } else if (!have_type) {
            inferred = checked->type;
            have_type = true;
        } else if (!is_assignable(checked->type, inferred)) {
            diagnostics_.error("T001", element->span,
                               "list element type mismatch: expected " + inferred.name() +
                                   ", found " + checked->type.name());
            if (!have_required) {
                had_error = true;
            }
        }
        elements.push_back(std::move(checked));
    }

    Type result = Type::error();
    if (expected_is_list) {
        result = expected.non_nullable();
    } else if (!had_error && have_type) {
        result = Type::list_of(inferred);
    }
    return std::make_unique<HirListLit>(list.span, result, std::move(elements));
}

HirExprPtr TypeChecker::check_index(const IndexExpr& index) {
    HirExprPtr target = check_expr(*index.target);
    const Type target_type = target->type;
    const bool target_is_list = target_type.is_valid() && !target_type.is_error() &&
                                target_type.is_list();
    if (target_type.is_valid() && !target_type.is_error() &&
        target_type.is_nullable_reference()) {
        diagnostics_.error("T037", index.target->span,
                           "cannot index a nullable value of type " + target_type.name() +
                               "; check for null or use '!'");
    } else if (target_type.is_valid() && !target_type.is_error() && !target_is_list) {
        diagnostics_.error("T015", index.target->span,
                           "cannot index a value of type " + target_type.name() +
                               "; only List supports indexing");
    }
    HirExprPtr idx = check_expr(*index.index, Type::int_type());
    if (idx->type.is_valid() && !idx->type.is_error() && idx->type != Type::int_type()) {
        diagnostics_.error("T016", index.index->span,
                           "list index must be Int, found " + idx->type.name());
    }
    Type result = target_is_list ? target_type.element_type() : Type::error();
    return std::make_unique<HirIndex>(index.span, result, std::move(target), std::move(idx));
}

HirExprPtr TypeChecker::check_member(const MemberExpr& member) {
    // `EnumName.Value` is a static enum-constant reference, unless the name is
    // shadowed by a local/parameter/field.
    if (member.receiver->kind == ExprKind::Name) {
        const auto& receiver_name = static_cast<const NameExpr&>(*member.receiver);
        const std::optional<ResolvedField> shadow_field =
            current_class_ >= 0 ? lookup_field(current_class_, receiver_name.name) : std::nullopt;
        const bool shadowed =
            lookup_local(receiver_name.name) != nullptr ||
            (shadow_field.has_value() &&
             (!shadow_field->info->is_private || can_access_private(shadow_field->owner_class)));
        if (!shadowed) {
            if (const EnumInfo* enum_info = find_enum(receiver_name.name)) {
                const auto value_found = enum_info->value_index.find(member.name);
                if (value_found == enum_info->value_index.end()) {
                    diagnostics_.error("T023", member.name_span,
                                       "enum '" + enum_info->name + "' has no value '" + member.name + "'");
                    return std::make_unique<HirErrorExpr>(member.span);
                }
                const auto index_found = enum_index_.find(receiver_name.name);
                const int enum_index = index_found != enum_index_.end() ? index_found->second : -1;
                return std::make_unique<HirEnumValue>(
                    member.span, Type::enum_type(enum_info->name), enum_index, value_found->second,
                    enum_info->name, member.name);
            }
        }
    }

    HirExprPtr receiver = check_expr(*member.receiver);
    const Type receiver_type = receiver->type;
    if (!receiver_type.is_valid() || receiver_type.is_error()) {
        return std::make_unique<HirFieldGet>(member.span, Type::error(), std::move(receiver), -1,
                                             member.name);
    }
    if (receiver_type.is_nullable_reference()) {
        diagnostics_.error("T037", member.name_span,
                           "cannot access field '" + member.name + "' on nullable type " +
                               receiver_type.name() + "; check for null or use '!'");
        return std::make_unique<HirFieldGet>(member.span, Type::error(), std::move(receiver), -1,
                                             member.name);
    }
    if (!receiver_type.is_class()) {
        diagnostics_.error("T023", member.name_span,
                           "cannot access field '" + member.name + "' on type " +
                               receiver_type.name());
        return std::make_unique<HirFieldGet>(member.span, Type::error(), std::move(receiver), -1,
                                             member.name);
    }
    const ClassInfo* cls = find_class(receiver_type.class_name);
    if (cls == nullptr) {
        diagnostics_.error("T023", member.name_span,
                           "type '" + receiver_type.name() + "' has no field '" + member.name + "'");
        return std::make_unique<HirFieldGet>(member.span, Type::error(), std::move(receiver), -1,
                                             member.name);
    }
    const auto class_it = class_index_.find(receiver_type.class_name);
    const int class_index = class_it != class_index_.end() ? class_it->second : -1;
    const std::optional<ResolvedField> resolved = lookup_field(class_index, member.name);
    if (!resolved) {
        diagnostics_.error("T023", member.name_span,
                           "type '" + cls->name + "' has no field '" + member.name + "'");
        return std::make_unique<HirFieldGet>(member.span, Type::error(), std::move(receiver), -1,
                                             member.name);
    }
    const FieldInfo& field = *resolved->info;
    if (field.is_private && !can_access_private(resolved->owner_class)) {
        const ClassInfo& owner = classes_[static_cast<std::size_t>(resolved->owner_class)];
        diagnostics_.error("T034", member.name_span,
                           "field '" + field.name + "' of class '" + owner.name + "' is private");
        return std::make_unique<HirFieldGet>(member.span, Type::error(), std::move(receiver), -1,
                                             field.name);
    }
    return std::make_unique<HirFieldGet>(member.span, field.type, std::move(receiver),
                                         resolved->absolute_index, field.name);
}

HirExprPtr TypeChecker::check_method_call(const MethodCallExpr& call) {
    HirExprPtr receiver = check_expr(*call.receiver);
    const Type receiver_type = receiver->type;

    const auto check_plain_args = [&]() {
        std::vector<HirExprPtr> checked;
        checked.reserve(call.args.size());
        for (const ExprPtr& arg : call.args) {
            checked.push_back(check_expr(*arg));
        }
        return checked;
    };
    const auto make_error_call = [&](std::vector<HirExprPtr> args) {
        auto hir_call = std::make_unique<HirCall>(call.span, Type::error(), call.name);
        hir_call->is_builtin = false;
        hir_call->function_index = -1;
        hir_call->args.reserve(args.size() + 1);
        hir_call->args.push_back(std::move(receiver));
        for (HirExprPtr& arg : args) {
            hir_call->args.push_back(std::move(arg));
        }
        return hir_call;
    };

    if (!receiver_type.is_valid() || receiver_type.is_error()) {
        return make_error_call(check_plain_args());
    }
    if (receiver_type.is_nullable_reference()) {
        diagnostics_.error("T037", call.name_span,
                           "cannot call method '" + call.name + "' on nullable type " +
                               receiver_type.name() + "; check for null or use '!'");
        return make_error_call(check_plain_args());
    }
    if (receiver_type.is_interface()) {
        const InterfaceInfo* iface = find_interface(receiver_type.class_name);
        if (iface == nullptr) {
            return make_error_call(check_plain_args());
        }
        const auto found = iface->method_index.find(call.name);
        if (found == iface->method_index.end()) {
            diagnostics_.error("T024", call.name_span,
                               "type '" + iface->name + "' has no method '" + call.name + "'");
            return make_error_call(check_plain_args());
        }
        const MethodInfo& method = iface->methods[static_cast<std::size_t>(found->second)];
        std::vector<HirExprPtr> args;
        args.reserve(call.args.size() + 1);
        args.push_back(std::move(receiver));
        for (std::size_t i = 0; i < call.args.size(); ++i) {
            const Type expected =
                i < method.param_types.size() ? method.param_types[i] : Type::error();
            args.push_back(check_expr(*call.args[i], expected));
        }
        const std::string qualified = iface->name + "." + method.name;
        if (call.args.size() != method.param_types.size()) {
            diagnostics_.error("T004", call.span,
                               "method '" + qualified + "' expects " +
                                   plural_arguments(method.param_types.size()) + ", found " +
                                   std::to_string(call.args.size()));
        } else {
            for (std::size_t i = 0; i < call.args.size(); ++i) {
                const Type& expected = method.param_types[i];
                const Type& actual = args[i + 1]->type;
                if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                    !actual.is_error() && !is_assignable(actual, expected)) {
                    diagnostics_.error("T001", args[i + 1]->span,
                                       "argument " + std::to_string(i + 1) + " to '" + qualified +
                                           "' expects " + expected.name() + ", found " + actual.name());
                }
            }
        }
        auto hir_call = std::make_unique<HirCall>(call.span, method.return_type, call.name);
        hir_call->is_builtin = false;
        hir_call->virtual_dispatch = true;
        hir_call->function_index = -1;
        hir_call->args = std::move(args);
        return hir_call;
    }
    if (!receiver_type.is_class()) {
        diagnostics_.error("T024", call.name_span,
                           "cannot call method '" + call.name + "' on type " +
                               receiver_type.name());
        return make_error_call(check_plain_args());
    }
    const ClassInfo* cls = find_class(receiver_type.class_name);
    if (cls == nullptr) {
        diagnostics_.error("T024", call.name_span,
                           "type '" + receiver_type.name() + "' has no method '" + call.name + "'");
        return make_error_call(check_plain_args());
    }
    const auto class_it = class_index_.find(receiver_type.class_name);
    const int class_index = class_it != class_index_.end() ? class_it->second : -1;
    const std::optional<ResolvedMethod> resolved =
        lookup_effective_method(class_index, call.name);
    if (!resolved) {
        diagnostics_.error("T024", call.name_span,
                           "type '" + cls->name + "' has no method '" + call.name + "'");
        return make_error_call(check_plain_args());
    }
    const MethodInfo& method = *resolved->info;
    if (method.is_private && !can_access_private(resolved->owner_class)) {
        const ClassInfo& owner = classes_[static_cast<std::size_t>(resolved->owner_class)];
        diagnostics_.error("T034", call.name_span,
                           "method '" + owner.name + "." + method.name + "' is private");
        return make_error_call(check_plain_args());
    }

    std::vector<HirExprPtr> args;
    args.reserve(call.args.size() + 1);
    args.push_back(std::move(receiver));
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const Type expected = i < method.param_types.size() ? method.param_types[i] : Type::error();
        args.push_back(check_expr(*call.args[i], expected));
    }

    const std::string qualified = cls->name + "." + method.name;
    if (call.args.size() != method.param_types.size()) {
        diagnostics_.error("T004", call.span,
                           "method '" + qualified + "' expects " +
                               plural_arguments(method.param_types.size()) + ", found " +
                               std::to_string(call.args.size()));
    } else {
        for (std::size_t i = 0; i < call.args.size(); ++i) {
            const Type& expected = method.param_types[i];
            const Type& actual = args[i + 1]->type;
            if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                !actual.is_error() && !is_assignable(actual, expected)) {
                diagnostics_.error("T001", args[i + 1]->span,
                                   "argument " + std::to_string(i + 1) + " to '" + qualified +
                                       "' expects " + expected.name() + ", found " + actual.name());
            }
        }
    }

    // Public class and interface method calls dispatch virtually so that
    // overriding works through either static type. Private methods are only
    // callable inside their declaring class and bind directly.
    auto hir_call = std::make_unique<HirCall>(call.span, method.return_type, call.name);
    hir_call->is_builtin = false;
    hir_call->virtual_dispatch = !method.is_private;
    hir_call->function_index = method.is_private ? method.function_index : -1;
    hir_call->args = std::move(args);
    return hir_call;
}

HirExprPtr TypeChecker::check_match(const MatchExpr& match, const Type& expected) {
    HirExprPtr scrutinee = check_expr(*match.scrutinee);
    const Type scrutinee_type = scrutinee->type;
    bool matchable = false;
    const EnumInfo* enum_info = nullptr;
    if (scrutinee_type.is_valid() && !scrutinee_type.is_error()) {
        if (scrutinee_type == Type::int_type() || scrutinee_type == Type::bool_type() ||
            scrutinee_type == Type::string_type()) {
            matchable = true;
        } else if (scrutinee_type.is_enum()) {
            enum_info = find_enum(scrutinee_type.class_name);
            matchable = enum_info != nullptr;
        } else if (scrutinee_type.is_class() || scrutinee_type.is_interface() ||
                   scrutinee_type.is_result()) {
            matchable = true;
        } else {
            diagnostics_.error("T031", match.scrutinee->span,
                               "cannot match on a value of type " + scrutinee_type.name() +
                                   " (matchable: Int, Bool, String, enum, class, interface, Result)");
        }
    }

    std::set<std::int64_t> covered_ints;
    std::set<std::string> covered_strings;
    std::set<int> covered_enum;
    bool covered_true = false;
    bool covered_false = false;
    bool covered_ok = false;
    bool covered_err = false;
    bool wildcard_seen = false;
    bool coverage_complete = false;
    std::vector<Type> seen_type_patterns;

    const bool expected_known = expected.is_valid() && !expected.is_error();
    bool result_known = false;
    bool result_had_error = false;
    Type result_type = Type::error();

    std::vector<HirMatchArm> arms;
    arms.reserve(match.arms.size());

    for (const MatchArm& arm : match.arms) {
        push_scope();
        const Pattern& pattern = arm.pattern;
        const bool has_guard = arm.guard != nullptr;
        HirPattern hir_pattern;
        hir_pattern.span = pattern.span;
        bool unreachable = wildcard_seen || coverage_complete;

        switch (pattern.kind) {
            case PatternKind::Wildcard:
                hir_pattern.kind = HirPattern::Kind::Wildcard;
                if (wildcard_seen) {
                    unreachable = true;
                }
                if (matchable && scrutinee_type == Type::bool_type() && covered_true &&
                    covered_false) {
                    unreachable = true;
                }
                if (matchable && enum_info != nullptr && !enum_info->values.empty() &&
                    covered_enum.size() == enum_info->values.size()) {
                    unreachable = true;
                }
                if (!has_guard) {
                    wildcard_seen = true;
                    coverage_complete = true;
                }
                break;
            case PatternKind::Binding: {
                hir_pattern.kind = HirPattern::Kind::Binding;
                if (!pattern.binding_name.empty() && pattern.binding_name != "_") {
                    const Type binding_type =
                        matchable ? scrutinee_type : Type::error();
                    const int slot = declare_local(pattern.binding_name, binding_type, false,
                                                   pattern.span);
                    hir_pattern.binding_slot = slot;
                }
                if (!has_guard) {
                    wildcard_seen = true;
                    coverage_complete = true;
                }
                break;
            }
            case PatternKind::ResultOk:
            case PatternKind::ResultErr: {
                const bool is_ok = pattern.kind == PatternKind::ResultOk;
                hir_pattern.kind =
                    is_ok ? HirPattern::Kind::ResultOk : HirPattern::Kind::ResultErr;
                Type binding_type = Type::error();
                if (matchable) {
                    if (!scrutinee_type.is_result()) {
                        diagnostics_.error("T032", pattern.span,
                                           "match pattern '" + std::string(is_ok ? "Ok" : "Err") +
                                               "(...)' does not match scrutinee type " +
                                               scrutinee_type.name());
                    } else {
                        bool& covered = is_ok ? covered_ok : covered_err;
                        if (wildcard_seen || covered) {
                            unreachable = true;
                        }
                        if (!has_guard) {
                            covered = true;
                            if (covered_ok && covered_err) {
                                coverage_complete = true;
                            }
                        }
                        binding_type = is_ok ? scrutinee_type.result_value_type()
                                             : scrutinee_type.result_error_type();
                    }
                }
                if (!pattern.binding_name.empty() && pattern.binding_name != "_") {
                    hir_pattern.binding_slot =
                        declare_local(pattern.binding_name, binding_type, false, pattern.span);
                }
                break;
            }
            case PatternKind::IntLit:
                hir_pattern.kind = HirPattern::Kind::IntLit;
                hir_pattern.int_value = pattern.int_value;
                if (matchable && scrutinee_type != Type::int_type()) {
                    diagnostics_.error("T032", pattern.span,
                                       "match pattern of type Int does not match scrutinee type " +
                                           scrutinee_type.name());
                } else if (matchable) {
                    if (wildcard_seen || covered_ints.count(pattern.int_value) != 0) {
                        unreachable = true;
                    }
                    if (!has_guard) {
                        covered_ints.insert(pattern.int_value);
                    }
                }
                break;
            case PatternKind::BoolLit:
                hir_pattern.kind = HirPattern::Kind::BoolLit;
                hir_pattern.bool_value = pattern.bool_value;
                if (matchable && scrutinee_type != Type::bool_type()) {
                    diagnostics_.error("T032", pattern.span,
                                       "match pattern of type Bool does not match scrutinee type " +
                                           scrutinee_type.name());
                } else if (matchable) {
                    bool& covered = pattern.bool_value ? covered_true : covered_false;
                    if (wildcard_seen || covered) {
                        unreachable = true;
                    }
                    if (!has_guard) {
                        covered = true;
                    }
                }
                break;
            case PatternKind::StringLit:
                hir_pattern.kind = HirPattern::Kind::StringLit;
                hir_pattern.string_value = pattern.string_value;
                if (matchable && scrutinee_type != Type::string_type()) {
                    diagnostics_.error("T032", pattern.span,
                                       "match pattern of type String does not match scrutinee type " +
                                           scrutinee_type.name());
                } else if (matchable) {
                    if (wildcard_seen || covered_strings.count(pattern.string_value) != 0) {
                        unreachable = true;
                    }
                    if (!has_guard) {
                        covered_strings.insert(pattern.string_value);
                    }
                }
                break;
            case PatternKind::EnumValue: {
                hir_pattern.kind = HirPattern::Kind::EnumValue;
                const EnumInfo* pattern_enum = find_enum(pattern.enum_name);
                if (pattern_enum == nullptr) {
                    diagnostics_.error("T032", pattern.span,
                                       "unknown enum '" + pattern.enum_name + "' in match pattern");
                    break;
                }
                const auto value_found = pattern_enum->value_index.find(pattern.value_name);
                if (value_found == pattern_enum->value_index.end()) {
                    diagnostics_.error("T032", pattern.span,
                                       "enum '" + pattern_enum->name + "' has no value '" +
                                           pattern.value_name + "'");
                    break;
                }
                const auto enum_index_found = enum_index_.find(pattern.enum_name);
                hir_pattern.enum_index =
                    enum_index_found != enum_index_.end() ? enum_index_found->second : -1;
                hir_pattern.value_index = value_found->second;
                if (matchable) {
                    if (!scrutinee_type.is_enum() ||
                        scrutinee_type.class_name != pattern.enum_name) {
                        diagnostics_.error("T032", pattern.span,
                                           "match pattern '" + pattern.enum_name + "." +
                                               pattern.value_name + "' does not match scrutinee type " +
                                               scrutinee_type.name());
                    } else {
                        if (wildcard_seen || covered_enum.count(value_found->second) != 0) {
                            unreachable = true;
                        }
                        if (!has_guard) {
                            covered_enum.insert(value_found->second);
                        }
                    }
                }
                break;
            }
            case PatternKind::Type: {
                hir_pattern.kind = HirPattern::Kind::Type;
                const ClassInfo* target_class = find_class(pattern.type_name);
                const InterfaceInfo* target_iface = find_interface(pattern.type_name);
                Type pattern_type = Type::error();
                bool resolved = false;
                bool compatible = false;
                if (target_class != nullptr) {
                    pattern_type = class_type_of(*target_class);
                    const auto found = class_index_.find(pattern.type_name);
                    hir_pattern.target_index =
                        found != class_index_.end() ? found->second : -1;
                    hir_pattern.is_interface = false;
                    resolved = true;
                } else if (target_iface != nullptr) {
                    pattern_type = Type::interface_type(target_iface->name);
                    const auto found = interface_index_.find(pattern.type_name);
                    hir_pattern.target_index =
                        found != interface_index_.end() ? found->second : -1;
                    hir_pattern.is_interface = true;
                    resolved = true;
                } else if (is_builtin_type_name(pattern.type_name) ||
                           enum_index_.find(pattern.type_name) != enum_index_.end()) {
                    diagnostics_.error("T032", pattern.span,
                                       "match pattern type '" + pattern.type_name +
                                           "' must be a class or interface type");
                } else {
                    diagnostics_.error("T032", pattern.span,
                                       "unknown type '" + pattern.type_name + "' in match pattern");
                }
                if (resolved) {
                    if (matchable) {
                        if (!is_assignable(pattern_type, scrutinee_type)) {
                            diagnostics_.error("T032", pattern.span,
                                               "match pattern of type " + pattern_type.name() +
                                                   " does not match scrutinee type " +
                                                   scrutinee_type.name());
                        } else {
                            for (const Type& previous : seen_type_patterns) {
                                if (is_assignable(pattern_type, previous)) {
                                    unreachable = true;
                                    break;
                                }
                            }
                            if (!has_guard) {
                                seen_type_patterns.push_back(pattern_type);
                                if (scrutinee_type.is_class() || scrutinee_type.is_interface()) {
                                    if (sealed_type_covered(scrutinee_type, seen_type_patterns)) {
                                        coverage_complete = true;
                                    }
                                }
                            }
                            compatible = true;
                        }
                    }
                }
                if (!pattern.binding_name.empty() && pattern.binding_name != "_") {
                    const Type binding_type =
                        resolved && compatible ? pattern_type : (resolved ? pattern_type : Type::error());
                    const int slot = declare_local(pattern.binding_name, binding_type, false,
                                                   pattern.span);
                    hir_pattern.binding_slot = slot;
                }
                break;
            }
        }

        if (unreachable) {
            diagnostics_.error("T032", pattern.span, "unreachable match arm");
        }

        HirExprPtr guard_hir;
        if (arm.guard) {
            guard_hir = check_expr(*arm.guard, Type::bool_type());
            if (guard_hir->type.is_valid() && !guard_hir->type.is_error() &&
                guard_hir->type != Type::bool_type()) {
                diagnostics_.error("T007", arm.guard->span,
                                   "match guard must be Bool, found " + guard_hir->type.name());
            }
        }

        const Type arm_expected =
            result_known ? result_type : (expected_known ? expected : Type::error());
        HirExprPtr value = check_expr(*arm.value, arm_expected);
        if (value->type.is_error()) {
            result_had_error = true;
        } else if (value->type.is_never()) {
            // Never is assignable to whatever the other arms produce.
        } else if (!result_known) {
            if (expected_known) {
                result_type = expected;
                result_known = true;
                if (!is_assignable(value->type, expected)) {
                    diagnostics_.error("T001", arm.value->span,
                                       "match arm type mismatch: expected " + expected.name() +
                                           ", found " + value->type.name());
                }
            } else {
                result_type = value->type;
                result_known = true;
            }
        } else if (!is_assignable(value->type, result_type)) {
            diagnostics_.error("T001", arm.value->span,
                               "match arm type mismatch: expected " + result_type.name() +
                                   ", found " + value->type.name());
        }
        pop_scope();

        HirMatchArm hir_arm;
        hir_arm.pattern = std::move(hir_pattern);
        hir_arm.guard = std::move(guard_hir);
        hir_arm.value = std::move(value);
        hir_arm.span = arm.span;
        arms.push_back(std::move(hir_arm));
    }

    if (matchable) {
        if (scrutinee_type == Type::bool_type()) {
            if (!wildcard_seen && !(covered_true && covered_false)) {
                std::string missing;
                if (!covered_true && !covered_false) {
                    missing = "true, false";
                } else if (!covered_true) {
                    missing = "true";
                } else {
                    missing = "false";
                }
                diagnostics_.error("T033", match.span,
                                   "non-exhaustive match on Bool: missing " + missing);
            }
        } else if (enum_info != nullptr) {
            if (!wildcard_seen) {
                std::string missing;
                for (std::size_t i = 0; i < enum_info->values.size(); ++i) {
                    if (covered_enum.count(static_cast<int>(i)) == 0) {
                        if (!missing.empty()) {
                            missing += ", ";
                        }
                        missing += enum_info->values[i];
                    }
                }
                if (!missing.empty()) {
                    diagnostics_.error("T033", match.span,
                                       "non-exhaustive match on '" + enum_info->name + "': missing " +
                                           missing);
                }
            }
        } else if (scrutinee_type.is_result()) {
            if (!wildcard_seen && !(covered_ok && covered_err)) {
                std::string missing;
                if (!covered_ok && !covered_err) {
                    missing = "Ok, Err";
                } else if (!covered_ok) {
                    missing = "Ok";
                } else {
                    missing = "Err";
                }
                diagnostics_.error("T033", match.span,
                                   "non-exhaustive match on Result: missing " + missing);
            }
        } else if (scrutinee_type.is_class() || scrutinee_type.is_interface()) {
            if (!wildcard_seen && !coverage_complete) {
                if (is_sealed_type(scrutinee_type)) {
                    std::vector<std::string> missing_list;
                    collect_missing_subtypes(scrutinee_type, seen_type_patterns, missing_list);
                    if (!missing_list.empty()) {
                        std::string missing;
                        for (const std::string& name : missing_list) {
                            if (!missing.empty()) {
                                missing += ", ";
                            }
                            missing += name;
                        }
                        diagnostics_.error("T033", match.span,
                                           "non-exhaustive match on sealed type '" +
                                               scrutinee_type.name() + "': missing " + missing);
                    }
                } else {
                    diagnostics_.error("T033", match.span,
                                       "non-exhaustive match on " + scrutinee_type.name() +
                                           ": add a wildcard '_' arm");
                }
            }
        } else if (!wildcard_seen) {
            diagnostics_.error("T033", match.span,
                               "non-exhaustive match on " + scrutinee_type.name() +
                                   ": add a wildcard '_' arm");
        }
    }

    Type result_final = Type::error();
    if (result_had_error) {
        result_final = Type::error();
    } else if (result_known) {
        result_final = result_type;
    } else if (expected_known) {
        result_final = expected;
    } else {
        result_final = Type::never();
    }

    const int scrutinee_slot = allocate_hidden_local(scrutinee_type, match.span);
    auto hir_match = std::make_unique<HirMatch>(match.span, result_final, std::move(scrutinee),
                                                scrutinee_slot);
    hir_match->arms = std::move(arms);
    return hir_match;
}

HirExprPtr TypeChecker::check_unary(const UnaryExpr& unary) {
    HirExprPtr operand = check_expr(*unary.operand);
    Type result = Type::error();
    const Type& type = operand->type;
    if (type.is_valid() && !type.is_error()) {
        if (unary.op == UnaryOp::Neg) {
            if (type == Type::int_type()) {
                result = Type::int_type();
            } else {
                diagnostics_.error("T005", unary.span,
                                   "unary '-' expects Int, found " + type.name());
            }
        } else {
            if (type == Type::bool_type()) {
                result = Type::bool_type();
            } else {
                diagnostics_.error("T005", unary.span,
                                   "operator '!' expects Bool, found " + type.name());
            }
        }
    }
    return std::make_unique<HirUnary>(unary.span, result, unary.op, std::move(operand));
}

HirExprPtr TypeChecker::check_binary(const BinaryExpr& binary) {
    HirExprPtr lhs = check_expr(*binary.lhs);
    HirExprPtr rhs;
    if (binary.op == BinaryOp::And || binary.op == BinaryOp::Or) {
        // `x != null && ...` / `x == null || ...` narrow the right operand.
        const auto saved = narrowed_;
        apply_facts(null_facts(*binary.lhs, binary.op == BinaryOp::And));
        rhs = check_expr(*binary.rhs);
        narrowed_ = saved;
    } else {
        rhs = check_expr(*binary.rhs);
    }
    const Type left = lhs->type;
    const Type right = rhs->type;
    Type result = Type::error();

    if (left.is_valid() && right.is_valid() && !left.is_error() && !right.is_error()) {
        const std::string operands = left.name() + " and " + right.name();
        const bool ints = left == Type::int_type() && right == Type::int_type();
        const bool bools = left == Type::bool_type() && right == Type::bool_type();
        switch (binary.op) {
            case BinaryOp::Add:
                if (ints) {
                    result = Type::int_type();
                } else if (left == Type::string_type() && right == Type::string_type()) {
                    result = Type::string_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       "operator '+' expects two Ints or two Strings, found " + operands);
                }
                break;
            case BinaryOp::Sub:
            case BinaryOp::Mul:
            case BinaryOp::Div:
            case BinaryOp::Mod:
                if (ints) {
                    result = Type::int_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects Int operands, found " + operands);
                }
                break;
            case BinaryOp::Eq:
            case BinaryOp::NotEq: {
                const bool null_test =
                    (left.is_null() && (right.is_null() || right.is_nullable_reference())) ||
                    (right.is_null() && (left.is_null() || left.is_nullable_reference()));
                if (null_test) {
                    result = Type::bool_type();
                } else if (left == right && left.is_equality_comparable()) {
                    result = Type::bool_type();
                } else if (!left.is_null() && !right.is_null() &&
                           left.non_nullable() == right.non_nullable() &&
                           left.non_nullable().is_equality_comparable()) {
                    // Comparing a nullable value with a non-null value of the
                    // same base type (e.g. String? == String) is well-defined.
                    result = Type::bool_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects operands of the same type, found " + operands);
                }
                break;
            }
            case BinaryOp::Lt:
            case BinaryOp::LtEq:
            case BinaryOp::Gt:
            case BinaryOp::GtEq:
                if (ints) {
                    result = Type::bool_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects Int operands, found " + operands);
                }
                break;
            case BinaryOp::And:
            case BinaryOp::Or:
                if (bools) {
                    result = Type::bool_type();
                } else {
                    diagnostics_.error("T005", binary.span,
                                       std::string("operator '") + binary_op_symbol(binary.op) +
                                           "' expects Bool operands, found " + operands);
                }
                break;
        }
    }
    return std::make_unique<HirBinary>(binary.span, result, binary.op, std::move(lhs), std::move(rhs));
}

HirExprPtr TypeChecker::check_call(const CallExpr& call, const Type& result_expected) {
    if (const std::optional<BuiltinKind> builtin = builtin_kind(call.callee)) {
        return check_builtin_call(call, *builtin, result_expected);
    }

    auto args = std::vector<HirExprPtr>{};
    args.reserve(call.args.size());

    if (const LocalVar* local = lookup_local(call.callee)) {
        const Type effective = effective_local_type(*local);
        auto callee = std::make_unique<HirLocal>(call.callee_span, effective, local->slot,
                                                 local->name);
        return check_indirect_call(std::move(callee), call.callee_span, call.args, call.span);
    }

    // Inside an interface default method, unqualified calls dispatch to the
    // interface's own/inherited methods via `this`.
    if (current_interface_ >= 0) {
        const InterfaceInfo& iface =
            interfaces_[static_cast<std::size_t>(current_interface_)];
        const auto found = iface.method_index.find(call.callee);
        if (found != iface.method_index.end()) {
            const MethodInfo& method =
                iface.methods[static_cast<std::size_t>(found->second)];
            std::vector<HirExprPtr> method_args;
            method_args.reserve(call.args.size() + 1);
            method_args.push_back(std::make_unique<HirLocal>(
                call.callee_span, Type::interface_type(iface.name), current_this_slot_, "this"));
            for (std::size_t i = 0; i < call.args.size(); ++i) {
                const Type expected =
                    i < method.param_types.size() ? method.param_types[i] : Type::error();
                method_args.push_back(check_expr(*call.args[i], expected));
            }
            const std::string qualified = iface.name + "." + method.name;
            if (call.args.size() != method.param_types.size()) {
                diagnostics_.error("T004", call.span,
                                   "method '" + qualified + "' expects " +
                                       plural_arguments(method.param_types.size()) + ", found " +
                                       std::to_string(call.args.size()));
            } else {
                for (std::size_t i = 0; i < call.args.size(); ++i) {
                    const Type& expected = method.param_types[i];
                    const Type& actual = method_args[i + 1]->type;
                    if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                        !actual.is_error() && !is_assignable(actual, expected)) {
                        diagnostics_.error("T001", method_args[i + 1]->span,
                                           "argument " + std::to_string(i + 1) + " to '" +
                                               qualified + "' expects " + expected.name() +
                                               ", found " + actual.name());
                    }
                }
            }
            auto hir_call = std::make_unique<HirCall>(call.span, method.return_type, call.callee);
            hir_call->is_builtin = false;
            hir_call->virtual_dispatch = true;
            hir_call->function_index = -1;
            hir_call->args = std::move(method_args);
            return hir_call;
        }
    }

    // Inside a method, an unqualified call prefers a method of the current
    // class over a top-level function (the receiver is implicit `this`).
    if (current_class_ >= 0 && !current_is_initializer_) {
        const ClassInfo& cls = classes_[static_cast<std::size_t>(current_class_)];
        if (const std::optional<ResolvedMethod> resolved_method =
                lookup_effective_method(current_class_, call.callee)) {
            const MethodInfo& method = *resolved_method->info;
            if (method.is_private && !can_access_private(resolved_method->owner_class)) {
                const ClassInfo& owner =
                    classes_[static_cast<std::size_t>(resolved_method->owner_class)];
                diagnostics_.error("T034", call.callee_span,
                                   "method '" + owner.name + "." + method.name + "' is private");
                return std::make_unique<HirErrorExpr>(call.span);
            }
            std::vector<HirExprPtr> method_args;
            method_args.reserve(call.args.size() + 1);
            method_args.push_back(std::make_unique<HirLocal>(
                call.callee_span, class_type_of(cls), current_this_slot_, "this"));
            for (std::size_t i = 0; i < call.args.size(); ++i) {
                const Type expected =
                    i < method.param_types.size() ? method.param_types[i] : Type::error();
                method_args.push_back(check_expr(*call.args[i], expected));
            }
            const std::string qualified = cls.name + "." + method.name;
            if (call.args.size() != method.param_types.size()) {
                diagnostics_.error("T004", call.span,
                                   "method '" + qualified + "' expects " +
                                       plural_arguments(method.param_types.size()) + ", found " +
                                       std::to_string(call.args.size()));
            } else {
                for (std::size_t i = 0; i < call.args.size(); ++i) {
                    const Type& expected = method.param_types[i];
                    const Type& actual = method_args[i + 1]->type;
                    if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                        !actual.is_error() && !is_assignable(actual, expected)) {
                        diagnostics_.error("T001", method_args[i + 1]->span,
                                           "argument " + std::to_string(i + 1) + " to '" +
                                               qualified + "' expects " + expected.name() +
                                               ", found " + actual.name());
                    }
                }
            }
            auto hir_call = std::make_unique<HirCall>(call.span, method.return_type, call.callee);
            hir_call->is_builtin = false;
            hir_call->virtual_dispatch = !method.is_private;
            hir_call->function_index = method.is_private ? method.function_index : -1;
            hir_call->args = std::move(method_args);
            return hir_call;
        }
    }

    const auto found = function_index_.find(call.callee);
    if (found == function_index_.end()) {
        const auto class_it = class_index_.find(call.callee);
        if (class_it != class_index_.end()) {
            const ClassInfo& cls = classes_[static_cast<std::size_t>(class_it->second)];
            if (cls.is_sealed) {
                diagnostics_.error("T038", call.span,
                                   "sealed class '" + cls.name +
                                       "' cannot be instantiated directly; extend it or construct a "
                                       "permitted subclass");
                return std::make_unique<HirErrorExpr>(call.span);
            }
            auto constructor_args = std::vector<HirExprPtr>{};
            constructor_args.reserve(call.args.size());
            for (std::size_t i = 0; i < call.args.size(); ++i) {
                const Type expected =
                    i < cls.ctor_param_types.size() ? cls.ctor_param_types[i] : Type::error();
                constructor_args.push_back(check_expr(*call.args[i], expected));
            }
            if (constructor_args.size() != cls.ctor_param_types.size()) {
                diagnostics_.error("T004", call.span,
                                   "class '" + cls.name + "' constructor expects " +
                                       plural_arguments(cls.ctor_param_types.size()) + ", found " +
                                       std::to_string(constructor_args.size()));
            } else {
                for (std::size_t i = 0; i < constructor_args.size(); ++i) {
                    const Type& expected = cls.ctor_param_types[i];
                    const Type& actual = constructor_args[i]->type;
                    if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                        !actual.is_error() && !is_assignable(actual, expected)) {
                        diagnostics_.error("T001", constructor_args[i]->span,
                                           "constructor argument " + std::to_string(i + 1) +
                                               " of '" + cls.name + "' expects " + expected.name() +
                                               ", found " + actual.name());
                    }
                }
            }
            return std::make_unique<HirNewObject>(call.span, class_type_of(cls),
                                                  static_cast<int>(class_it->second),
                                                  std::move(constructor_args));
        }

        for (const ExprPtr& arg : call.args) {
            args.push_back(check_expr(*arg));
        }
        std::vector<std::string> candidates = function_names();
        candidates.push_back("print");
        candidates.push_back("println");
        candidates.push_back("toString");
        candidates.push_back("len");
        candidates.push_back("push");
        candidates.push_back("panic");
        candidates.push_back("assert");
        for (const std::string& class_name : class_names()) {
            candidates.push_back(class_name);
        }
        std::string message = "undefined function '" + call.callee + "'";
        const std::string candidate = suggest(call.callee, candidates);
        if (!candidate.empty()) {
            message += "; did you mean '" + candidate + "'?";
        }
        diagnostics_.error("T002", call.callee_span, std::move(message));
        auto hir_call = std::make_unique<HirCall>(call.span, Type::error(), call.callee);
        hir_call->args = std::move(args);
        return hir_call;
    }

    const FunctionInfo& info = functions_[static_cast<std::size_t>(found->second)];
    if (info.is_generic) {
        return check_generic_call(call, info);
    }
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const Type expected = i < info.param_types.size() ? info.param_types[i] : Type::error();
        args.push_back(check_expr(*call.args[i], expected));
    }

    if (args.size() != info.param_types.size()) {
        diagnostics_.error("T004", call.span,
                           "function '" + call.callee + "' expects " +
                               plural_arguments(info.param_types.size()) + ", found " +
                               std::to_string(args.size()));
    } else {
        for (std::size_t i = 0; i < args.size(); ++i) {
            const Type& expected = info.param_types[i];
            const Type& actual = args[i]->type;
            if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                !actual.is_error() && !is_assignable(actual, expected)) {
                diagnostics_.error("T001", args[i]->span,
                                   "argument " + std::to_string(i + 1) + " to '" + call.callee +
                                       "' expects " + expected.name() + ", found " +
                                       actual.name());
            }
        }
    }

    auto hir_call = std::make_unique<HirCall>(call.span, info.return_type, call.callee);
    hir_call->is_builtin = false;
    hir_call->function_index = info.index;
    hir_call->args = std::move(args);
    return hir_call;
}

HirExprPtr TypeChecker::check_indirect_call(HirExprPtr callee, Span callee_span,
                                            const std::vector<ExprPtr>& arg_exprs, Span span) {
    const Type callee_type = callee->type;
    if (!callee_type.is_valid() || callee_type.is_error()) {
        for (const ExprPtr& arg : arg_exprs) {
            (void)check_expr(*arg);
        }
        return std::make_unique<HirErrorExpr>(span);
    }
    if (callee_type.nullable && callee_type.kind == TypeKind::Function) {
        diagnostics_.error("T037", callee_span,
                           "cannot call a value of nullable type " + callee_type.name() +
                               "; narrow it or unwrap it with '!' first");
        for (const ExprPtr& arg : arg_exprs) {
            (void)check_expr(*arg);
        }
        return std::make_unique<HirErrorExpr>(span);
    }
    if (!callee_type.is_function()) {
        diagnostics_.error("T042", callee_span,
                           "cannot call a value of type " + callee_type.name() +
                               "; only Func values are callable");
        for (const ExprPtr& arg : arg_exprs) {
            (void)check_expr(*arg);
        }
        return std::make_unique<HirErrorExpr>(span);
    }
    const std::vector<Type> params = callee_type.function_param_types();
    const Type return_type = callee_type.function_return_type();
    std::vector<HirExprPtr> args;
    args.reserve(arg_exprs.size());
    for (std::size_t i = 0; i < arg_exprs.size(); ++i) {
        const Type expected = i < params.size() ? params[i] : Type::error();
        args.push_back(check_expr(*arg_exprs[i], expected));
    }
    if (args.size() != params.size()) {
        diagnostics_.error("T004", span,
                           "function value expects " + plural_arguments(params.size()) +
                               ", found " + std::to_string(args.size()));
    } else {
        for (std::size_t i = 0; i < args.size(); ++i) {
            const Type& expected = params[i];
            const Type& actual = args[i]->type;
            if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
                !actual.is_error() && !is_assignable(actual, expected)) {
                diagnostics_.error("T001", args[i]->span,
                                   "argument " + std::to_string(i + 1) +
                                       " to function value expects " + expected.name() +
                                       ", found " + actual.name());
            }
        }
    }
    return std::make_unique<HirCallValue>(span, return_type, std::move(callee),
                                          std::move(args));
}

HirExprPtr TypeChecker::check_call_value(const CallValueExpr& call) {
    HirExprPtr callee = check_expr(*call.target);
    return check_indirect_call(std::move(callee), call.target->span, call.args, call.span);
}

HirExprPtr TypeChecker::check_lambda(const LambdaExpr& lambda, const Type& expected) {
    const bool expected_known = expected.is_valid() && !expected.is_error();
    if (!expected_known || expected.kind != TypeKind::Function) {
        if (expected_known) {
            diagnostics_.error("T042", lambda.span,
                               "lambda cannot be used where " + expected.name() +
                                   " is expected; add a Func<..., R> context");
        } else {
            diagnostics_.error("T042", lambda.span,
                               "cannot infer the type of a lambda; add a Func<..., R> annotation");
        }
        return std::make_unique<HirErrorExpr>(lambda.span);
    }
    if (current_is_initializer_ && current_class_ >= 0) {
        diagnostics_.error("T042", lambda.span,
                           "lambdas are not allowed in field initializers");
        return std::make_unique<HirErrorExpr>(lambda.span);
    }

    const Type function_type = expected.non_nullable();
    const std::vector<Type> expected_params = function_type.function_param_types();
    const Type return_type = function_type.function_return_type();

    std::vector<Type> declared_param_types;
    declared_param_types.reserve(lambda.params.size());
    bool signature_ok = true;
    if (lambda.params.size() != expected_params.size()) {
        diagnostics_.error("T042", lambda.span,
                           "lambda has " + std::to_string(lambda.params.size()) +
                               (lambda.params.size() == 1 ? " parameter" : " parameters") +
                               " but the expected " + function_type.name() + " has " +
                               std::to_string(expected_params.size()));
        signature_ok = false;
    }
    for (std::size_t i = 0; i < lambda.params.size(); ++i) {
        std::optional<Type> declared = resolve_type(lambda.params[i].type, false);
        if (!declared) {
            declared_param_types.push_back(Type::error());
            signature_ok = false;
            continue;
        }
        if (i < expected_params.size() &&
            !is_assignable(expected_params[i], *declared)) {
            diagnostics_.error("T042", lambda.params[i].span,
                               "lambda parameter '" + lambda.params[i].name + "' of type " +
                                   declared->name() +
                                   " cannot accept expected parameter type " +
                                   expected_params[i].name());
            signature_ok = false;
        }
        declared_param_types.push_back(*declared);
    }
    (void)signature_ok;

    // Snapshot every visible named local in deterministic (alphabetical) order.
    struct CaptureEntry {
        std::string name;
        Type type;
        int outer_slot = -1;
    };
    std::map<std::string, LocalVar> visible;
    for (const auto& scope : scopes_) {
        for (const auto& entry : scope) {
            visible[entry.first] = entry.second;
        }
    }
    std::vector<CaptureEntry> captures;
    captures.reserve(visible.size() + 1);
    for (const auto& entry : visible) {
        captures.push_back(CaptureEntry{entry.first, effective_local_type(entry.second),
                                        entry.second.slot});
    }
    const bool has_this = current_class_ >= 0 || current_interface_ >= 0;
    Type this_type = Type::error();
    const int outer_this_slot = current_this_slot_;
    if (current_class_ >= 0) {
        this_type = class_type_of(classes_[static_cast<std::size_t>(current_class_)]);
    } else if (current_interface_ >= 0) {
        this_type =
            Type::interface_type(interfaces_[static_cast<std::size_t>(current_interface_)].name);
    }

    auto saved_scopes = std::move(scopes_);
    scopes_.clear();
    auto saved_locals = std::move(locals_);
    locals_.clear();
    auto saved_narrowed = std::move(narrowed_);
    narrowed_.clear();
    const int saved_next_slot = next_slot_;
    const int saved_loop_depth = loop_depth_;
    const Type saved_return_type = current_return_type_;
    const int saved_this_slot = current_this_slot_;
    next_slot_ = 0;
    loop_depth_ = 0;
    current_return_type_ = return_type;

    HirFunction function;
    function.name = "<lambda#" + std::to_string(++next_lambda_id_) + ">";
    function.name_span = lambda.span;
    function.span = lambda.span;
    function.return_type = return_type;

    push_scope(); // capture parameters
    std::vector<int> capture_slots;
    capture_slots.reserve(captures.size() + (has_this ? 1 : 0));
    for (const CaptureEntry& capture : captures) {
        (void)declare_local(capture.name, capture.type, false, lambda.span);
        function.params.push_back(HirParam{capture.name, capture.type, lambda.span});
        capture_slots.push_back(capture.outer_slot);
    }
    if (has_this) {
        const int this_slot = next_slot_++;
        locals_.push_back(LocalInfo{"this", this_type, false, lambda.span});
        function.params.push_back(HirParam{"this", this_type, lambda.span});
        capture_slots.push_back(outer_this_slot);
        current_this_slot_ = this_slot;
    } else {
        current_this_slot_ = 0;
    }
    function.capture_count = static_cast<int>(capture_slots.size());

    push_scope(); // declared lambda parameters
    for (std::size_t i = 0; i < lambda.params.size(); ++i) {
        const Type param_type =
            i < declared_param_types.size() ? declared_param_types[i] : Type::error();
        (void)declare_local(lambda.params[i].name, param_type, false,
                            lambda.params[i].name_span);
        function.params.push_back(
            HirParam{lambda.params[i].name, param_type, lambda.params[i].span});
    }

    bool always_returns = false;
    if (lambda.body) {
        always_returns = check_statements(lambda.body->statements, function.body);
    }
    if (return_type.is_valid() && !return_type.is_error() && !return_type.is_unit() &&
        !always_returns) {
        diagnostics_.error("T008", lambda.span,
                           "lambda must return a value of type " + return_type.name() +
                               " on all paths");
    }
    pop_scope();
    pop_scope();
    function.local_count = next_slot_;
    function.locals = std::move(locals_);

    scopes_ = std::move(saved_scopes);
    locals_ = std::move(saved_locals);
    narrowed_ = std::move(saved_narrowed);
    next_slot_ = saved_next_slot;
    loop_depth_ = saved_loop_depth;
    current_return_type_ = saved_return_type;
    current_this_slot_ = saved_this_slot;

    const int function_index =
        static_cast<int>(functions_.size() + lambda_functions_.size());
    lambda_functions_.push_back(std::move(function));
    return std::make_unique<HirLambda>(lambda.span, function_type, function_index,
                                       std::move(capture_slots));
}

bool TypeChecker::infer_type_from_ref(const TypeRef& ref, const Type& actual,
                                       const std::unordered_set<std::string>& type_params,
                                       std::unordered_map<std::string, Type>& bindings,
                                       std::string& error) {
    if (type_params.find(ref.name) != type_params.end()) {
        if (!ref.args.empty()) {
            error = "type parameter '" + ref.name + "' does not take type arguments";
            return false;
        }
        Type candidate = actual;
        if (ref.nullable) {
            if (!actual.nullable) {
                error = "expected a nullable argument for type parameter '" + ref.name + "?'";
                return false;
            }
            candidate = actual.non_nullable();
        }
        const auto existing = bindings.find(ref.name);
        if (existing != bindings.end()) {
            if (!(existing->second == candidate)) {
                error = "conflicting type argument inference for '" + ref.name + "': " +
                        existing->second.name() + " vs " + candidate.name();
                return false;
            }
            return true;
        }
        bindings.emplace(ref.name, candidate);
        return true;
    }
    if (ref.name == "List") {
        if (actual.kind != TypeKind::List || actual.nullable != ref.nullable ||
            ref.args.size() != 1) {
            error = "argument type " + actual.name() + " does not match parameter type List";
            return false;
        }
        return infer_type_from_ref(ref.args[0], actual.element_type(), type_params,
                                   bindings, error);
    }
    if (ref.name == "Result") {
        if (actual.kind != TypeKind::Result || actual.nullable != ref.nullable ||
            ref.args.size() != 2) {
            error = "argument type " + actual.name() + " does not match parameter type Result";
            return false;
        }
        return infer_type_from_ref(ref.args[0], actual.result_value_type(), type_params,
                                   bindings, error) &&
               infer_type_from_ref(ref.args[1], actual.result_error_type(), type_params,
                                   bindings, error);
    }
    if (ref.name == "Func") {
        if (actual.kind != TypeKind::Function || actual.nullable != ref.nullable ||
            ref.args.empty()) {
            error = "argument type " + actual.name() + " does not match parameter type Func";
            return false;
        }
        const std::vector<Type> actual_params = actual.function_param_types();
        if (actual_params.size() + 1 != ref.args.size()) {
            error = "argument type " + actual.name() + " does not match parameter type Func";
            return false;
        }
        for (std::size_t i = 0; i < actual_params.size(); ++i) {
            if (!infer_type_from_ref(ref.args[i], actual_params[i], type_params, bindings,
                                     error)) {
                return false;
            }
        }
        return infer_type_from_ref(ref.args.back(), actual.function_return_type(),
                                   type_params, bindings, error);
    }
    // Concrete type (possibly containing no type parameters): validate its
    // assignability after the signature has been substituted.
    return true;
}

std::size_t TypeChecker::instantiate_generic(const FunctionInfo& info,
                                             const std::vector<Type>& type_args,
                                             const std::string& qualified_name) {
    const std::string name = generic_specialization_name(qualified_name, type_args);
    const auto cached = generic_instance_cache_.find(name);
    if (cached != generic_instance_cache_.end()) {
        return cached->second;
    }
    if (generic_instances_.size() >= 1024) {
        diagnostics_.error("T043", info.name_span,
                           "too many generic function instantiations (limit 1024) while "
                           "instantiating '" + name + "'");
        return 0;
    }
    const std::size_t slot = generic_instances_.size();
    generic_instances_.push_back(
        GenericInstance{info.index, type_args, name, nullptr});
    generic_instance_cache_.emplace(name, slot);
    return slot;
}

void TypeChecker::process_generic_instances() {
    while (next_generic_instance_to_check_ < generic_instances_.size()) {
        const std::size_t slot = next_generic_instance_to_check_++;
        const int generic_index = generic_instances_[slot].generic_index;
        const std::vector<Type> type_args = generic_instances_[slot].type_args;
        const std::string name = generic_instances_[slot].name;
        const FunctionInfo& generic_info =
            functions_[static_cast<std::size_t>(generic_index)];
        const FunctionDecl& decl = *generic_info.decl;

        auto saved_substitutions = std::move(type_substitutions_);
        type_substitutions_.clear();
        for (std::size_t i = 0;
             i < generic_info.type_params.size() && i < type_args.size(); ++i) {
            type_substitutions_.emplace(generic_info.type_params[i], type_args[i]);
        }

        FunctionInfo instance_info = generic_info;
        instance_info.is_generic = false;
        instance_info.type_params.clear();
        instance_info.name = name;
        instance_info.index = -1;
        if (decl.return_type) {
            std::optional<Type> return_type = resolve_type(*decl.return_type, true);
            instance_info.return_type = return_type.value_or(Type::error());
        } else {
            instance_info.return_type = Type::unit();
        }
        instance_info.param_types.clear();
        for (const Param& param : decl.params) {
            std::optional<Type> param_type = resolve_type(param.type, false);
            instance_info.param_types.push_back(param_type.value_or(Type::error()));
        }

        HirFunction function = check_function_decl(decl, instance_info);
        function.name = name;
        type_substitutions_ = std::move(saved_substitutions);
        generic_instances_[slot].function =
            std::make_unique<HirFunction>(std::move(function));
    }
}

HirExprPtr TypeChecker::check_generic_call(const CallExpr& call, const FunctionInfo& info) {
    const FunctionDecl& decl = *info.decl;
    std::vector<HirExprPtr> args;
    args.reserve(call.args.size());
    std::vector<bool> deferred_lambda(call.args.size(), false);
    bool argument_error = false;
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const ExprPtr& arg = call.args[i];
        if (arg->kind == ExprKind::Lambda ||
            (arg->kind == ExprKind::ListLit &&
             static_cast<const ListLitExpr&>(*arg).elements.empty())) {
            deferred_lambda[i] = true;
            args.push_back(nullptr);
            continue;
        }
        HirExprPtr checked = check_expr(*arg);
        if (checked->type.is_error() || !checked->type.is_valid()) {
            argument_error = true;
        }
        args.push_back(std::move(checked));
    }
    if (args.size() != decl.params.size()) {
        diagnostics_.error("T004", call.span,
                           "generic function '" + call.callee + "' expects " +
                               plural_arguments(decl.params.size()) + ", found " +
                               std::to_string(args.size()));
        auto hir_call = std::make_unique<HirCall>(call.span, Type::error(), call.callee);
        hir_call->args = std::move(args);
        return hir_call;
    }

    const std::unordered_set<std::string> type_params(info.type_params.begin(),
                                                      info.type_params.end());
    std::unordered_map<std::string, Type> bindings;
    bool inference_ok = !argument_error;
    if (!argument_error) {
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (deferred_lambda[i] || !args[i]) {
                continue;
            }
            std::string error;
            if (!infer_type_from_ref(decl.params[i].type, args[i]->type, type_params,
                                     bindings, error)) {
                diagnostics_.error("T043", args[i]->span,
                                   "generic function '" + call.callee + "': " + error);
                inference_ok = false;
            }
        }
    }
    if (inference_ok) {
        for (const std::string& type_param : info.type_params) {
            if (bindings.find(type_param) == bindings.end()) {
                diagnostics_.error(
                    "T043", call.span,
                    "cannot infer type parameter '" + type_param + "' for generic function '" +
                        call.callee + "'; use it in a parameter type");
                inference_ok = false;
            }
        }
    }
    if (!inference_ok) {
        auto hir_call = std::make_unique<HirCall>(call.span, Type::error(), call.callee);
        hir_call->args = std::move(args);
        return hir_call;
    }

    std::vector<Type> type_args;
    type_args.reserve(info.type_params.size());
    for (const std::string& type_param : info.type_params) {
        type_args.push_back(bindings[type_param]);
    }
    const std::string display_name = generic_specialization_name(call.callee, type_args);

    auto saved_substitutions = std::move(type_substitutions_);
    type_substitutions_.clear();
    for (std::size_t i = 0; i < info.type_params.size(); ++i) {
        type_substitutions_.emplace(info.type_params[i], type_args[i]);
    }
    std::vector<Type> param_types;
    param_types.reserve(decl.params.size());
    for (const Param& param : decl.params) {
        std::optional<Type> param_type = resolve_type(param.type, false);
        param_types.push_back(param_type.value_or(Type::error()));
    }
    Type return_type = Type::unit();
    if (decl.return_type) {
        std::optional<Type> resolved_return = resolve_type(*decl.return_type, true);
        return_type = resolved_return.value_or(Type::error());
    }
    type_substitutions_ = std::move(saved_substitutions);

    for (std::size_t i = 0; i < args.size(); ++i) {
        if (deferred_lambda[i]) {
            args[i] = check_expr(*call.args[i], param_types[i]);
        }
    }

    for (std::size_t i = 0; i < args.size(); ++i) {
        if (!args[i]) {
            continue;
        }
        const Type& expected = param_types[i];
        const Type& actual = args[i]->type;
        if (expected.is_valid() && !expected.is_error() && actual.is_valid() &&
            !actual.is_error() && !is_assignable(actual, expected)) {
            diagnostics_.error("T001", args[i]->span,
                               "argument " + std::to_string(i + 1) + " to '" + display_name +
                                   "' expects " + expected.name() + ", found " + actual.name());
        }
    }

    const std::size_t slot = instantiate_generic(info, type_args, call.callee);
    auto hir_call = std::make_unique<HirCall>(call.span, return_type, display_name);
    hir_call->is_builtin = false;
    hir_call->virtual_dispatch = false;
    hir_call->function_index = -1;
    hir_call->args = std::move(args);
    pending_generic_calls_.push_back(PendingGenericCall{hir_call.get(), slot});
    return hir_call;
}

HirExprPtr TypeChecker::check_result_construct(const CallExpr& call, bool is_ok,
                                               const Type& expected) {
    const char* name = is_ok ? "Ok" : "Err";
    if (call.args.size() != 1) {
        diagnostics_.error("T004", call.span,
                           std::string(name) + " expects 1 argument, found " +
                               std::to_string(call.args.size()));
        for (const ExprPtr& arg : call.args) {
            (void)check_expr(*arg);
        }
        return std::make_unique<HirErrorExpr>(call.span);
    }
    const bool expected_known = expected.is_valid() && !expected.is_error();
    if (!expected_known || expected.kind != TypeKind::Result) {
        if (expected_known) {
            diagnostics_.error("T041", call.span,
                               std::string("'") + name +
                                   "(...)' requires a Result<T, E> context, found " +
                                   expected.name());
        } else {
            diagnostics_.error("T041", call.span,
                               "cannot infer the Result type of '" + std::string(name) +
                                   "(...)'; add a Result<T, E> annotation");
        }
        (void)check_expr(*call.args[0]);
        return std::make_unique<HirErrorExpr>(call.span);
    }

    const Type result_type = expected.non_nullable();
    const Type payload_expected = is_ok ? result_type.result_value_type()
                                        : result_type.result_error_type();
    HirExprPtr payload = check_expr(*call.args[0], payload_expected);
    if (payload->type.is_valid() && !payload->type.is_error()) {
        if (payload->type.is_unit()) {
            diagnostics_.error("T011", call.args[0]->span,
                               "cannot store a Void value in a Result");
        } else if (!is_assignable(payload->type, payload_expected)) {
            diagnostics_.error("T001", call.args[0]->span,
                               std::string(name) + " payload type mismatch: expected " +
                                   payload_expected.name() + ", found " + payload->type.name());
        }
    }
    return std::make_unique<HirResultConstruct>(call.span, result_type, is_ok,
                                                std::move(payload));
}

HirExprPtr TypeChecker::check_try(const TryExpr& expr) {
    const Type return_type = current_return_type_;
    const bool return_is_result = return_type.is_valid() && !return_type.is_error() &&
                                  return_type.kind == TypeKind::Result &&
                                  !return_type.nullable;
    HirExprPtr operand = check_expr(*expr.operand,
                                    return_is_result ? return_type : Type::error());
    if (!operand->type.is_valid() || operand->type.is_error()) {
        return std::make_unique<HirErrorExpr>(expr.span);
    }
    if (operand->type.kind != TypeKind::Result || operand->type.nullable) {
        diagnostics_.error("T041", expr.span,
                           "error propagation '?' requires a non-nullable Result<T, E>, found " +
                               operand->type.name());
        return std::make_unique<HirErrorExpr>(expr.span);
    }
    if (!return_is_result) {
        diagnostics_.error("T041", expr.span,
                           "error propagation '?' can only be used in a function returning "
                           "Result<T, E>; current return type is " +
                               (return_type.is_valid() && !return_type.is_error()
                                    ? return_type.name()
                                    : std::string("unknown")));
        return std::make_unique<HirErrorExpr>(expr.span);
    }
    if (!is_assignable(operand->type.result_error_type(),
                       return_type.result_error_type())) {
        diagnostics_.error("T041", expr.span,
                           "error propagation '?' error type mismatch: expression has " +
                               operand->type.result_error_type().name() +
                               ", but the function returns " + return_type.name());
        return std::make_unique<HirErrorExpr>(expr.span);
    }
    return std::make_unique<HirTry>(expr.span, operand->type.result_value_type(),
                                    std::move(operand));
}

HirExprPtr TypeChecker::check_builtin_call(const CallExpr& call, BuiltinKind builtin,
                                          const Type& expected) {
    auto hir_call = std::make_unique<HirCall>(call.span, Type::unit(), call.callee);
    hir_call->is_builtin = true;
    hir_call->builtin = builtin;

    switch (builtin) {
        case BuiltinKind::Ok:
            return check_result_construct(call, true, expected);
        case BuiltinKind::Err:
            return check_result_construct(call, false, expected);
        case BuiltinKind::Print:
        case BuiltinKind::Println:
        case BuiltinKind::ToString: {
            for (const ExprPtr& arg : call.args) {
                hir_call->args.push_back(check_expr(*arg));
            }
            const std::size_t argc = hir_call->args.size();
            const bool is_print = builtin == BuiltinKind::Print;
            const bool is_to_string = builtin == BuiltinKind::ToString;
            const bool arity_ok =
                is_to_string ? argc == 1 : (is_print ? argc == 1 : (argc == 0 || argc == 1));
            if (!arity_ok) {
                const char* expectation = (is_to_string || is_print)
                                              ? " expects 1 argument, found "
                                              : " expects 0 or 1 arguments, found ";
                diagnostics_.error("T004", call.span,
                                   call.callee + expectation + std::to_string(argc));
            } else if (argc == 1) {
                const Type& type = hir_call->args[0]->type;
                if (type.is_valid() && !type.is_error() && !type.is_printable()) {
                    diagnostics_.error("T001", hir_call->args[0]->span,
                                       call.callee + " expects " + printable_types() + ", found " +
                                           type.name());
                }
            }
            if (is_to_string) {
                hir_call->type = Type::string_type();
            }
            return hir_call;
        }
        case BuiltinKind::Len: {
            for (const ExprPtr& arg : call.args) {
                hir_call->args.push_back(check_expr(*arg));
            }
            hir_call->type = Type::int_type();
            const std::size_t argc = hir_call->args.size();
            if (argc != 1) {
                diagnostics_.error("T004", call.span,
                                   "len expects 1 argument, found " + std::to_string(argc));
            } else {
                const Type& type = hir_call->args[0]->type;
                if (type.is_valid() && !type.is_error() && !type.is_list() &&
                    type != Type::string_type()) {
                    diagnostics_.error("T001", hir_call->args[0]->span,
                                       "len expects a List or String, found " + type.name());
                }
            }
            return hir_call;
        }
        case BuiltinKind::Panic: {
            for (const ExprPtr& arg : call.args) {
                hir_call->args.push_back(check_expr(*arg));
            }
            const std::size_t argc = hir_call->args.size();
            if (argc != 1) {
                diagnostics_.error("T004", call.span,
                                   "panic expects 1 argument, found " + std::to_string(argc));
            } else {
                const Type& type = hir_call->args[0]->type;
                if (type.is_valid() && !type.is_error() && type != Type::string_type()) {
                    diagnostics_.error("T001", hir_call->args[0]->span,
                                       "panic expects a String message, found " + type.name());
                }
            }
            hir_call->type = Type::never();
            return hir_call;
        }
        case BuiltinKind::Assert: {
            for (const ExprPtr& arg : call.args) {
                hir_call->args.push_back(check_expr(*arg));
            }
            const std::size_t argc = hir_call->args.size();
            if (argc != 1) {
                diagnostics_.error("T004", call.span,
                                   "assert expects 1 argument, found " + std::to_string(argc));
            } else {
                const Type& type = hir_call->args[0]->type;
                if (type.is_valid() && !type.is_error() && type != Type::bool_type()) {
                    diagnostics_.error("T001", hir_call->args[0]->span,
                                       "assert expects Bool, found " + type.name());
                }
            }
            return hir_call;
        }
        case BuiltinKind::Push: {
            // Evaluate the first argument to learn the list's element type,
            // then check the pushed value against it (allowing `push(xs, [])`).
            Type expected_value = Type::error();
            for (std::size_t i = 0; i < call.args.size(); ++i) {
                if (i == 1) {
                    const Type& first = hir_call->args[0]->type;
                    if (first.is_valid() && !first.is_error() && first.is_list()) {
                        expected_value = first.element_type();
                    }
                }
                hir_call->args.push_back(check_expr(*call.args[i], i == 1 ? expected_value : Type::error()));
            }
            const std::size_t argc = hir_call->args.size();
            if (argc != 2) {
                diagnostics_.error("T004", call.span,
                                   "push expects 2 arguments, found " + std::to_string(argc));
            }
            const bool list_ok =
                !hir_call->args.empty() && hir_call->args[0]->type.is_valid() &&
                !hir_call->args[0]->type.is_error() && hir_call->args[0]->type.is_list();
            if (!hir_call->args.empty() && hir_call->args[0]->type.is_valid() &&
                !hir_call->args[0]->type.is_error() && !hir_call->args[0]->type.is_list()) {
                diagnostics_.error("T001", hir_call->args[0]->span,
                                   "push expects a List as its first argument, found " +
                                       hir_call->args[0]->type.name());
            }
            if (argc >= 2 && list_ok) {
                const Type& list_type = hir_call->args[0]->type;
                const Type& value_type = hir_call->args[1]->type;
                const Type element = list_type.element_type();
                if (value_type.is_valid() && !value_type.is_error()) {
                    if (value_type.is_unit()) {
                        diagnostics_.error("T011", hir_call->args[1]->span,
                                           "cannot push a Void value to a list");
                    } else if (!is_assignable(value_type, element)) {
                        diagnostics_.error("T001", hir_call->args[1]->span,
                                           "cannot push " + value_type.name() + " to " +
                                               list_type.name());
                    }
                }
            }
            return hir_call;
        }
    }
    return hir_call;
}

} // namespace vela
