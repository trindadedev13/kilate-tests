package kpp;

import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;
import java.util.*;

/** runtime: int=Long, string=String, null=null; mensagens resolvidas em tempo de execução */
public final class Rt {
    public interface Body { Object run(); }
    public interface Native { Object call(Object self, Object[] args); }

    record Func(Body body, String[] params) {}
    record Block(Body body) {}
    record Bound(Object fn, Object self) {}
    record Static(Object fn, Klass cls) {}

    static final class Klass {
        final String name;
        final Map<String, Object> fields = new LinkedHashMap<>(), statics = new HashMap<>(),
                methods = new HashMap<>();
        String[] cFields, cTypes; // só em @extern struct
        Klass(String name) { this.name = name; }
    }

    static final class Instance {
        final Klass cls;
        final Map<String, Object> fields;
        Instance(Klass cls) { this.cls = cls; fields = new LinkedHashMap<>(cls.fields); }
    }

    static final class KppError extends RuntimeException {
        KppError(String m) { super(m, null, false, false); }
    }

    private static KppError die(String m) { return new KppError(m); }

    /* escopo dinâmico, como no interpretador */
    private static final ArrayList<Map<String, Object>> scopes = new ArrayList<>();
    private static final Map<String, Klass> classes = new HashMap<>();

    public static void start(Body program) {
        int status = 0;
        try {
            push();
            define((Native) (self, args) -> print(args), "print");
            program.run();
        } catch (KppError | ArithmeticException e) {
            System.err.println("kpp: " + e.getMessage());
            status = 1;
        } catch (StackOverflowError e) {
            System.err.println("kpp: recursão profunda demais");
            status = 1;
        }
        System.out.flush();
        flushC();
        if (status != 0) System.exit(status);
    }

    public static int push() {
        scopes.add(new HashMap<>());
        return scopes.size() - 1;
    }

    public static void popTo(int depth) {
        while (scopes.size() > depth) scopes.remove(scopes.size() - 1);
    }

    public static Object define(Object v, String name) {
        scopes.get(scopes.size() - 1).put(name, v);
        return v;
    }

    private static Map<String, Object> visible(String name) {
        for (int i = scopes.size() - 1; i >= 0; i--)
            if (scopes.get(i).containsKey(name)) return scopes.get(i);
        return null;
    }

    public static Object lookup(String name) {
        var s = visible(name);
        if (s != null) return s.get(name);
        var c = classes.get(name);
        if (c == null) throw die("objeto ou tipo indefinido: " + name);
        return c;
    }

    public static Object assign(Object v, String name) {
        var s = visible(name);
        if (s == null) throw die("objeto indefinido: " + name);
        s.put(name, v);
        return v;
    }

    public static Object function(Body body, String[] params) { return new Func(body, params); }
    public static Object block(Body body) { return new Block(body); }

    public static Object klass(String name) {
        var c = new Klass(name);
        classes.put(name, c);
        return c;
    }

    public static void addMethod(Object c, String n, Object v) { ((Klass) c).methods.put(n, v); }
    public static void addField(Object c, String n, Object v) { ((Klass) c).fields.put(n, v); }
    public static void addStatic(Object c, String n, Object v) { ((Klass) c).statics.put(n, v); }

    private static Klass classOf(Object o) {
        return o instanceof Instance i ? i.cls : o instanceof Klass k ? k : null;
    }

    public static Object instance(Object o) { return new Instance(classOf(o)); }

    private static Object method(Object o, String name) {
        var c = classOf(o);
        var m = c == null ? null : c.methods.get(name);
        return m == null ? null : new Bound(m, o);
    }

    public static Object member(Object o, String name) {
        var m = method(o, name);
        if (m != null) return m;
        if (o instanceof Instance i && i.fields.containsKey(name)) return i.fields.get(name);
        if (o instanceof Klass k && k.fields.containsKey(name)) return k.fields.get(name);
        throw die("nem propriedade nem método: " + name);
    }

    public static Object staticMember(Object o, String name) {
        if (!(o instanceof Klass c)) throw die("'::' só funciona em tipos");
        if (c.methods.containsKey(name)) return new Static(c.methods.get(name), c);
        if (c.statics.containsKey(name)) return c.statics.get(name);
        throw die("nem propriedade nem método estático: " + name);
    }

