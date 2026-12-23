#include "kppc/jvm_compiler.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace kppc
{
namespace ast = kpp::ast;
namespace
{

std::string const obj = "Ljava/lang/Object;";

/** texto estático de um argumento de diretiva */
std::string text_of(ast::expr const &e)
{
    if (auto *a = dynamic_cast<ast::assignment_expr const *>(&e))
        return text_of(*a->val);
    if (auto *s = dynamic_cast<ast::literal_expr<std::string> const *>(&e))
        return s->val;
    if (auto *i = dynamic_cast<ast::identifier_expr const *>(&e))
        return i->name;
    if (auto *b = dynamic_cast<ast::block_expr const *>(&e); b && !b->body.empty())
        return text_of(*b->body.back());
    throw std::runtime_error{"diretiva: esperado string ou identificador"};
}

} // namespace

void jvm_compiler::ldc(std::string const &s) { m_->op2(0x13, cp_->string(s), 1); }

void jvm_compiler::push_int(int v) { m_->op2(0x11, static_cast<unsigned>(v), 1); }

void jvm_compiler::invoke(std::string const &name, std::string const &desc, int delta)
{
    m_->op2(0xb8, cp_->method("kpp/Rt", name, desc), delta);
}

/** new cls() */
void jvm_compiler::create(std::string const &cls)
{
    m_->op2(0xbb, cp_->klass(cls), 1);
    m_->op(0x59, 1);
    m_->op2(0xb7, cp_->method(cls, "<init>", "()V"), -1);
}

void jvm_compiler::string_array(std::vector<std::string> const &items)
{
    if (items.size() > 32767)
        throw std::runtime_error{"lista grande demais"};
    push_int(items.size());
    m_->op2(0xbd, cp_->klass("java/lang/String"), 0);
    for (std::size_t i = 0; i < items.size(); ++i)
    {
        m_->op(0x59, 1);
        push_int(i);
        ldc(items[i]);
        m_->op(0x53, -3);
    }
}

template <class F>
std::string jvm_compiler::emit_class(std::string const &iface, std::string const &method,
                                     std::string const &desc, unsigned locals, F &&fill,
                                     std::string name)
{
    bool entry = !name.empty();
    if (!entry)
        name = "Main$" + std::to_string(next_++);

    jvm::constant_pool pool;
    jvm::method_code code;
    code.locals = locals;
    auto *outer_cp = std::exchange(cp_, &pool);
    auto *outer_m = std::exchange(m_, &code);

    fill();
    m_->op(0xb0, -1); /* areturn (ou return, no corpo de topo) */
    classes_[name] = jvm::make_class(pool, name, iface, method, desc, code, entry);

    cp_ = outer_cp;
    m_ = outer_m;
    return name;
}

void jvm_compiler::sequence(std::vector<ast::expr_ref<ast::expr>> const &body)
{
    if (body.empty())
        m_->op(0x01, 1);
    for (std::size_t i = 0; i < body.size(); ++i)
    {
        if (i)
            m_->op(0x57, -1); /* descarta o valor anterior */
        eval(*body[i]);
    }
}

/** avalia em um escopo novo */
void jvm_compiler::scoped(ast::expr const &e)
{
    auto depth = m_->locals++;
    invoke("push", "()I", 1);
    m_->local(0x36, depth, -1);
    if (auto *block = dynamic_cast<ast::block_expr const *>(&e))
        sequence(block->body);
    else
        eval(e); /* else if */
    m_->local(0x15, depth, 1);
    invoke("popTo", "(I)V", -1);
}

std::map<std::string, jvm::bytes> jvm_compiler::compile(ast::program const &program)
{
    classes_.clear(), next_ = 0;
    emit_class("kpp/Rt$Body", "run", "()" + obj, 1, [&] { sequence(program.body); }, "Main");
    return std::move(classes_);
}

std::string jvm_compiler::body_class(ast::block_expr const &block)
{
    return emit_class("kpp/Rt$Body", "run", "()" + obj, 1, [&] { sequence(block.body); });
}

void jvm_compiler::function_value(ast::function_expr const &fn)
{
    create(body_class(*fn.block));
    string_array(fn.params);
    invoke("function", "(Lkpp/Rt$Body;[Ljava/lang/String;)" + obj, -1);
}

void jvm_compiler::visit(ast::literal_expr<std::string> const &e) { ldc(e.val); }

void jvm_compiler::visit(ast::literal_expr<int> const &e)
{
    m_->op2(0x14, cp_->long_(e.val), 2);
    m_->op2(0xb8, cp_->method("java/lang/Long", "valueOf", "(J)Ljava/lang/Long;"), -1);
}

void jvm_compiler::visit(ast::literal_expr<bool> const &e)
{
    push_int(e.val);
    m_->op2(0xb8, cp_->method("java/lang/Boolean", "valueOf", "(Z)Ljava/lang/Boolean;"), 0);
}

void jvm_compiler::visit(ast::literal_expr<std::nullptr_t> const &) { m_->op(0x01, 1); }

void jvm_compiler::visit(ast::block_expr const &e)
{
    create(body_class(e));
    invoke("block", "(Lkpp/Rt$Body;)" + obj, 0);
}

void jvm_compiler::visit(ast::function_expr const &e)
{
    function_value(e);
    ldc(e.name);
    invoke("define", "(" + obj + "Ljava/lang/String;)" + obj, -1);
}

void jvm_compiler::visit(ast::call_expr const &e)
{
    if (e.args.size() > 255)
        throw std::runtime_error{"argumentos demais"};
    eval(*e.callee);
    push_int(e.args.size());
    m_->op2(0xbd, cp_->klass("java/lang/Object"), 0);
    for (std::size_t i = 0; i < e.args.size(); ++i)
    {
        m_->op(0x59, 1);
        push_int(i);
        eval(*e.args[i]);
        m_->op(0x53, -3);
    }
    invoke("call", "(" + obj + "[" + obj + ")" + obj, -1);
}

void jvm_compiler::visit(ast::var_decl_expr const &e)
{
    eval(*e.val);
    ldc(e.name);
    invoke("define", "(" + obj + "Ljava/lang/String;)" + obj, -1);
}

void jvm_compiler::visit(ast::return_expr const &e)
{
    eval(*e.val);
    m_->op(0xb0, 0); /* o que vier depois é código morto; o runtime restaura os escopos */
}

void jvm_compiler::visit(ast::binary_expr const &e)
{
    using op = ast::binary_expr::op_kind;
    static std::map<op, std::string> const names{
        {op::add, "add"},
        {op::sub, "sub"},
        {op::mul, "mul"},
        {op::div, "div"},
        {op::mod, "mod"},
        {op::equals, "eq"},
        {op::not_equals, "ne"},
        {op::less_than, "lt"},
        {op::greater_than, "gt"},
        {op::less_than_or_equal, "le"},
        {op::greater_than_or_equal, "ge"},
    };
    eval(*e.left);
    eval(*e.right);
    invoke(names.at(e.kind), "(" + obj + obj + ")" + obj, -1);
}

void jvm_compiler::visit(ast::assignment_expr const &e)
{
    eval(*e.val);
    if (auto *id = dynamic_cast<ast::identifier_expr const *>(e.target.get()))
    {
        ldc(id->name);
        invoke("assign", "(" + obj + "Ljava/lang/String;)" + obj, -1);
    }
    else if (auto *m = dynamic_cast<ast::member_access_expr const *>(e.target.get()))
    {
        eval(*m->obj);
        ldc(m->name);
        invoke("set", "(" + obj + obj + "Ljava/lang/String;)" + obj, -2);
    }
    else
        throw std::runtime_error{"alvo de atribuição inválido"};
}

void jvm_compiler::visit(ast::identifier_expr const &e)
{
    ldc(e.name);
    invoke("lookup", "(Ljava/lang/String;)" + obj, 0);
}

void jvm_compiler::visit(ast::member_access_expr const &e)
{
    eval(*e.obj);
    ldc(e.name);
    invoke("member", "(" + obj + "Ljava/lang/String;)" + obj, -1);
}

void jvm_compiler::visit(ast::namespace_access_expr const &e)
{
    eval(*e.obj);
    ldc(e.name);
    invoke("staticMember", "(" + obj + "Ljava/lang/String;)" + obj, -1);
}

void jvm_compiler::visit(ast::aggregate_expr const &)
{
    throw std::runtime_error{"aggregate ainda não suportado"};
}

/** registra o "new" (classe gerada) no tipo guardado em cls_local */
void jvm_compiler::new_method(unsigned cls_local, std::string const &cls)
{
    m_->local(0x19, cls_local, 1);
    ldc("new");
    create(cls);
    invoke("addMethod", "(" + obj + "Ljava/lang/String;" + obj + ")V", -3);
}

void jvm_compiler::visit(ast::struct_aggregate_expr const &e)
{
    auto type = m_->locals++;
    ldc(e.name);
    invoke("klass", "(Ljava/lang/String;)" + obj, 0);
    m_->local(0x3a, type, -1);

    bool has_initialize = false;
    for (auto const &member : e.block->body)
    {
        auto *fn = dynamic_cast<ast::function_expr const *>(member.get());
        auto *var = dynamic_cast<ast::var_decl_expr const *>(member.get());
        if (!fn && !var)
            continue;

        m_->local(0x19, type, 1);
        ldc(fn ? fn->name : var->name);
        std::string add = "addMethod";
        if (fn)
        {
            has_initialize |= fn->name == "initialize";
            function_value(*fn);
        }
        else
        {
            /* MAIÚSCULO = estático */
            bool is_static = std::ranges::none_of(var->name,
                                                  [](unsigned char c) { return std::islower(c); });
            add = is_static ? "addStatic" : "addField";
            eval(*var->val);
        }
        invoke(add, "(" + obj + "Ljava/lang/String;" + obj + ")V", -3);
    }

    /* Object call(Object self, Object[] args) { instância; initialize(args); } */
    auto ctor = emit_class(
        "kpp/Rt$Native", "call", "(" + obj + "[" + obj + ")" + obj, 4,
        [&]
        {
            m_->local(0x19, 1, 1);
            invoke("instance", "(" + obj + ")" + obj, 0);
            m_->local(0x3a, 3, -1);
            if (has_initialize)
            {
                m_->local(0x19, 3, 1);
                ldc("initialize");
                invoke("member", "(" + obj + "Ljava/lang/String;)" + obj, -1);
                m_->local(0x19, 2, 1);
                invoke("call", "(" + obj + "[" + obj + ")" + obj, -1);
                m_->op(0x57, -1);
            }
            m_->local(0x19, 3, 1);
        });
    new_method(type, ctor);
    m_->local(0x19, type, 1);
}

void jvm_compiler::visit(ast::conditional_expr const &e)
{
    auto truthy = [&]
    {
        eval(*e.cond);
        invoke("truthy", "(" + obj + ")Z", 0);
        return m_->jump(0x99, -1); /* ifeq */
    };

    if (e.cond_kind == ast::conditional_expr::kind::cond_while)
    {
        auto last = m_->locals++;
        m_->op(0x01, 1);
        m_->local(0x3a, last, -1);
        auto start = m_->code.size();
        auto exit = truthy();
        scoped(*e.then_block);
        m_->local(0x3a, last, -1);
        m_->patch(m_->jump(0xa7, 0), start);
        m_->patch(exit, m_->code.size());
        m_->local(0x19, last, 1);
        return;
    }

    auto to_else = truthy();
    auto depth = m_->depth;
    scoped(*e.then_block);
    auto to_end = m_->jump(0xa7, 0);
    m_->patch(to_else, m_->code.size());
    m_->depth = depth;
    if (e.else_branch)
        scoped(*e.else_branch);
    else
        m_->op(0x01, 1);
    m_->patch(to_end, m_->code.size());
}

void jvm_compiler::visit(ast::unary_expr const &e)
{
    eval(*e.operand);
    invoke("not", "(" + obj + ")" + obj, 0);
}

void jvm_compiler::visit(ast::extern_function_directive_expr const &e)
{
    auto name = text_of(*e.name);
    std::vector<std::string> params;
    for (auto const &p : e.params_types)
        if (auto t = text_of(*p); t != "void")
            params.push_back(t);

    ldc(name);
    ldc(text_of(*e.ret_type));
    ldc(text_of(*e.lib));
    string_array(params);
    invoke("extern", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;)" + obj,
           -3);
    ldc(name);
    invoke("define", "(" + obj + "Ljava/lang/String;)" + obj, -1);
}

