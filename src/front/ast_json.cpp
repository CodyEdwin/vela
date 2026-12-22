#include "front/ast_json.hpp"

#include "common/diagnostic_renderer.hpp"
#include "ir/operators.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vela {

namespace {

const char* unary_op_name(UnaryOp op) {
    switch (op) {
        case UnaryOp::Neg:
            return "Neg";
        case UnaryOp::Not:
            return "Not";
    }
    return "?";
}

const char* binary_op_name(BinaryOp op) {
    switch (op) {
        case BinaryOp::Add:
            return "Add";
        case BinaryOp::Sub:
            return "Sub";
        case BinaryOp::Mul:
            return "Mul";
        case BinaryOp::Div:
            return "Div";
        case BinaryOp::Mod:
            return "Mod";
        case BinaryOp::Eq:
            return "Eq";
        case BinaryOp::NotEq:
            return "NotEq";
        case BinaryOp::Lt:
            return "Lt";
        case BinaryOp::LtEq:
            return "LtEq";
        case BinaryOp::Gt:
            return "Gt";
        case BinaryOp::GtEq:
            return "GtEq";
        case BinaryOp::And:
            return "And";
        case BinaryOp::Or:
            return "Or";
    }
    return "?";
}

std::string join_segments(const std::vector<std::string>& segments, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count && i < segments.size(); ++i) {
        if (i != 0) {
            out += ".";
        }
        out += segments[i];
    }
    return out;
}

class AstJsonWriter {
public:
    explicit AstJsonWriter(const SourceManager& sources) : sources_(sources) {}

    std::string take() { return std::move(out_); }

    void emit_program(const Program& program) {
        begin_object();
        bool first = true;
        field(0, first, "kind", [&](int) { string_value("Program"); });
        field(0, first, "package", [&](int depth) {
            if (program.package) {
                emit_package(*program.package, depth);
            } else {
                null_value();
            }
        });
        field(0, first, "imports", [&](int depth) {
            emit_array(depth, program.imports,
                       [&](const ImportDecl& item, int d) { emit_import(item, d); });
        });
        field(0, first, "functions", [&](int depth) {
            emit_array(depth, program.functions,
                       [&](const FunctionDecl& item, int d) { emit_function(item, d); });
        });
        field(0, first, "classes", [&](int depth) {
            emit_array(depth, program.classes,
                       [&](const ClassDecl& item, int d) { emit_class(item, d); });
        });
        field(0, first, "interfaces", [&](int depth) {
            emit_array(depth, program.interfaces,
                       [&](const InterfaceDecl& item, int d) { emit_interface(item, d); });
        });
        field(0, first, "enums", [&](int depth) {
            emit_array(depth, program.enums,
                       [&](const EnumDecl& item, int d) { emit_enum(item, d); });
        });
        field(0, first, "records", [&](int depth) {
            emit_array(depth, program.records,
                       [&](const RecordDecl& item, int d) { emit_record(item, d); });
        });
        field(0, first, "tests", [&](int depth) {
            emit_array(depth, program.tests,
                       [&](const TestDecl& item, int d) { emit_test(item, d); });
        });
        end_object(0, first);
    }

private:
    void indent(int depth) { out_.append(static_cast<std::size_t>(depth) * 2, ' '); }

    void begin_object() { out_ += "{"; }
    void end_object(int depth, bool first) {
        if (!first) {
            out_ += "\n";
            indent(depth);
        }
        out_ += "}";
    }

    template <typename Fn>
    void field(int depth, bool& first, std::string_view name, Fn&& emit_value) {
        if (!first) {
            out_ += ",\n";
        } else {
            out_ += "\n";
        }
        first = false;
        indent(depth + 1);
        out_ += '"';
        out_ += json_escape(name);
        out_ += "\": ";
        emit_value(depth + 1);
    }

    template <typename Range, typename Fn>
    void emit_array(int depth, const Range& range, Fn&& emit_item) {
        if (range.empty()) {
            out_ += "[]";
            return;
        }
        out_ += "[\n";
        bool first = true;
        for (const auto& item : range) {
            if (!first) {
                out_ += ",\n";
            }
            first = false;
            indent(depth + 1);
            emit_item(item, depth + 1);
        }
        out_ += "\n";
        indent(depth);
        out_ += "]";
    }