    public static Object set(Object v, Object target, String name) {
        var fields = target instanceof Instance i ? i.fields
                : target instanceof Klass k ? k.fields : null;
        if (fields == null || !fields.containsKey(name)) throw die("propriedade inexistente: " + name);
        fields.put(name, v);
        return v;
    }

    /* self != null ocupa o primeiro parâmetro */
    private static Object invoke(Object fn, Object self, Object[] args) {
        if (fn instanceof Native n) return n.call(self, args);
        if (!(fn instanceof Func f)) throw die("não é uma função");
        var params = f.params();
        if (self == null && args.length < params.length) throw die("argumentos insuficientes");
        int depth = push();
        int first = 0;
        if (self != null && params.length > 0) define(self, params[first++]);
        for (int i = first; i < params.length && i - first < args.length; i++)
            define(args[i - first], params[i]);
        push();
        try {
            return f.body().run();
        } finally {
            popTo(depth);
        }
    }

    public static Object call(Object c, Object[] args) {
        if (c instanceof Func || c instanceof Native) return invoke(c, null, args);
        if (c instanceof Bound b) return invoke(b.fn(), b.self(), args);
        if (c instanceof Static s) {
            if (args.length > 0 && args[0] instanceof Instance i && i.cls == s.cls())
                return invoke(s.fn(), i, Arrays.copyOfRange(args, 1, args.length));
            return invoke(s.fn(), s.cls(), args);
        }
        if (c instanceof Block b) {
            int depth = push();
            try {
                return b.body().run();
            } finally {
                popTo(depth);
            }
        }
        if (c instanceof String name) return call(lookup(name), args);
        throw die("valor não é chamável");
    }

    /* mensagens: métodos do usuário primeiro, depois os tipos nativos */
    private static Object send(Object a, String sel, Object b) {
        var m = method(a, sel);
        if (m != null) return call(m, new Object[] { b });
        if (a instanceof Long x && b instanceof Long y) {
            switch (sel) {
                case "plus": return x + y;
                case "minus": return x - y;
                case "times": return x * y;
                case "div": return x / y;
                case "mod": return x % y;
                case "less_than": return x < y;
            }
        }
        if (a instanceof String x && b instanceof String y) {
            if (sel.equals("plus")) return x + y;
            if (sel.equals("less_than")) // ordem por bytes UTF-8, como strcmp
                return Arrays.compareUnsigned(utf8(x), utf8(y)) < 0;
        }
        throw die("mensagem não entendida: " + sel);
    }

    private static byte[] utf8(String s) { return s.getBytes(StandardCharsets.UTF_8); }

    public static boolean truthy(Object o) { return o != null && !Boolean.FALSE.equals(o); }

    private static boolean same(Object a, Object b) {
        var m = method(a, "equals");
        if (m != null) return truthy(call(m, new Object[] { b }));
        return a instanceof Long || a instanceof Boolean || a instanceof String ? a.equals(b) : a == b;
    }

    public static Object add(Object a, Object b) { return send(a, "plus", b); }
    public static Object sub(Object a, Object b) { return send(a, "minus", b); }
    public static Object mul(Object a, Object b) { return send(a, "times", b); }
    public static Object div(Object a, Object b) { return send(a, "div", b); }
    public static Object mod(Object a, Object b) { return send(a, "mod", b); }
    public static Object eq(Object a, Object b) { return same(a, b); }
    public static Object ne(Object a, Object b) { return !same(a, b); }
    public static Object lt(Object a, Object b) { return send(a, "less_than", b); }
    public static Object gt(Object a, Object b) { return send(b, "less_than", a); }
    public static Object le(Object a, Object b) { return !truthy(send(b, "less_than", a)); }
    public static Object ge(Object a, Object b) { return !truthy(send(a, "less_than", b)); }
    public static Object not(Object a) { return !truthy(a); }

    public static void arity(Object[] args, int want, String name) {
        if (args.length != want) throw die("número errado de argumentos para " + name);
    }

    private static Object print(Object[] args) {
        flushC();
        for (var a : args) {
            var text = utf8(a == null ? "null"
                    : a instanceof Long || a instanceof Boolean || a instanceof String
                            || a instanceof Double ? a.toString() : "<objeto>");
            System.out.write(text, 0, text.length);
        }
        System.out.write('\n');
        System.out.flush();
        return null;
    }

    /* ---------- FFI (java.lang.foreign) ---------- */