void jvm_compiler::visit(ast::import_directive_expr const &)
{
    throw std::runtime_error{"@import ainda não suportado"};
}

void jvm_compiler::visit(ast::extern_struct_directive_expr const &e)
{
    auto name = text_of(*e.name);
    std::vector<std::string> fields, types;
    for (auto const &f : e.fields)
    {
        fields.push_back(text_of(*f.name));
        types.push_back(text_of(*f.type));
    }

    auto type = m_->locals++;
    ldc(name);
    string_array(fields);
    string_array(types);
    invoke("struct", "(Ljava/lang/String;[Ljava/lang/String;[Ljava/lang/String;)" + obj, -2);
    m_->local(0x3a, type, -1);

    auto ctor = emit_class(
        "kpp/Rt$Native", "call", "(" + obj + "[" + obj + ")" + obj, 4,
        [&]
        {
            m_->local(0x19, 2, 1);
            push_int(fields.size());
            ldc(name);
            invoke("arity", "([" + obj + "ILjava/lang/String;)V", -3);
            m_->local(0x19, 1, 1);
            invoke("instance", "(" + obj + ")" + obj, 0);
            m_->local(0x3a, 3, -1);
            for (std::size_t i = 0; i < fields.size(); ++i)
            {
                m_->local(0x19, 2, 1);
                push_int(i);
                m_->op(0x32, -1); /* aaload */
                m_->local(0x19, 3, 1);
                ldc(fields[i]);
                invoke("set", "(" + obj + obj + "Ljava/lang/String;)" + obj, -2);
                m_->op(0x57, -1);
            }
            m_->local(0x19, 3, 1);
        });
    new_method(type, ctor);
    m_->local(0x19, type, 1);
}

} // namespace kppc
