#pragma once

#include "common/diagnostic.hpp"
#include "common/source.hpp"
#include "front/ast.hpp"
#include "ir/hir.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vela {

// Resolves names, checks types, and lowers the AST into typed HIR. On any
// error it records diagnostics and returns std::nullopt.
class TypeChecker {
public:
    TypeChecker(const SourceManager& sources, DiagnosticBag& diagnostics);

    std::optional<HirProgram> check(const Program& program, bool require_main = true,
                                    const std::string& main_name = "main");

private:
    enum class FunctionKind { TopLevel, Method, Initializer, InterfaceDefault };

    struct FunctionInfo {
        std::string name;
        int index = -1;
        Type return_type = Type::unit();
        std::vector<Type> param_types; // user parameters (methods exclude `this`)
        Span name_span;
        Span span;
        FunctionKind kind = FunctionKind::TopLevel;
        bool is_generic = false;
        std::vector<std::string> type_params;
        int class_index = -1;
        int interface_index = -1;
        const FunctionDecl* decl = nullptr;
        const InterfaceMethodDecl* interface_decl = nullptr;
    };

    struct LocalVar {
        int slot = -1;
        Type type = Type::error();
        bool is_mutable = false;
        std::string name;
        Span span;
    };

    struct FieldInfo {
        std::string name;
        Type type = Type::error();
        bool is_mutable = false;
        Span span;
        bool is_primary = false;
        const Expr* init_expr = nullptr; // body fields only
        bool is_private = false;
    };

    struct MethodInfo {
        std::string name;
        int function_index = -1;
        Type return_type = Type::unit();
        std::vector<Type> param_types;
        Span name_span;
        Span span;
        bool is_private = false;
        bool has_default = false;
        int declaring_interface = -1;
    };

    struct DefaultMethodBinding {
        const MethodInfo* info = nullptr;
        int function_index = -1;
        int declaring_interface = -1;
        Type return_type = Type::error();
        std::vector<Type> param_types;
    };

    struct ClassInfo {
        std::string name;
        Span name_span;
        Span span;
        const ClassDecl* decl = nullptr;
        const RecordDecl* record_decl = nullptr;
        bool is_record = false;
        bool is_sealed = false;
        std::vector<InterfaceRef> permits;
        std::vector<int> permitted_class_indices;
        std::vector<int> permitted_interface_indices;
        bool has_parent = false;
        std::string parent_name;
        Span parent_span;
        int parent_index = -1;
        int base_offset = 0; // number of fields inherited from ancestors
        std::vector<FieldInfo> fields; // own fields (base_offset + index = slot)
        std::unordered_map<std::string, int> field_index;
        std::vector<Type> ctor_param_types;
        int ctor_arity = 0;
        int primary_field_count = 0;
        std::vector<MethodInfo> methods; // own methods
        std::unordered_map<std::string, int> method_index;
        std::vector<std::string> implements;
        int ctor_function_index = -1;
        std::unordered_map<std::string, DefaultMethodBinding> effective_defaults;
        std::unordered_set<std::string> default_conflicts;

        int field_count() const { return base_offset + static_cast<int>(fields.size()); }
    };

    struct ResolvedField {
        const FieldInfo* info = nullptr;
        int absolute_index = -1;
        int owner_class = -1;
    };

    struct ResolvedMethod {
        const MethodInfo* info = nullptr;
        int owner_class = -1;
    };

    struct InterfaceInfo {
        std::string name;
        Span name_span;
        Span span;
        bool is_sealed = false;
        std::vector<InterfaceRef> parents;
        std::vector<InterfaceRef> permits;
        std::vector<int> permitted_class_indices;
        std::vector<int> permitted_interface_indices;
        std::vector<int> parent_indices;
        std::vector<MethodInfo> methods; // own methods plus flattened inherited methods
        std::unordered_map<std::string, int> method_index;
    };

    struct EnumInfo {
        std::string name;
        Span name_span;
        Span span;
        std::vector<std::string> values;
        std::unordered_map<std::string, int> value_index;
    };