    void string_value(std::string_view value) {
        out_ += '"';
        out_ += json_escape(value);
        out_ += '"';
    }
    void int_value(std::int64_t value) { out_ += std::to_string(value); }
    void bool_value(bool value) { out_ += value ? "true" : "false"; }
    void null_value() { out_ += "null"; }

    template <typename Fn>
    void nullable_value(bool present, Fn&& emit_present) {
        if (!present) {
            null_value();
        } else {
            emit_present();
        }
    }

    void emit_position(std::uint32_t offset, std::uint32_t line, std::uint32_t column,
                       int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "offset",
              [&](int) { int_value(static_cast<std::int64_t>(offset)); });
        field(depth, first, "line",
              [&](int) { int_value(static_cast<std::int64_t>(line)); });
        field(depth, first, "column",
              [&](int) { int_value(static_cast<std::int64_t>(column)); });
        end_object(depth, first);
    }

    void emit_span(const Span& span, int depth) {
        if (!span.valid || !sources_.has(span.file)) {
            null_value();
            return;
        }
        const SourceFile& file = sources_.get(span.file);
        const LineCol start = file.line_col(span.begin);
        const LineCol end = file.line_col(span.end);
        begin_object();
        bool first = true;
        field(depth, first, "file", [&](int) { string_value(file.name); });
        field(depth, first, "start", [&](int d) {
            emit_position(span.begin, start.line, start.column, d);
        });
        field(depth, first, "end", [&](int d) {
            emit_position(span.end, end.line, end.column, d);
        });
        end_object(depth, first);
    }

    void emit_type_ref(const TypeRef& type, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("TypeRef"); });
        field(depth, first, "name", [&](int) { string_value(type.name); });
        field(depth, first, "args", [&](int d) {
            emit_array(d, type.args,
                       [&](const TypeRef& item, int dd) { emit_type_ref(item, dd); });
        });
        field(depth, first, "nullable", [&](int) { bool_value(type.nullable); });
        field(depth, first, "span", [&](int d) { emit_span(type.span, d); });
        end_object(depth, first);
    }

    void emit_package(const PackageDecl& pkg, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("PackageDecl"); });
        field(depth, first, "name", [&](int) { string_value(pkg.name); });
        field(depth, first, "parts", [&](int d) {
            emit_string_array(d, pkg.parts);
        });
        field(depth, first, "span", [&](int d) { emit_span(pkg.span, d); });
        end_object(depth, first);
    }

    void emit_string_array(int depth, const std::vector<std::string>& values) {
        if (values.empty()) {
            out_ += "[]";
            return;
        }
        out_ += "[\n";
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (i != 0) {
                out_ += ",\n";
            }
            indent(depth + 1);
            string_value(values[i]);
        }
        out_ += "\n";
        indent(depth);
        out_ += "]";
    }

    void emit_import(const ImportDecl& import, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("ImportDecl"); });
        field(depth, first, "name", [&](int) {
            string_value(join_segments(import.segments, import.segments.size()));
        });
        field(depth, first, "segments", [&](int d) {
            emit_string_array(d, import.segments);
        });
        field(depth, first, "wildcard", [&](int) { bool_value(import.wildcard); });
        field(depth, first, "span", [&](int d) { emit_span(import.span, d); });
        end_object(depth, first);
    }

    void emit_param(const Param& param, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("Param"); });
        field(depth, first, "name", [&](int) { string_value(param.name); });
        field(depth, first, "type", [&](int d) { emit_type_ref(param.type, d); });
        field(depth, first, "span", [&](int d) { emit_span(param.span, d); });
        end_object(depth, first);
    }

    void emit_function(const FunctionDecl& fn, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("FunctionDecl"); });
        field(depth, first, "name", [&](int) { string_value(fn.name); });
        field(depth, first, "public", [&](int) { bool_value(fn.is_public); });
        field(depth, first, "private", [&](int) { bool_value(fn.is_private); });
        field(depth, first, "typeParams", [&](int d) {
            emit_string_array(d, fn.type_params);
        });
        field(depth, first, "params", [&](int d) {
            emit_array(d, fn.params,
                       [&](const Param& item, int dd) { emit_param(item, dd); });
        });
        field(depth, first, "returnType", [&](int d) {
            nullable_value(fn.return_type.has_value(), [&]() {
                emit_type_ref(*fn.return_type, d);
            });
        });
        field(depth, first, "body", [&](int d) {
            nullable_value(fn.body != nullptr, [&]() { emit_block(*fn.body, d); });
        });
        field(depth, first, "span", [&](int d) { emit_span(fn.span, d); });
        end_object(depth, first);
    }

    void emit_interface_ref(const InterfaceRef& ref, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("InterfaceRef"); });
        field(depth, first, "name", [&](int) { string_value(ref.name); });
        field(depth, first, "span", [&](int d) { emit_span(ref.span, d); });
        end_object(depth, first);
    }

    void emit_ctor_param(const ClassCtorParam& param, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("ClassCtorParam"); });
        field(depth, first, "final", [&](int) { bool_value(param.is_final); });
        field(depth, first, "private", [&](int) { bool_value(param.is_private); });
        field(depth, first, "name", [&](int) { string_value(param.name); });
        field(depth, first, "type", [&](int d) { emit_type_ref(param.type, d); });
        field(depth, first, "span", [&](int d) { emit_span(param.span, d); });
        end_object(depth, first);
    }

    void emit_class_field(const ClassFieldDecl& field_decl, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("ClassFieldDecl"); });
        field(depth, first, "final", [&](int) { bool_value(field_decl.is_final); });
        field(depth, first, "private", [&](int) { bool_value(field_decl.is_private); });
        field(depth, first, "name", [&](int) { string_value(field_decl.name); });
        field(depth, first, "type", [&](int d) { emit_type_ref(field_decl.type, d); });
        field(depth, first, "init", [&](int d) { emit_expr(*field_decl.init, d); });
        field(depth, first, "span", [&](int d) { emit_span(field_decl.span, d); });
        end_object(depth, first);
    }

    void emit_class(const ClassDecl& cls, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("ClassDecl"); });
        field(depth, first, "name", [&](int) { string_value(cls.name); });
        field(depth, first, "public", [&](int) { bool_value(cls.is_public); });
        field(depth, first, "sealed", [&](int) { bool_value(cls.is_sealed); });
        field(depth, first, "permits", [&](int d) {
            emit_array(d, cls.permits, [&](const InterfaceRef& item, int dd) {
                emit_interface_ref(item, dd);
            });
        });
        field(depth, first, "ctorParams", [&](int d) {
            emit_array(d, cls.ctor_params, [&](const ClassCtorParam& item, int dd) {
                emit_ctor_param(item, dd);
            });
        });
        field(depth, first, "parent", [&](int d) {
            if (!cls.has_parent) {
                null_value();
                return;
            }
            begin_object();
            bool pfirst = true;
            field(d, pfirst, "kind", [&](int) { string_value("ParentRef"); });
            field(d, pfirst, "name", [&](int) { string_value(cls.parent_name); });
            field(d, pfirst, "args", [&](int dd) {
                emit_expr_array(dd, cls.parent_args);
            });
            field(d, pfirst, "span", [&](int dd) { emit_span(cls.parent_span, dd); });
            end_object(d, pfirst);
        });
        field(depth, first, "interfaces", [&](int d) {
            emit_array(d, cls.interfaces, [&](const InterfaceRef& item, int dd) {
                emit_interface_ref(item, dd);
            });
        });
        field(depth, first, "fields", [&](int d) {
            emit_array(d, cls.fields, [&](const ClassFieldDecl& item, int dd) {
                emit_class_field(item, dd);
            });
        });
        field(depth, first, "methods", [&](int d) {
            emit_array(d, cls.methods,
                       [&](const FunctionDecl& item, int dd) { emit_function(item, dd); });
        });
        field(depth, first, "span", [&](int d) { emit_span(cls.span, d); });
        end_object(depth, first);
    }

    void emit_interface_method(const InterfaceMethodDecl& method, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("InterfaceMethodDecl"); });
        field(depth, first, "name", [&](int) { string_value(method.name); });
        field(depth, first, "private", [&](int) { bool_value(method.is_private); });
        field(depth, first, "params", [&](int d) {
            emit_array(d, method.params,
                       [&](const Param& item, int dd) { emit_param(item, dd); });
        });
        field(depth, first, "returnType", [&](int d) {
            nullable_value(method.return_type.has_value(), [&]() {
                emit_type_ref(*method.return_type, d);
            });
        });
        field(depth, first, "body", [&](int d) {
            nullable_value(method.body != nullptr, [&]() { emit_block(*method.body, d); });
        });
        field(depth, first, "span", [&](int d) { emit_span(method.span, d); });
        end_object(depth, first);
    }

    void emit_interface(const InterfaceDecl& iface, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("InterfaceDecl"); });
        field(depth, first, "name", [&](int) { string_value(iface.name); });
        field(depth, first, "public", [&](int) { bool_value(iface.is_public); });
        field(depth, first, "sealed", [&](int) { bool_value(iface.is_sealed); });
        field(depth, first, "parents", [&](int d) {
            emit_array(d, iface.parents, [&](const InterfaceRef& item, int dd) {
                emit_interface_ref(item, dd);
            });
        });
        field(depth, first, "permits", [&](int d) {
            emit_array(d, iface.permits, [&](const InterfaceRef& item, int dd) {
                emit_interface_ref(item, dd);
            });
        });
        field(depth, first, "methods", [&](int d) {
            emit_array(d, iface.methods, [&](const InterfaceMethodDecl& item, int dd) {
                emit_interface_method(item, dd);
            });
        });
        field(depth, first, "span", [&](int d) { emit_span(iface.span, d); });
        end_object(depth, first);
    }

    void emit_enum_value(const EnumValueDecl& value, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("EnumValueDecl"); });
        field(depth, first, "name", [&](int) { string_value(value.name); });
        field(depth, first, "span", [&](int d) { emit_span(value.span, d); });
        end_object(depth, first);
    }

    void emit_enum(const EnumDecl& enum_decl, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("EnumDecl"); });
        field(depth, first, "name", [&](int) { string_value(enum_decl.name); });
        field(depth, first, "public", [&](int) { bool_value(enum_decl.is_public); });
        field(depth, first, "values", [&](int d) {
            emit_array(d, enum_decl.values, [&](const EnumValueDecl& item, int dd) {
                emit_enum_value(item, dd);
            });
        });
        field(depth, first, "span", [&](int d) { emit_span(enum_decl.span, d); });
        end_object(depth, first);
    }

    void emit_record_component(const RecordComponent& component, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("RecordComponent"); });
        field(depth, first, "name", [&](int) { string_value(component.name); });
        field(depth, first, "type", [&](int d) { emit_type_ref(component.type, d); });
        field(depth, first, "span", [&](int d) { emit_span(component.span, d); });
        end_object(depth, first);
    }

    void emit_record(const RecordDecl& record, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("RecordDecl"); });
        field(depth, first, "name", [&](int) { string_value(record.name); });
        field(depth, first, "public", [&](int) { bool_value(record.is_public); });
        field(depth, first, "components", [&](int d) {
            emit_array(d, record.components, [&](const RecordComponent& item, int dd) {
                emit_record_component(item, dd);
            });
        });
        field(depth, first, "span", [&](int d) { emit_span(record.span, d); });
        end_object(depth, first);
    }

    void emit_test(const TestDecl& test, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("TestDecl"); });
        field(depth, first, "name", [&](int) { string_value(test.name); });
        field(depth, first, "body", [&](int d) {
            nullable_value(test.body != nullptr, [&]() { emit_block(*test.body, d); });
        });
        field(depth, first, "span", [&](int d) { emit_span(test.span, d); });
        end_object(depth, first);
    }

    void emit_expr_array(int depth, const std::vector<ExprPtr>& items) {
        emit_array(depth, items, [&](const ExprPtr& item, int d) {
            if (item) {
                emit_expr(*item, d);
            } else {
                null_value();
            }
        });
    }

    void emit_else_branch(int depth, const Stmt* branch) {
        if (branch == nullptr) {
            null_value();
            return;
        }
        emit_stmt(*branch, depth);
    }

    void emit_block(const BlockStmt& block, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("BlockStmt"); });
        field(depth, first, "statements", [&](int d) {
            emit_array(d, block.statements, [&](const StmtPtr& item, int dd) {
                if (item) {
                    emit_stmt(*item, dd);
                } else {
                    null_value();
                }
            });
        });
        field(depth, first, "span", [&](int d) { emit_span(block.span, d); });
        end_object(depth, first);
    }

    void emit_stmt(const Stmt& stmt, int depth) {
        switch (stmt.kind) {
            case StmtKind::Block: {
                emit_block(static_cast<const BlockStmt&>(stmt), depth);
                break;
            }
            case StmtKind::VarDecl: {
                const auto& decl = static_cast<const VarDeclStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("VarDeclStmt"); });
                field(depth, first, "final", [&](int) { bool_value(decl.is_final); });
                field(depth, first, "name", [&](int) { string_value(decl.name); });
                field(depth, first, "type", [&](int d) {
                    nullable_value(decl.type.has_value(),
                                   [&]() { emit_type_ref(*decl.type, d); });
                });
                field(depth, first, "init", [&](int d) {
                    nullable_value(decl.init != nullptr, [&]() { emit_expr(*decl.init, d); });
                });
                field(depth, first, "span", [&](int d) { emit_span(decl.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::Assign: {
                const auto& assign = static_cast<const AssignStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("AssignStmt"); });
                field(depth, first, "name", [&](int) { string_value(assign.name); });
                field(depth, first, "value", [&](int d) { emit_expr(*assign.value, d); });
                field(depth, first, "span", [&](int d) { emit_span(assign.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::IndexAssign: {
                const auto& assign = static_cast<const IndexAssignStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("IndexAssignStmt"); });
                field(depth, first, "target", [&](int d) { emit_expr(*assign.target, d); });
                field(depth, first, "index", [&](int d) { emit_expr(*assign.index, d); });
                field(depth, first, "value", [&](int d) { emit_expr(*assign.value, d); });
                field(depth, first, "span", [&](int d) { emit_span(assign.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::MemberAssign: {
                const auto& assign = static_cast<const MemberAssignStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("MemberAssignStmt"); });
                field(depth, first, "receiver", [&](int d) { emit_expr(*assign.receiver, d); });
                field(depth, first, "member", [&](int) { string_value(assign.member); });
                field(depth, first, "value", [&](int d) { emit_expr(*assign.value, d); });
                field(depth, first, "span", [&](int d) { emit_span(assign.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::If: {
                const auto& branch = static_cast<const IfStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("IfStmt"); });
                field(depth, first, "cond", [&](int d) { emit_expr(*branch.cond, d); });
                field(depth, first, "thenBlock", [&](int d) {
                    nullable_value(branch.then_block != nullptr,
                                   [&]() { emit_block(*branch.then_block, d); });
                });
                field(depth, first, "elseBranch", [&](int d) {
                    emit_else_branch(d, branch.else_branch.get());
                });
                field(depth, first, "span", [&](int d) { emit_span(branch.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::While: {
                const auto& loop = static_cast<const WhileStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("WhileStmt"); });
                field(depth, first, "cond", [&](int d) { emit_expr(*loop.cond, d); });
                field(depth, first, "body", [&](int d) {
                    nullable_value(loop.body != nullptr, [&]() { emit_block(*loop.body, d); });
                });
                field(depth, first, "span", [&](int d) { emit_span(loop.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::For: {
                const auto& loop = static_cast<const ForStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("ForStmt"); });
                field(depth, first, "varType", [&](int d) { emit_type_ref(loop.var_type, d); });
                field(depth, first, "name", [&](int) { string_value(loop.name); });
                field(depth, first, "isRange", [&](int) { bool_value(loop.is_range); });
                field(depth, first, "iterable", [&](int d) {
                    nullable_value(loop.iterable != nullptr && !loop.is_range,
                                   [&]() { emit_expr(*loop.iterable, d); });
                });
                field(depth, first, "rangeStart", [&](int d) {
                    nullable_value(loop.range_start != nullptr && loop.is_range,
                                   [&]() { emit_expr(*loop.range_start, d); });
                });
                field(depth, first, "rangeEnd", [&](int d) {
                    nullable_value(loop.range_end != nullptr && loop.is_range,
                                   [&]() { emit_expr(*loop.range_end, d); });
                });
                field(depth, first, "body", [&](int d) {
                    nullable_value(loop.body != nullptr, [&]() { emit_block(*loop.body, d); });
                });
                field(depth, first, "span", [&](int d) { emit_span(loop.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::Break: {
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("BreakStmt"); });
                field(depth, first, "span", [&](int d) { emit_span(stmt.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::Continue: {
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("ContinueStmt"); });
                field(depth, first, "span", [&](int d) { emit_span(stmt.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::Return: {
                const auto& ret = static_cast<const ReturnStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("ReturnStmt"); });
                field(depth, first, "value", [&](int d) {
                    nullable_value(ret.value != nullptr, [&]() { emit_expr(*ret.value, d); });
                });
                field(depth, first, "span", [&](int d) { emit_span(ret.span, d); });
                end_object(depth, first);
                break;
            }
            case StmtKind::Expr: {
                const auto& expr_stmt = static_cast<const ExprStmt&>(stmt);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("ExprStmt"); });
                field(depth, first, "expr", [&](int d) {
                    nullable_value(expr_stmt.expr != nullptr,
                                   [&]() { emit_expr(*expr_stmt.expr, d); });
                });
                field(depth, first, "span", [&](int d) { emit_span(expr_stmt.span, d); });
                end_object(depth, first);
                break;
            }
        }
    }

    void emit_pattern(const Pattern& pattern, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("Pattern"); });
        const char* pattern_kind = "Wildcard";
        switch (pattern.kind) {
            case PatternKind::Wildcard:
                pattern_kind = "Wildcard";
                break;
            case PatternKind::IntLit:
                pattern_kind = "IntLit";
                break;
            case PatternKind::BoolLit:
                pattern_kind = "BoolLit";
                break;
            case PatternKind::StringLit:
                pattern_kind = "StringLit";
                break;
            case PatternKind::EnumValue:
                pattern_kind = "EnumValue";
                break;
            case PatternKind::Type:
                pattern_kind = "Type";
                break;
            case PatternKind::Binding:
                pattern_kind = "Binding";
                break;
            case PatternKind::ResultOk:
                pattern_kind = "ResultOk";
                break;
            case PatternKind::ResultErr:
                pattern_kind = "ResultErr";
                break;
        }
        field(depth, first, "patternKind", [&](int) { string_value(pattern_kind); });
        switch (pattern.kind) {
            case PatternKind::Wildcard:
                break;
            case PatternKind::IntLit:
                field(depth, first, "value", [&](int) { int_value(pattern.int_value); });
                break;
            case PatternKind::BoolLit:
                field(depth, first, "value", [&](int) { bool_value(pattern.bool_value); });
                break;
            case PatternKind::StringLit:
                field(depth, first, "value", [&](int) { string_value(pattern.string_value); });
                break;
            case PatternKind::EnumValue:
                field(depth, first, "enumName", [&](int) { string_value(pattern.enum_name); });
                field(depth, first, "valueName", [&](int) { string_value(pattern.value_name); });
                break;
            case PatternKind::Type:
                field(depth, first, "typeName", [&](int) { string_value(pattern.type_name); });
                field(depth, first, "bindingName", [&](int) {
                    string_value(pattern.binding_name);
                });
                break;
            case PatternKind::Binding:
            case PatternKind::ResultOk:
            case PatternKind::ResultErr:
                field(depth, first, "bindingName", [&](int) {
                    string_value(pattern.binding_name);
                });
                break;
        }
        field(depth, first, "span", [&](int d) { emit_span(pattern.span, d); });
        end_object(depth, first);
    }

    void emit_match_arm(const MatchArm& arm, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("MatchArm"); });
        field(depth, first, "pattern", [&](int d) { emit_pattern(arm.pattern, d); });
        field(depth, first, "guard", [&](int d) {
            nullable_value(arm.guard != nullptr, [&]() { emit_expr(*arm.guard, d); });
        });
        field(depth, first, "value", [&](int d) {
            nullable_value(arm.value != nullptr, [&]() { emit_expr(*arm.value, d); });
        });
        field(depth, first, "span", [&](int d) { emit_span(arm.span, d); });
        end_object(depth, first);
    }

    void emit_lambda_param(const LambdaParam& param, int depth) {
        begin_object();
        bool first = true;
        field(depth, first, "kind", [&](int) { string_value("LambdaParam"); });
        field(depth, first, "name", [&](int) { string_value(param.name); });
        field(depth, first, "type", [&](int d) { emit_type_ref(param.type, d); });
        field(depth, first, "span", [&](int d) { emit_span(param.span, d); });
        end_object(depth, first);
    }

    void emit_expr(const Expr& expr, int depth) {
        switch (expr.kind) {
            case ExprKind::IntLit: {
                const auto& lit = static_cast<const IntLitExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("IntLitExpr"); });
                field(depth, first, "value", [&](int) { int_value(lit.value); });
                field(depth, first, "span", [&](int d) { emit_span(lit.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::BoolLit: {
                const auto& lit = static_cast<const BoolLitExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("BoolLitExpr"); });
                field(depth, first, "value", [&](int) { bool_value(lit.value); });
                field(depth, first, "span", [&](int d) { emit_span(lit.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::StringLit: {
                const auto& lit = static_cast<const StringLitExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("StringLitExpr"); });
                field(depth, first, "value", [&](int) { string_value(lit.value); });
                field(depth, first, "span", [&](int d) { emit_span(lit.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::NullLit: {
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("NullLitExpr"); });
                field(depth, first, "span", [&](int d) { emit_span(expr.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Name: {
                const auto& name = static_cast<const NameExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("NameExpr"); });
                field(depth, first, "name", [&](int) { string_value(name.name); });
                field(depth, first, "span", [&](int d) { emit_span(name.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::This: {
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("ThisExpr"); });
                field(depth, first, "span", [&](int d) { emit_span(expr.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Unary: {
                const auto& unary = static_cast<const UnaryExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("UnaryExpr"); });
                field(depth, first, "op", [&](int) { string_value(unary_op_symbol(unary.op)); });
                field(depth, first, "opName", [&](int) { string_value(unary_op_name(unary.op)); });
                field(depth, first, "operand", [&](int d) { emit_expr(*unary.operand, d); });
                field(depth, first, "span", [&](int d) { emit_span(unary.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Binary: {
                const auto& binary = static_cast<const BinaryExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("BinaryExpr"); });
                field(depth, first, "op", [&](int) {
                    string_value(binary_op_symbol(binary.op));
                });
                field(depth, first, "opName", [&](int) {
                    string_value(binary_op_name(binary.op));
                });
                field(depth, first, "lhs", [&](int d) { emit_expr(*binary.lhs, d); });
                field(depth, first, "rhs", [&](int d) { emit_expr(*binary.rhs, d); });
                field(depth, first, "span", [&](int d) { emit_span(binary.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Call: {
                const auto& call = static_cast<const CallExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("CallExpr"); });
                field(depth, first, "callee", [&](int) { string_value(call.callee); });
                field(depth, first, "calleeSpan", [&](int d) { emit_span(call.callee_span, d); });
                field(depth, first, "args", [&](int d) { emit_expr_array(d, call.args); });
                field(depth, first, "span", [&](int d) { emit_span(call.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::CallValue: {
                const auto& call = static_cast<const CallValueExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("CallValueExpr"); });
                field(depth, first, "target", [&](int d) {
                    nullable_value(call.target != nullptr,
                                   [&]() { emit_expr(*call.target, d); });
                });
                field(depth, first, "args", [&](int d) { emit_expr_array(d, call.args); });
                field(depth, first, "span", [&](int d) { emit_span(call.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::ListLit: {
                const auto& list = static_cast<const ListLitExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("ListLitExpr"); });
                field(depth, first, "elements", [&](int d) { emit_expr_array(d, list.elements); });
                field(depth, first, "span", [&](int d) { emit_span(list.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Index: {
                const auto& index = static_cast<const IndexExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("IndexExpr"); });
                field(depth, first, "target", [&](int d) { emit_expr(*index.target, d); });
                field(depth, first, "index", [&](int d) { emit_expr(*index.index, d); });
                field(depth, first, "span", [&](int d) { emit_span(index.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Member: {
                const auto& member = static_cast<const MemberExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("MemberExpr"); });
                field(depth, first, "receiver", [&](int d) { emit_expr(*member.receiver, d); });
                field(depth, first, "name", [&](int) { string_value(member.name); });
                field(depth, first, "nameSpan", [&](int d) { emit_span(member.name_span, d); });
                field(depth, first, "span", [&](int d) { emit_span(member.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::MethodCall: {
                const auto& call = static_cast<const MethodCallExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("MethodCallExpr"); });
                field(depth, first, "receiver", [&](int d) { emit_expr(*call.receiver, d); });
                field(depth, first, "name", [&](int) { string_value(call.name); });
                field(depth, first, "nameSpan", [&](int d) { emit_span(call.name_span, d); });
                field(depth, first, "args", [&](int d) { emit_expr_array(d, call.args); });
                field(depth, first, "span", [&](int d) { emit_span(call.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Match: {
                const auto& match = static_cast<const MatchExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("MatchExpr"); });
                field(depth, first, "scrutinee", [&](int d) {
                    nullable_value(match.scrutinee != nullptr,
                                   [&]() { emit_expr(*match.scrutinee, d); });
                });
                field(depth, first, "arms", [&](int d) {
                    emit_array(d, match.arms, [&](const MatchArm& item, int dd) {
                        emit_match_arm(item, dd);
                    });
                });
                field(depth, first, "span", [&](int d) { emit_span(match.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::NonNull: {
                const auto& non_null = static_cast<const NonNullExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("NonNullExpr"); });
                field(depth, first, "operand", [&](int d) { emit_expr(*non_null.operand, d); });
                field(depth, first, "span", [&](int d) { emit_span(non_null.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Is: {
                const auto& is_expr = static_cast<const IsExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("IsExpr"); });
                field(depth, first, "operand", [&](int d) { emit_expr(*is_expr.operand, d); });
                field(depth, first, "type", [&](int d) { emit_type_ref(is_expr.type, d); });
                field(depth, first, "span", [&](int d) { emit_span(is_expr.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::As: {
                const auto& as_expr = static_cast<const AsExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("AsExpr"); });
                field(depth, first, "operand", [&](int d) { emit_expr(*as_expr.operand, d); });
                field(depth, first, "type", [&](int d) { emit_type_ref(as_expr.type, d); });
                field(depth, first, "span", [&](int d) { emit_span(as_expr.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Try: {
                const auto& try_expr = static_cast<const TryExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("TryExpr"); });
                field(depth, first, "operand", [&](int d) { emit_expr(*try_expr.operand, d); });
                field(depth, first, "span", [&](int d) { emit_span(try_expr.span, d); });
                end_object(depth, first);
                break;
            }
            case ExprKind::Lambda: {
                const auto& lambda = static_cast<const LambdaExpr&>(expr);
                begin_object();
                bool first = true;
                field(depth, first, "kind", [&](int) { string_value("LambdaExpr"); });
                field(depth, first, "params", [&](int d) {
                    emit_array(d, lambda.params, [&](const LambdaParam& item, int dd) {
                        emit_lambda_param(item, dd);
                    });
                });
                field(depth, first, "body", [&](int d) {
                    nullable_value(lambda.body != nullptr, [&]() { emit_block(*lambda.body, d); });
                });
                field(depth, first, "span", [&](int d) { emit_span(lambda.span, d); });
                end_object(depth, first);
                break;
            }
        }
    }

    const SourceManager& sources_;
    std::string out_;
};

} // namespace

std::string ast_to_json(const Program& program, const SourceManager& sources) {
    AstJsonWriter writer(sources);
    writer.emit_program(program);
    return writer.take();
}

} // namespace vela