    public static Object struct(String name, String[] fields, String[] types) {
        var c = (Klass) klass(name);
        c.cFields = fields;
        c.cTypes = types;
        for (var f : fields) c.fields.put(f, null);
        return c;
    }

    private static MemoryLayout scalar(String type) {
        return switch (type) {
            case "bool" -> ValueLayout.JAVA_BOOLEAN;
            case "char", "uchar" -> ValueLayout.JAVA_BYTE;
            case "short", "ushort" -> ValueLayout.JAVA_SHORT;
            case "int", "uint" -> ValueLayout.JAVA_INT;
            case "long", "ulong" -> System.getProperty("os.name").startsWith("Windows")
                    ? ValueLayout.JAVA_INT : ValueLayout.JAVA_LONG;
            case "float" -> ValueLayout.JAVA_FLOAT;
            case "double" -> ValueLayout.JAVA_DOUBLE;
            case "pointer", "string" -> ValueLayout.ADDRESS;
            default -> throw die("tipo C desconhecido: " + type);
        };
    }

    private static MemoryLayout layout(String type) {
        var c = classes.get(type);
        if (c == null || c.cTypes == null) return scalar(type);
        var parts = new ArrayList<MemoryLayout>();
        long offset = 0, align = 1;
        for (int i = 0; i < c.cTypes.length; i++) {
            var l = scalar(c.cTypes[i]);
            long a = l.byteAlignment(), pad = (a - offset % a) % a;
            if (pad > 0) parts.add(MemoryLayout.paddingLayout(pad));
            parts.add(l.withName(c.cFields[i]));
            offset += pad + l.byteSize();
            align = Math.max(align, a);
        }
        if (offset % align != 0) parts.add(MemoryLayout.paddingLayout(align - offset % align));
        return MemoryLayout.structLayout(parts.toArray(new MemoryLayout[0]));
    }

    private static long number(Object v) {
        if (v instanceof Long n) return n;
        if (v instanceof Boolean b) return b ? 1 : 0;
        throw die("esperado int");
    }

    private static double real(Object v) { return v instanceof Double d ? d : (double) number(v); }

    private static Object toC(String type, Object v, Arena arena) {
        var c = classes.get(type);
        if (c != null && c.cTypes != null) {
            var layout = (StructLayout) layout(type);
            var seg = arena.allocate(layout.byteSize(), layout.byteAlignment());
            for (int i = 0; i < c.cFields.length; i++) {
                long at = layout.byteOffset(MemoryLayout.PathElement.groupElement(c.cFields[i]));
                write(seg, at, c.cTypes[i], member(v, c.cFields[i]), arena);
            }
            return seg;
        }
        return switch (type) {
            case "bool" -> number(v) != 0;
            case "char", "uchar" -> (byte) number(v);
            case "short", "ushort" -> (short) number(v);
            case "int", "uint" -> (int) number(v);
            case "long", "ulong" -> scalar(type).byteSize() == 4 ? (Object) (int) number(v)
                                                                : (Object) number(v);
            case "float" -> (float) real(v);
            case "double" -> real(v);
            default -> pointer(v, arena);
        };
    }

    private static MemorySegment pointer(Object v, Arena arena) {
        if (v == null) return MemorySegment.NULL;
        if (v instanceof MemorySegment m) return m;
        if (!(v instanceof String s)) throw die("esperado ponteiro");
        var data = utf8(s);
        var seg = arena.allocate(data.length + 1L, 1);
        MemorySegment.copy(data, 0, seg, ValueLayout.JAVA_BYTE, 0, data.length);
        seg.set(ValueLayout.JAVA_BYTE, data.length, (byte) 0);
        return seg;
    }

    private static void write(MemorySegment seg, long at, String type, Object v, Arena arena) {
        var x = toC(type, v, arena);
        if (x instanceof Boolean b) seg.set(ValueLayout.JAVA_BOOLEAN, at, b);
        else if (x instanceof Byte b) seg.set(ValueLayout.JAVA_BYTE, at, b);
        else if (x instanceof Short s) seg.set(ValueLayout.JAVA_SHORT, at, s);
        else if (x instanceof Integer i) seg.set(ValueLayout.JAVA_INT, at, i);
        else if (x instanceof Long l) seg.set(ValueLayout.JAVA_LONG, at, l);
        else if (x instanceof Float f) seg.set(ValueLayout.JAVA_FLOAT, at, f);
        else if (x instanceof Double d) seg.set(ValueLayout.JAVA_DOUBLE, at, d);
        else seg.set(ValueLayout.ADDRESS, at, (MemorySegment) x);
    }