    void register_enum_shell(const EnumDecl& decl);
    void register_enum_values(const EnumDecl& decl, int enum_index);
    void register_interface_shell(const InterfaceDecl& decl);
    void register_interface_members(const InterfaceDecl& decl, int interface_index);
    void register_class_shell(const ClassDecl& decl);
    void register_record_shell(const RecordDecl& decl);
    void register_function(const FunctionDecl& decl);
    void register_class_members(const ClassDecl& decl, int class_index);
    void register_record_members(const RecordDecl& decl, int class_index);
    void finalize_interfaces();
    void finalize_class_hierarchy();
    void finalize_sealed_types();
    void check_program_main(bool require_main);
    HirFunction check_function(const FunctionDecl& decl, int function_index);
    HirFunction check_function_decl(const FunctionDecl& decl, const FunctionInfo& info);
    HirFunction check_test_function(const TestDecl& test);
    HirFunction check_method_function(const FunctionInfo& info);
    HirFunction check_interface_default_function(const FunctionInfo& info);
    HirFunction check_constructor_function(const FunctionInfo& info);
    HirFunction check_record_constructor_function(const FunctionInfo& info);
    void reset_function_state();
    const ClassInfo* find_class(const std::string& name) const;
    const InterfaceInfo* find_interface(const std::string& name) const;
    const EnumInfo* find_enum(const std::string& name) const;
    const ClassInfo* class_at(int class_index) const;
    Type class_type_of(const ClassInfo& cls) const {
        return Type::class_type(cls.name, cls.is_record);
    }
    std::optional<ResolvedField> lookup_field(int class_index, const std::string& name) const;
    std::optional<ResolvedMethod> lookup_method(int class_index, const std::string& name) const;
    // Class-chain method lookup, falling back to an unambiguous inherited
    // interface default method.
    std::optional<ResolvedMethod> lookup_effective_method(int class_index,
                                                          const std::string& name) const;
    // Like lookup_method, but skips private methods (they are not inherited and
    // cannot satisfy interfaces).
    std::optional<ResolvedMethod> lookup_inheritable_method(int class_index,
                                                            const std::string& name) const;
    bool can_access_private(int owner_class) const {
        return current_class_ >= 0 && current_class_ == owner_class;
    }

    struct NarrowFact {
        int slot = -1;
        Type type;
    };
    Type effective_local_type(const LocalVar& var) const;
    std::vector<NarrowFact> null_facts(const Expr& expr, bool truthy) const;
    void apply_facts(const std::vector<NarrowFact>& facts);
    bool class_derives_from(const std::string& derived, const std::string& base) const;
    bool interface_extends(const std::string& derived, const std::string& base) const;
    bool class_implements_interface(const std::string& class_name,
                                    const std::string& interface_name) const;
    bool is_assignable(const Type& from, const Type& to) const;
    bool is_sealed_type(const Type& type) const;
    std::optional<Type> lookup_named_type_quiet(const TypeRef& ref) const;
    bool types_may_overlap(const Type& a, const Type& b) const;
    bool pattern_type_covers(const Type& candidate, const std::vector<Type>& patterns) const;
    bool sealed_type_covered(const Type& type, const std::vector<Type>& patterns,
                             int depth = 0) const;
    void collect_missing_subtypes(const Type& type, const std::vector<Type>& patterns,
                                  std::vector<std::string>& missing, int depth = 0) const;

    std::optional<Type> resolve_type(const TypeRef& ref, bool allow_void);
    int declare_local(const std::string& name, Type type, bool is_mutable, Span span);
    int allocate_hidden_local(Type type, Span span);
    const LocalVar* lookup_local(const std::string& name) const;
    void push_scope();
    void pop_scope();

