#include "kppc/c_compiler.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <stdexcept>
#include <utility>

namespace kppc
{
namespace
{

[[noreturn]] void fail(std::string const &msg)
{
    throw std::runtime_error{msg};
}

std::string quote(std::string const &s)
{
    std::string out = "\"";
    for (unsigned char c : s)
        if (c == '"' || c == '\\')
            out += {'\\', static_cast<char>(c)};
        else if (c < 32 || c >= 127 || c == '?')
            out += std::format("\\{:03o}", c);
        else
            out += static_cast<char>(c);
    return out + "\"";
}

/** texto estático de um argumento de diretiva: "x", x ou label = "x" */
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
    fail("diretiva: esperado string ou identificador");
}

struct c_type
{
    char const *c, *unbox, *box;
};

std::map<std::string, c_type> const scalars{
    {"void", {"void", "", ""}},
    {"bool", {"_Bool", "kpp_as_int", "kpp_bool"}},
    {"char", {"char", "kpp_as_int", "kpp_int"}},
    {"uchar", {"unsigned char", "kpp_as_int", "kpp_int"}},
    {"short", {"short", "kpp_as_int", "kpp_int"}},
    {"ushort", {"unsigned short", "kpp_as_int", "kpp_int"}},
    {"int", {"int", "kpp_as_int", "kpp_int"}},
    {"uint", {"unsigned int", "kpp_as_int", "kpp_int"}},
    {"long", {"long", "kpp_as_int", "kpp_int"}},
    {"ulong", {"unsigned long", "kpp_as_int", "kpp_int"}},
    {"float", {"float", "kpp_as_float", "kpp_float"}},
    {"double", {"double", "kpp_as_float", "kpp_float"}},
    {"pointer", {"void *", "kpp_as_ptr", "kpp_ptr"}},
    {"string", {"char *", "kpp_as_ptr", "kpp_cstr"}},
};

c_type const &scalar(std::string const &name)
{
    auto it = scalars.find(name);
    if (it == scalars.end())
        fail("tipo C desconhecido: " + name);
    return it->second;
}

} // namespace

std::string c_compiler::eval(ast::expr const &e)
{
    e.accept(*this);
    return std::move(result_);
}

std::string c_compiler::temp(std::string const &value)
{
    auto name = std::format("t{}", next_++);
    line(std::format("KObject *{} = {};", name, value));
    return name;
}

/** transforma um bloco em uma função C e devolve o nome dela */
std::string c_compiler::body_function(ast::block_expr const &block)
{
    auto name = std::format("kpp_fn{}", next_++);
    auto outer = std::exchange(code_, {});

    std::string last = "kpp_null()";
    for (auto const &e : block.body)
        last = eval(*e);
    line("return " + last + ";");

    protos_ += std::format("static KObject *{}(void);\n", name);
    functions_ += std::format("static KObject *{}(void)\n{{\n{}}}\n\n", name, code_);
    code_ = std::move(outer);
    return name;
}

std::string c_compiler::function_value(ast::function_expr const &fn)
{
    auto body = body_function(*fn.block);
    auto params = std::format("kpp_params{}", next_++);
    protos_ += std::format("static char const *const {}[] = {{", params);
    for (auto const &p : fn.params)
        protos_ += quote(p) + ", ";
    protos_ += "0};\n";
    return temp(std::format("kpp_function({}, {}, {})", body, params, fn.params.size()));
}

std::string c_compiler::compile(ast::program const &program)
{
    code_.clear(), types_.clear(), protos_.clear(), functions_.clear();
    libs_.clear(), structs_.clear(), next_ = 0;

    for (auto const &e : program.body)
        eval(*e);

    return "#include \"kpp_rt.h\"\n\n" + types_ + protos_ + "\n" + functions_ +
           "int main(void)\n{\n    kpp_init();\n" + code_ + "    return 0;\n}\n";
}

void c_compiler::visit(ast::literal_expr<std::string> const &e)
{
    result_ = temp(std::format("kpp_cstr({})", quote(e.val)));
}

