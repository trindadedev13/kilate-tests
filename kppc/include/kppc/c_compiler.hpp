#pragma once

#include <set>
#include <string>
#include <vector>

#include "kpp/ast.hpp"

namespace kppc
{

namespace ast = kpp::ast;

/** AST -> C. Cada visit emite statements e deixa em result_ a expressão C com o valor */
class c_compiler final : public ast::expr_visitor
{
public:
    std::string compile(ast::program const &program);
    std::set<std::string> const &libs() const
    {
        return libs_;
    }

private:
    std::string result_;
    std::string code_; /* corpo da função C atual */
    std::string types_, protos_, functions_;
    std::set<std::string> libs_;
    int next_{0};

    std::string eval(ast::expr const &e);
    std::string temp(std::string const &value);
    void line(std::string const &s)
    {
        code_ += "    " + s + "\n";
    }
    std::string body_function(ast::block_expr const &block);
    std::string function_value(ast::function_expr const &fn);
    void emit_new(std::string const &cls, std::string const &body);
    void scoped(ast::expr const &e, std::string const &out);

    void visit(ast::literal_expr<std::string> const &) override;
    void visit(ast::literal_expr<int> const &) override;
    void visit(ast::literal_expr<bool> const &) override;
    void visit(ast::literal_expr<std::nullptr_t> const &) override;
    void visit(ast::block_expr const &) override;
    void visit(ast::function_expr const &) override;
    void visit(ast::call_expr const &) override;
    void visit(ast::var_decl_expr const &) override;
    void visit(ast::return_expr const &) override;
    void visit(ast::binary_expr const &) override;
    void visit(ast::assignment_expr const &) override;
    void visit(ast::identifier_expr const &) override;
    void visit(ast::member_access_expr const &) override;
    void visit(ast::namespace_access_expr const &) override;
    void visit(ast::aggregate_expr const &) override;
    void visit(ast::struct_aggregate_expr const &) override;
    void visit(ast::conditional_expr const &) override;
    void visit(ast::unary_expr const &) override;
    void visit(ast::extern_function_directive_expr const &) override;
    void visit(ast::import_directive_expr const &) override;
    void visit(ast::extern_struct_directive_expr const &) override;

    struct c_struct
    {
        std::string name;
        std::vector<std::pair<std::string, std::string>> fields; /* nome, tipo kpp */
    };
    std::vector<c_struct> structs_;
    c_struct const *find_struct(std::string const &name) const;
};

} // namespace kppc