    private static Object fromC(String type, Object x) {
        return switch (type) {
            case "void" -> null;
            case "bool" -> x;
            case "uchar" -> (long) Byte.toUnsignedInt((Byte) x);
            case "ushort" -> (long) Short.toUnsignedInt((Short) x);
            case "uint" -> Integer.toUnsignedLong((Integer) x);
            case "float", "double" -> ((Number) x).doubleValue();
            case "pointer" -> x;
            case "string" -> cString((MemorySegment) x);
            default -> ((Number) x).longValue();
        };
    }

    private static String cString(MemorySegment p) {
        if (p.address() == 0) return null;
        var all = p.reinterpret(Long.MAX_VALUE);
        long n = 0;
        while (all.get(ValueLayout.JAVA_BYTE, n) != 0) n++;
        return new String(all.asSlice(0, n).toArray(ValueLayout.JAVA_BYTE), StandardCharsets.UTF_8);
    }

    private static Object fromStruct(Klass c, MemorySegment seg) {
        var layout = (StructLayout) layout(c.name);
        var out = new Instance(c);
        for (int i = 0; i < c.cFields.length; i++) {
            long at = layout.byteOffset(MemoryLayout.PathElement.groupElement(c.cFields[i]));
            var l = scalar(c.cTypes[i]);
            Object x;
            if (l instanceof ValueLayout.OfBoolean v) x = seg.get(v, at);
            else if (l instanceof ValueLayout.OfByte v) x = seg.get(v, at);
            else if (l instanceof ValueLayout.OfShort v) x = seg.get(v, at);
            else if (l instanceof ValueLayout.OfInt v) x = seg.get(v, at);
            else if (l instanceof ValueLayout.OfLong v) x = seg.get(v, at);
            else if (l instanceof ValueLayout.OfFloat v) x = seg.get(v, at);
            else if (l instanceof ValueLayout.OfDouble v) x = seg.get(v, at);
            else x = seg.get(ValueLayout.ADDRESS, at);
            out.fields.put(c.cFields[i], fromC(c.cTypes[i], x));
        }
        return out;
    }

    public static Object extern(String name, String ret, String lib, String[] params) {
        var linker = Linker.nativeLinker();
        SymbolLookup lookup = lib.equals("c") || lib.equals("m") ? linker.defaultLookup()
                : SymbolLookup.libraryLookup(System.mapLibraryName(lib), Arena.global());
        var symbol = lookup.find(name).orElseThrow(() -> die("símbolo não encontrado: " + name));
        var layouts = Arrays.stream(params).map(Rt::layout).toArray(MemoryLayout[]::new);
        var descriptor = ret.equals("void") ? FunctionDescriptor.ofVoid(layouts)
                : FunctionDescriptor.of(layout(ret), layouts);
        MethodHandle handle = linker.downcallHandle(symbol, descriptor);
        var retClass = classes.get(ret);
        boolean isStruct = retClass != null && retClass.cTypes != null;

        return (Native) (self, args) -> {
            arity(args, params.length, name);
            try (var arena = Arena.ofConfined()) {
                var in = new ArrayList<Object>();
                if (isStruct) in.add((SegmentAllocator) arena);
                for (int i = 0; i < params.length; i++) in.add(toC(params[i], args[i], arena));
                System.out.flush();
                Object out = handle.invokeWithArguments(in);
                return isStruct ? fromStruct(retClass, (MemorySegment) out) : fromC(ret, out);
            } catch (RuntimeException | Error e) {
                throw e;
            } catch (Throwable t) {
                throw die("falha no FFI: " + t);
            }
        };
    }

    /* stdout do C tem buffer próprio */
    private static MethodHandle fflush;

    private static void flushC() {
        try {
            if (fflush == null) {
                var linker = Linker.nativeLinker();
                fflush = linker.downcallHandle(linker.defaultLookup().find("fflush").orElseThrow(),
                        FunctionDescriptor.of(ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
            }
            var ignored = (int) fflush.invokeExact(MemorySegment.NULL);
        } catch (Throwable t) {
            throw die("fflush: " + t);
        }
    }
}