void c_compiler::visit(ast::literal_expr<int> const &e)
{
    result_ = temp(std::format("kpp_int({}LL)", static_cast<long long>(e.val)));
}

void c_compiler::visit(ast::literal_expr<bool> const &e)
{
    result_ = temp(e.val ? "kpp_bool(1)" : "kpp_bool(0)");
}

void c_compiler::visit(ast::literal_expr<std::nullptr_t> const &)
{
    result_ = temp("kpp_null()");
}

void c_compiler::visit(ast::block_expr const &e)
{
    auto body = body_function(e);
    result_ = temp(std::format("kpp_block({})", body));
}

void c_compiler::visit(ast::function_expr const &e)
{
    result_ = function_value(e);
    line(std::format("kpp_define({}, {});", quote(e.name), result_));
}

void c_compiler::visit(ast::call_expr const &e)
{
    auto callee = eval(*e.callee);
    std::string args;
    for (auto const &a : e.args)
        args += eval(*a) + ", ";

    auto argv = std::format("a{}", next_++);
    line(std::format("KObject *{}[] = {{{}0}};", argv, args));
    result_ = temp(std::format("kpp_call({}, {}, {})", callee, e.args.size(), argv));
}

void c_compiler::visit(ast::var_decl_expr const &e)
{
    result_ = eval(*e.val);
    line(std::format("kpp_define({}, {});", quote(e.name), result_));
}

void c_compiler::visit(ast::return_expr const &e)
{
    result_ = eval(*e.val);
    line(std::format("return {};", result_)); /* o runtime restaura os escopos */
}

void c_compiler::visit(ast::binary_expr const &e)
{
    using op = ast::binary_expr::op_kind;
    static std::map<op, std::string> const format{
        {op::add, "kpp_send1({0}, \"plus\", {1})"},
        {op::sub, "kpp_send1({0}, \"minus\", {1})"},
        {op::mul, "kpp_send1({0}, \"times\", {1})"},
        {op::div, "kpp_send1({0}, \"div\", {1})"},
        {op::mod, "kpp_send1({0}, \"mod\", {1})"},
        {op::equals, "kpp_bool(kpp_equals({0}, {1}))"},
        {op::not_equals, "kpp_bool(!kpp_equals({0}, {1}))"},
        {op::less_than, "kpp_send1({0}, \"less_than\", {1})"},
        {op::greater_than, "kpp_send1({1}, \"less_than\", {0})"},
        {op::less_than_or_equal, "kpp_bool(!kpp_truthy(kpp_send1({1}, \"less_than\", {0})))"},
        {op::greater_than_or_equal, "kpp_bool(!kpp_truthy(kpp_send1({0}, \"less_than\", {1})))"},
    };
    auto l = eval(*e.left);
    auto r = eval(*e.right);
    result_ = temp(std::vformat(format.at(e.kind), std::make_format_args(l, r)));
}

void c_compiler::visit(ast::assignment_expr const &e)
{
    auto value = eval(*e.val);
    if (auto *id = dynamic_cast<ast::identifier_expr const *>(e.target.get()))
        line(std::format("kpp_assign({}, {});", quote(id->name), value));
    else if (auto *m = dynamic_cast<ast::member_access_expr const *>(e.target.get()))
    {
        auto target = eval(*m->obj);
        line(std::format("kpp_set({}, {}, {});", target, quote(m->name), value));
    }
    else
        fail("alvo de atribuição inválido");
    result_ = value;
}

void c_compiler::visit(ast::identifier_expr const &e)
{
    result_ = temp(std::format("kpp_lookup({})", quote(e.name)));
}

void c_compiler::visit(ast::member_access_expr const &e)
{
    auto target = eval(*e.obj);
    result_ = temp(std::format("kpp_member({}, {})", target, quote(e.name)));
}

void c_compiler::visit(ast::namespace_access_expr const &e)
{
    auto target = eval(*e.obj);
    result_ = temp(std::format("kpp_static({}, {})", target, quote(e.name)));
}

