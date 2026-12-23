#pragma once

#include <map>
#include <string>
#include <vector>

#include "kpp/ast.hpp"
#include "kppc/classfile.hpp"

namespace kppc
{

/** AST -> bytecode. Cada visit deixa exatamente um valor na pilha da JVM.
 *  Cada função/bloco kpp vira uma classe. */
class jvm_compiler final : public kpp::ast::expr_visitor
{
public:
    /** nome da classe -> conteúdo do .class. A classe de entrada é "Main" */
    std::map<std::string, jvm::bytes> compile(kpp::ast::program const &program);

private:
    std::map<std::string, jvm::bytes> classes_;
    jvm::constant_pool *cp_{};
    jvm::method_code *m_{};
    int next_{0};

    void eval(kpp::ast::expr const &e) { e.accept(*this); }
    void sequence(std::vector<kpp::ast::expr_ref<kpp::ast::expr>> const &body);
    void scoped(kpp::ast::expr const &e);
    std::string body_class(kpp::ast::block_expr const &block);
    void function_value(kpp::ast::function_expr const &fn);

    template <class F>
    std::string emit_class(std::string const &iface, std::string const &method,
                           std::string const &desc, unsigned locals, F &&fill,
                           std::string name = {});

    void ldc(std::string const &s);
    void push_int(int v);
    void create(std::string const &cls);
    void invoke(std::string const &name, std::string const &desc, int delta);
    void string_array(std::vector<std::string> const &items);
    void new_method(unsigned cls_local, std::string const &cls);

    void visit(kpp::ast::literal_expr<std::string> const &) override;
    void visit(kpp::ast::literal_expr<int> const &) override;
    void visit(kpp::ast::literal_expr<bool> const &) override;
    void visit(kpp::ast::literal_expr<std::nullptr_t> const &) override;
    void visit(kpp::ast::block_expr const &) override;
    void visit(kpp::ast::function_expr const &) override;
    void visit(kpp::ast::call_expr const &) override;
    void visit(kpp::ast::var_decl_expr const &) override;
    void visit(kpp::ast::return_expr const &) override;
    void visit(kpp::ast::binary_expr const &) override;
    void visit(kpp::ast::assignment_expr const &) override;
    void visit(kpp::ast::identifier_expr const &) override;
    void visit(kpp::ast::member_access_expr const &) override;
    void visit(kpp::ast::namespace_access_expr const &) override;
    void visit(kpp::ast::aggregate_expr const &) override;
    void visit(kpp::ast::struct_aggregate_expr const &) override;
    void visit(kpp::ast::conditional_expr const &) override;
    void visit(kpp::ast::unary_expr const &) override;
    void visit(kpp::ast::extern_function_directive_expr const &) override;
    void visit(kpp::ast::import_directive_expr const &) override;
    void visit(kpp::ast::extern_struct_directive_expr const &) override;
};

} // namespace kppc
