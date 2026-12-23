#pragma once

#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

/* escritor mínimo de .class. Versão 49 (Java 5): a JVM verifica por inferência,
 * então não é preciso gerar StackMapTable */
namespace kppc::jvm
{

using bytes = std::vector<std::uint8_t>;

inline void u1(bytes &b, unsigned v) { b.push_back(static_cast<std::uint8_t>(v)); }
inline void u2(bytes &b, unsigned v) { u1(b, v >> 8), u1(b, v); }
inline void u4(bytes &b, std::uint32_t v) { u2(b, v >> 16), u2(b, v); }
inline void append(bytes &b, bytes const &o) { b.insert(b.end(), o.begin(), o.end()); }

/* UTF-8 -> "modified UTF-8" da JVM */
inline bytes mutf8(std::string const &s)
{
    bytes out;
    auto three = [&](unsigned c)
    { u1(out, 0xE0 | (c >> 12)), u1(out, 0x80 | ((c >> 6) & 63)), u1(out, 0x80 | (c & 63)); };
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        auto c = static_cast<unsigned char>(s[i]);
        if (c == 0)
            u1(out, 0xC0), u1(out, 0x80);
        else if (c >= 0xF0 && i + 3 < s.size())
        {
            unsigned cp = c & 7;
            for (int k = 0; k < 3; ++k)
                cp = (cp << 6) | (s[++i] & 63);
            cp -= 0x10000;
            three(0xD800 | (cp >> 10)), three(0xDC00 | (cp & 0x3FF));
        }
        else
            u1(out, c);
    }
    return out;
}

class constant_pool
{
public:
    unsigned utf8(std::string const &s)
    {
        auto data = mutf8(s);
        if (data.size() > 65535)
            throw std::runtime_error{"string grande demais para a JVM"};
        bytes e;
        u1(e, 1), u2(e, data.size()), append(e, data);
        return add(e);
    }
    unsigned klass(std::string const &n) { return ref(7, utf8(n)); }
    unsigned string(std::string const &s) { return ref(8, utf8(s)); }
    unsigned long_(std::int64_t v)
    {
        bytes e;
        u1(e, 5), u4(e, static_cast<std::uint64_t>(v) >> 32), u4(e, static_cast<std::uint32_t>(v));
        return add(e, 2);
    }
    unsigned method(std::string const &cls, std::string const &name, std::string const &desc)
    {
        auto c = klass(cls);
        auto n = utf8(name);
        auto d = utf8(desc);
        bytes nt;
        u1(nt, 12), u2(nt, n), u2(nt, d);
        auto t = add(nt);
        bytes e;
        u1(e, 10), u2(e, c), u2(e, t);
        return add(e);
    }
    void write(bytes &out) const
    {
        u2(out, next_);
        append(out, data_);
    }

private:
    bytes data_;
    std::map<bytes, unsigned> index_;
    unsigned next_{1};

    unsigned ref(unsigned tag, unsigned to)
    {
        bytes e;
        u1(e, tag), u2(e, to);
        return add(e);
    }
    unsigned add(bytes const &e, unsigned slots = 1)
    {
        if (auto it = index_.find(e); it != index_.end())
            return it->second;
        if (next_ + slots > 65535)
            throw std::runtime_error{"constant pool cheio"};
        auto at = next_;
        next_ += slots;
        append(data_, e);
        index_[e] = at;
        return at;
    }
};

/* corpo de um método, controlando a altura da pilha */
struct method_code
{
    bytes code;
    int depth{0}, max_depth{0};
    unsigned locals{1};

    void op(unsigned opcode, int delta)
    {
        u1(code, opcode);
        depth += delta;
        max_depth = std::max(max_depth, depth);
    }
    void op2(unsigned opcode, unsigned arg, int delta) { op(opcode, delta), u2(code, arg); }
    void local(unsigned opcode, unsigned index, int delta)
    {
        u1(code, 0xc4); /* wide */
        op2(opcode, index, delta);
    }
    std::size_t jump(unsigned opcode, int delta)
    {
        auto at = code.size();
        op2(opcode, 0, delta);
        return at;
    }
    void patch(std::size_t at, std::size_t target)
    {
        auto off = static_cast<long>(target) - static_cast<long>(at);
        if (off < -32768 || off > 32767)
            throw std::runtime_error{"salto grande demais: divida a função"};
        code[at + 1] = static_cast<std::uint8_t>(off >> 8);
        code[at + 2] = static_cast<std::uint8_t>(off);
    }
};

/* classe com construtor vazio e um método, implementando uma interface */
inline bytes make_class(constant_pool &cp, std::string const &name, std::string const &iface,
                        std::string const &method, std::string const &desc,
                        method_code const &body, bool entry = false)
{
    if (body.code.size() > 65535)
        throw std::runtime_error{"função grande demais para a JVM"};
    auto this_class = cp.klass(name);
    auto super = cp.klass("java/lang/Object");
    auto code_name = cp.utf8("Code");

    bytes methods;
    auto add_method = [&](unsigned flags, std::string const &n, std::string const &d,
                          unsigned stack, unsigned locals, bytes const &code)
    {
        u2(methods, flags), u2(methods, cp.utf8(n)), u2(methods, cp.utf8(d)), u2(methods, 1);
        u2(methods, code_name), u4(methods, 12 + code.size());
        u2(methods, stack), u2(methods, locals), u4(methods, code.size());
        append(methods, code);
        u2(methods, 0), u2(methods, 0);
    };

    bytes init;
    u1(init, 0x2a), u1(init, 0xb7), u2(init, cp.method("java/lang/Object", "<init>", "()V")),
        u1(init, 0xb1);
    add_method(1, "<init>", "()V", 1, 1, init);
    add_method(1, method, desc, body.max_depth, body.locals, body.code);

    if (entry) /* public static void main(String[]) { Rt.start(new Main()); } */
    {
        bytes m;
        u1(m, 0xbb), u2(m, this_class), u1(m, 0x59), u1(m, 0xb7),
            u2(m, cp.method(name, "<init>", "()V"));
        u1(m, 0xb8), u2(m, cp.method("kpp/Rt", "start", "(Lkpp/Rt$Body;)V")), u1(m, 0xb1);
        add_method(9, "main", "([Ljava/lang/String;)V", 2, 1, m);
    }

    auto iface_index = cp.klass(iface);
    bytes out;
    u4(out, 0xCAFEBABE), u2(out, 0), u2(out, 49);
    cp.write(out);
    u2(out, 0x21), u2(out, this_class), u2(out, super);
    u2(out, 1), u2(out, iface_index);
    u2(out, 0);
    u2(out, entry ? 3 : 2), append(out, methods);
    u2(out, 0);
    return out;
}

} // namespace kppc::jvm