void c_compiler::visit(ast::aggregate_expr const &)
{
    fail("aggregate ainda não suportado");
}

/** gera o Tipo.new em C e registra como método, como o interpretador faz */
void c_compiler::emit_new(std::string const &cls, std::string const &body)
{
    auto id = next_++;
    protos_ += std::format("static KObject *kpp_type{0};\n"
                           "static KObject *kpp_new{0}(int argc, KObject **argv);\n",
                           id);
    functions_ += std::format("static KObject *kpp_new{0}(int argc, KObject **argv)\n{{\n"
                              "    KObject *self = kpp_instance(kpp_type{0});\n"
                              "{1}    return self;\n}}\n\n",
                              id,
                              body);
    line(std::format("kpp_type{} = {};", id, cls));
    line(std::format("kpp_add_method({}, \"new\", kpp_native(kpp_new{}));", cls, id));
}

void c_compiler::visit(ast::struct_aggregate_expr const &e)
{
    auto type = temp(std::format("kpp_class({})", quote(e.name)));
    bool has_initialize = false;
    for (auto const &member : e.block->body)
    {
        if (auto *fn = dynamic_cast<ast::function_expr const *>(member.get()))
        {
            has_initialize |= fn->name == "initialize";
            auto value = function_value(*fn);
            line(std::format("kpp_add_method({}, {}, {});", type, quote(fn->name), value));
        }
        else if (auto *var = dynamic_cast<ast::var_decl_expr const *>(member.get()))
        {
            /* MAIÚSCULO = estático, como no interpretador */
            bool is_static = std::ranges::none_of(var->name,
                                                  [](unsigned char c)
                                                  {
                                                      return std::islower(c);
                                                  });
            auto value = eval(*var->val);
            line(std::format("kpp_add_{}({}, {}, {});",
                             is_static ? "static" : "field",
                             type,
                             quote(var->name),
                             value));
        }
    }
    emit_new(type,
             has_initialize ? "    kpp_call(kpp_member(self, \"initialize\"), argc, argv);\n"
                            : "    (void)argc, (void)argv;\n");
    result_ = type;
}

void c_compiler::scoped(ast::expr const &e, std::string const &out)
{
    auto depth = std::format("d{}", next_++);
    line(std::format("size_t {} = kpp_push();", depth));
    if (auto *block = dynamic_cast<ast::block_expr const *>(&e))
    {
        std::string last = "kpp_null()";
        for (auto const &child : block->body)
            last = eval(*child);
        line(std::format("{} = {};", out, last));
    }
    else
    {
        auto value = eval(e); /* else if */
        line(std::format("{} = {};", out, value));
    }
    line(std::format("kpp_pop_to({});", depth));
}

void c_compiler::visit(ast::conditional_expr const &e)
{
    auto out = temp("kpp_null()");
    if (e.cond_kind == ast::conditional_expr::kind::cond_while)
    {
        line("for (;;) {");
        auto cond = eval(*e.cond);
        line(std::format("if (!kpp_truthy({})) break;", cond));
        scoped(*e.then_block, out);
        line("}");
    }
    else
    {
        auto cond = eval(*e.cond);
        line(std::format("if (kpp_truthy({})) {{", cond));
        scoped(*e.then_block, out);
        if (e.else_branch)
        {
            line("} else {");
            scoped(*e.else_branch, out);
        }
        line("}");
    }
    result_ = out;
}

void c_compiler::visit(ast::unary_expr const &e)
{
    auto v = eval(*e.operand);
    result_ = temp(std::format("kpp_bool(!kpp_truthy({}))", v));
}

c_compiler::c_struct const *c_compiler::find_struct(std::string const &name) const
{
    auto it = std::ranges::find(structs_, name, &c_struct::name);
    return it == structs_.end() ? nullptr : &*it;
}