    bool check_statements(const std::vector<StmtPtr>& statements, std::vector<HirStmtPtr>& out);
    bool check_block_into(const BlockStmt& block, std::vector<HirStmtPtr>& out);
    bool check_stmt(const Stmt& stmt, std::vector<HirStmtPtr>& out);
    HirExprPtr check_expr(const Expr& expr, const Type& expected = Type::error());

    HirExprPtr check_call(const CallExpr& call, const Type& expected);
    HirExprPtr check_builtin_call(const CallExpr& call, BuiltinKind builtin,
                                  const Type& expected);
    HirExprPtr check_result_construct(const CallExpr& call, bool is_ok, const Type& expected);
    HirExprPtr check_generic_call(const CallExpr& call, const FunctionInfo& info);
    bool infer_type_from_ref(const TypeRef& ref, const Type& actual,
                             const std::unordered_set<std::string>& type_params,
                             std::unordered_map<std::string, Type>& bindings,
                             std::string& error);
    std::size_t instantiate_generic(const FunctionInfo& info,
                                    const std::vector<Type>& type_args,
                                    const std::string& qualified_name);
    void process_generic_instances();
    HirExprPtr check_try(const TryExpr& expr);
    HirExprPtr check_lambda(const LambdaExpr& lambda, const Type& expected);
    HirExprPtr check_call_value(const CallValueExpr& call);
    HirExprPtr check_indirect_call(HirExprPtr callee, Span callee_span,
                                   const std::vector<ExprPtr>& arg_exprs, Span span);
    HirExprPtr check_binary(const BinaryExpr& binary);
    HirExprPtr check_unary(const UnaryExpr& unary);
    HirExprPtr check_list_literal(const ListLitExpr& list, const Type& expected);
    HirExprPtr check_index(const IndexExpr& index);
    HirExprPtr check_member(const MemberExpr& member);
    HirExprPtr check_method_call(const MethodCallExpr& call);
    HirExprPtr check_match(const MatchExpr& match, const Type& expected);

    std::vector<std::string> visible_local_names() const;
    std::vector<std::string> function_names() const;
    std::vector<std::string> class_names() const;
    std::vector<std::string> interface_names() const;
    std::vector<std::string> enum_names() const;

    const SourceManager& sources_;
    DiagnosticBag& diagnostics_;

    std::vector<FunctionInfo> functions_;
    std::unordered_map<std::string, int> function_index_;
    std::vector<ClassInfo> classes_;
    std::unordered_map<std::string, int> class_index_;
    std::vector<InterfaceInfo> interfaces_;
    std::unordered_map<std::string, int> interface_index_;
    std::vector<EnumInfo> enums_;
    std::unordered_map<std::string, int> enum_index_;
    std::vector<int> record_class_indices_; // program.records[i] -> class/record index
    int main_index_ = -1;
    std::string main_name_ = "main";

    std::vector<std::unordered_map<std::string, LocalVar>> scopes_;
    std::vector<LocalInfo> locals_;
    std::unordered_map<int, Type> narrowed_; // local slot -> narrowed non-null type
    int next_slot_ = 0;
    int loop_depth_ = 0;
    Type current_return_type_ = Type::unit();
    int current_this_slot_ = 0;
    std::vector<HirFunction> lambda_functions_;
    int next_lambda_id_ = 0;
    struct PendingGenericCall {
        HirCall* call = nullptr;
        std::size_t instance_slot = 0;
    };
    struct GenericInstance {
        int generic_index = -1;
        std::vector<Type> type_args;
        std::string name;
        std::unique_ptr<HirFunction> function;
    };
    std::vector<GenericInstance> generic_instances_;
    std::vector<PendingGenericCall> pending_generic_calls_;
    std::unordered_map<std::string, std::size_t> generic_instance_cache_;
    std::size_t next_generic_instance_to_check_ = 0;
    std::unordered_map<std::string, Type> type_substitutions_;
    int current_class_ = -1;
    int current_interface_ = -1;
    bool current_is_initializer_ = false;
    bool checking_parent_args_ = false;
    int allowed_fields_ = 0;
};

} // namespace vela