void c_compiler::visit(ast::extern_function_directive_expr const &e)
{
    auto name = text_of(*e.name);
    auto ret = text_of(*e.ret_type);
    libs_.insert(text_of(*e.lib));

    auto c_name = [&](std::string const &t) -> std::string
    {
        return find_struct(t) ? "struct kpp_s_" + t : scalar(t).c;
    };

    auto wrapper = std::format("kpp_ext{}", next_++);
    std::string decl, call, prep;
    std::size_t count = 0;
    for (auto const &p : e.params_types)
    {
        auto type = text_of(*p);
        if (type == "void")
            continue;
        auto i = count++;
        decl += (i ? ", " : "") + c_name(type);
        call += (i ? ", " : "");
        if (auto *s = find_struct(type))
        {
            prep += std::format("    struct kpp_s_{} s{};\n", type, i);
            for (auto const &[field, ft] : s->fields)
                prep += std::format("    s{0}.{1} = {2}(kpp_member(argv[{0}], \"{1}\"));\n",
                                    i,
                                    field,
                                    scalar(ft).unbox);
            call += std::format("s{}", i);
        }
        else
            call += std::format("{}(argv[{}])", scalar(type).unbox, i);
    }

    /* o alias __asm__ evita conflito com as declarações da libc */
    auto symbol = std::format("kpp_c_{}", wrapper);
    protos_ += std::format("extern {} {}({}) __asm__({});\n",
                           c_name(ret),
                           symbol,
                           decl.empty() ? "void" : decl,
                           quote(name));
    protos_ += std::format("static KObject *{}(int argc, KObject **argv);\n", wrapper);

    auto invoke = std::format("{}({})", symbol, call);
    std::string tail;
    if (ret == "void")
        tail = std::format("    {};\n    return kpp_null();\n", invoke);
    else if (auto *s = find_struct(ret))
    {
        tail = std::format("    struct kpp_s_{} r = {};\n    KObject *f[] = {{", ret, invoke);
        for (auto const &[field, ft] : s->fields)
            tail += std::format("{}(r.{}), ", scalar(ft).box, field);
        tail +=
            std::format("0}};\n    return kpp_call(kpp_member(kpp_lookup({}), \"new\"), {}, f);\n",
                        quote(ret),
                        s->fields.size());
    }
    else
        tail = std::format("    return {}({});\n", scalar(ret).box, invoke);

    functions_ += std::format("static KObject *{}(int argc, KObject **argv)\n{{\n"
                              "    kpp_arity(argc, {}, {});\n    (void)argv;\n{}{}}}\n\n",
                              wrapper,
                              count,
                              quote(name),
                              prep,
                              tail);

    result_ = temp(std::format("kpp_native({})", wrapper));
    line(std::format("kpp_define({}, {});", quote(name), result_));
}

void c_compiler::visit(ast::import_directive_expr const &)
{
    fail("@import ainda não suportado (o interpretador também não tem)");
}

void c_compiler::visit(ast::extern_struct_directive_expr const &e)
{
    c_struct s{text_of(*e.name), {}};
    types_ += std::format("struct kpp_s_{}\n{{\n", s.name);
    for (auto const &f : e.fields)
    {
        auto field = text_of(*f.name);
        auto type = text_of(*f.type);
        if (type == "void")
            fail("campo void em " + s.name);
        types_ += std::format("    {} {};\n", scalar(type).c, field);
        s.fields.emplace_back(field, type);
    }
    types_ += "};\n\n";

    auto cls = temp(std::format("kpp_class({})", quote(s.name)));
    for (auto const &[field, type] : s.fields)
        line(std::format("kpp_add_field({}, {}, kpp_null());", cls, quote(field)));
    auto body = std::format(
        "    kpp_arity(argc, {}, {});\n    (void)argv;\n", s.fields.size(), quote(s.name));
    for (std::size_t i = 0; i < s.fields.size(); ++i)
        body += std::format("    kpp_set(self, {}, argv[{}]);\n", quote(s.fields[i].first), i);
    emit_new(cls, body);
    structs_.push_back(std::move(s));
    result_ = cls;
}

} // namespace kppc
