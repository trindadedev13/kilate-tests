#include "kpp_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum
{
    NIL,
    BOOL,
    INT,
    FLOAT,
    STR,
    PTR,
    FUNC,
    BLOCK,
    NATIVE,
    METHOD,
    CLASS,
    INSTANCE
} Kind;

typedef struct Slot
{
    char const *name;
    KObject *val;
    struct Slot *next;
} Slot;

struct KObject
{
    Kind kind;
    long long i;
    double f;
    char const *s; /* string ou nome da classe */
    void *p;
    KBody body;
    KNative native;
    char const *const *params;
    int nparams;
    KObject *self, *fn, *cls; /* método ligado / classe da instância */
    Slot *fields, *statics, *methods;
};

static void panic(char const *msg, char const *arg)
{
    fprintf(stderr, "kpp: %s %s\n", msg, arg);
    exit(1);
}

/* sem GC: a memória só é liberada quando o processo termina */
static void *alloc(size_t n)
{
    void *p = calloc(1, n);
    if (!p)
        panic("sem memória", "");
    return p;
}

static KObject *make(Kind k)
{
    KObject *o = alloc(sizeof *o);
    o->kind = k;
    return o;
}

static Slot *find(Slot *s, char const *name)
{
    while (s && strcmp(s->name, name))
        s = s->next;
    return s;
}

static void put(Slot **list, char const *name, KObject *v)
{
    Slot *s = find(*list, name);
    if (!s)
    {
        s = alloc(sizeof *s);
        s->name = name;
        s->next = *list;
        *list = s;
    }
    s->val = v;
}

KObject *kpp_null(void)
{
    static KObject n = {0};
    return &n;
}
KObject *kpp_bool(int v)
{
    KObject *o = make(BOOL);
    o->i = !!v;
    return o;
}
KObject *kpp_int(long long v)
{
    KObject *o = make(INT);
    o->i = v;
    return o;
}
KObject *kpp_float(double v)
{
    KObject *o = make(FLOAT);
    o->f = v;
    return o;
}
KObject *kpp_ptr(void *v)
{
    KObject *o = make(PTR);
    o->p = v;
    return o;
}

KObject *kpp_cstr(char const *v)
{
    if (!v)
        return kpp_null();
    size_t n = strlen(v) + 1;
    KObject *o = make(STR);
    o->s = memcpy(alloc(n), v, n);
    return o;
}

long long kpp_as_int(KObject *o)
{
    if (o->kind != INT && o->kind != BOOL)
        panic("esperado int", "");
    return o->i;
}

double kpp_as_float(KObject *o)
{
    return o->kind == FLOAT ? o->f : (double)kpp_as_int(o);
}

void *kpp_as_ptr(KObject *o)
{
    if (o->kind == STR)
        return (void *)o->s;
    if (o->kind == PTR)
        return o->p;
    if (o->kind != NIL)
        panic("esperado ponteiro", "");
    return NULL;
}

int kpp_truthy(KObject *o)
{
    return o->kind == NIL ? 0 : o->kind == BOOL ? (int)o->i : 1;
}

KObject *kpp_function(KBody body, char const *const *params, int n)
{
    KObject *o = make(FUNC);
    o->body = body, o->params = params, o->nparams = n;
    return o;
}

KObject *kpp_block(KBody body)
{
    KObject *o = make(BLOCK);
    o->body = body;
    return o;
}
KObject *kpp_native(KNative fn)
{
    KObject *o = make(NATIVE);
    o->native = fn;
    return o;
}

/* escopo dinâmico, igual ao m_scopes do interpretador */
static Slot **scopes;
static size_t depth, capacity;

size_t kpp_push(void)
{
    if (depth == capacity)
    {
        capacity = capacity ? capacity * 2 : 64;
        scopes = realloc(scopes, capacity * sizeof *scopes);
        if (!scopes)
            panic("sem memória", "");
    }
    scopes[depth] = NULL;
    return depth++;
}

void kpp_pop_to(size_t d)
{
    depth = d;
}
void kpp_define(char const *name, KObject *v)
{
    put(&scopes[depth - 1], name, v);
}

static Slot *visible(char const *name)
{
    for (size_t i = depth; i-- > 0;)
    {
        Slot *s = find(scopes[i], name);
        if (s)
            return s;
    }
    return NULL;
}

static Slot *classes;

KObject *kpp_lookup(char const *name)
{
    Slot *s = visible(name);
    if (!s)
        s = find(classes, name);
    if (!s)
        panic("objeto ou tipo indefinido:", name);
    return s->val;
}

void kpp_assign(char const *name, KObject *v)
{
    Slot *s = visible(name);
    if (!s)
        panic("objeto indefinido:", name);
    s->val = v;
}

KObject *kpp_class(char const *name)
{
    KObject *c = make(CLASS);
    c->s = name;
    put(&classes, name, c);
    return c;
}

void kpp_add_method(KObject *c, char const *n, KObject *fn)
{
    put(&c->methods, n, fn);
}
void kpp_add_field(KObject *c, char const *n, KObject *v)
{
    put(&c->fields, n, v);
}
void kpp_add_static(KObject *c, char const *n, KObject *v)
{
    put(&c->statics, n, v);
}

static KObject *bound(KObject *fn, KObject *self, Kind kind)
{
    KObject *m = make(kind);
    m->fn = fn, m->self = self;
    return m;
}

/* self != NULL: ocupa o primeiro parâmetro */
static KObject *invoke(KObject *fn, KObject *self, int argc, KObject **argv)
{
    if (fn->kind == NATIVE)
        return fn->native(argc, argv);
    if (fn->kind != FUNC)
        panic("não é uma função", "");
    if (!self && argc < fn->nparams)
        panic("argumentos insuficientes", "");

    size_t d = kpp_push();
    int first = 0;
    if (self && fn->nparams > 0)
        kpp_define(fn->params[first++], self);
    for (int i = first; i < fn->nparams && i - first < argc; i++)
        kpp_define(fn->params[i], argv[i - first]);

    kpp_push();
    KObject *r = fn->body();
    kpp_pop_to(d);
    return r;
}

KObject *kpp_instance(KObject *cls)
{
    KObject *o = make(INSTANCE);
    o->cls = cls;
    for (Slot *s = cls->fields; s; s = s->next)
        put(&o->fields, s->name, s->val);
    return o;
}

KObject *kpp_call(KObject *c, int argc, KObject **argv)
{
    switch (c->kind)
    {
    case FUNC:
    case NATIVE:
        return invoke(c, NULL, argc, argv);
    case METHOD:
        return invoke(c->fn, c->self, argc, argv);
    case CLASS:
    { /* Tipo::metodo (METHOD estático usa c->cls) */
        if (!c->fn)
            panic("tipo não é chamável:", c->s);
        if (argc > 0 && argv[0]->kind == INSTANCE && argv[0]->cls == c->cls)
            return invoke(c->fn, argv[0], argc - 1, argv + 1);
        return invoke(c->fn, c->cls, argc, argv);
    }
    case BLOCK:
    {
        size_t d = kpp_push();
        KObject *r = c->body();
        kpp_pop_to(d);
        return r;
    }
    case STR:
        return kpp_call(kpp_lookup(c->s), argc, argv);
    default:
        panic("valor não é chamável", "");
        return NULL;
    }
}

static KObject *method_of(KObject *o, char const *name)
{
    KObject *cls = o->kind == INSTANCE ? o->cls : o->kind == CLASS ? o : NULL;
    if (!cls)
        return NULL;
    Slot *m = find(cls->methods, name);
    return m ? bound(m->val, o, METHOD) : NULL;
}

KObject *kpp_member(KObject *o, char const *name)
{
    KObject *m = method_of(o, name);
    if (m)
        return m;
    Slot *s = find(o->fields, name);
    if (!s)
        panic("nem propriedade nem método:", name);
    return s->val;
}

KObject *kpp_static(KObject *c, char const *name)
{
    if (c->kind != CLASS)
        panic("'::' só funciona em tipos", "");
    Slot *m = find(c->methods, name);
    if (m)
    {
        KObject *w = make(CLASS);
        w->fn = m->val, w->cls = c, w->s = name;
        return w;
    }
    Slot *s = find(c->statics, name);
    if (!s)
        panic("nem propriedade nem método estático:", name);
    return s->val;
}

void kpp_set(KObject *o, char const *name, KObject *v)
{
    Slot *s = find(o->fields, name);
    if (!s)
        panic("propriedade inexistente:", name);
    s->val = v;
}

/* mensagens dos tipos nativos */
static KObject *primitive(KObject *a, char const *sel, KObject *b)
{
    if (a->kind == INT && b->kind == INT)
    {
        unsigned long long x = a->i, y = b->i; /* overflow sem UB */
        if (!strcmp(sel, "plus"))
            return kpp_int((long long)(x + y));
        if (!strcmp(sel, "minus"))
            return kpp_int((long long)(x - y));
        if (!strcmp(sel, "times"))
            return kpp_int((long long)(x * y));
        if (!strcmp(sel, "less_than"))
            return kpp_bool(a->i < b->i);
        if (!strcmp(sel, "div") || !strcmp(sel, "mod"))
        {
            if (!b->i)
                panic("divisão por zero", "");
            if (b->i == -1)
                return kpp_int(*sel == 'd' ? (long long)(0 - x) : 0);
            return kpp_int(*sel == 'd' ? a->i / b->i : a->i % b->i);
        }
    }
    if (a->kind == STR && b->kind == STR)
    {
        if (!strcmp(sel, "less_than"))
            return kpp_bool(strcmp(a->s, b->s) < 0);
        if (!strcmp(sel, "plus"))
        {
            char *s = alloc(strlen(a->s) + strlen(b->s) + 1);
            KObject *o = make(STR);
            o->s = strcat(strcpy(s, a->s), b->s);
            return o;
        }
    }
    panic("mensagem não entendida:", sel);
    return NULL;
}

KObject *kpp_send1(KObject *self, char const *sel, KObject *arg)
{
    KObject *m = method_of(self, sel);
    if (m)
        return kpp_call(m, 1, &arg);
    return primitive(self, sel, arg);
}

int kpp_equals(KObject *a, KObject *b)
{
    KObject *m = method_of(a, "equals");
    if (m)
        return kpp_truthy(kpp_call(m, 1, &b));
    if (a->kind != b->kind)
        return 0;
    if (a->kind == INT || a->kind == BOOL)
        return a->i == b->i;
    if (a->kind == STR)
        return !strcmp(a->s, b->s);
    return a == b;
}

void kpp_arity(int got, int want, char const *name)
{
    if (got != want)
        panic("número errado de argumentos para", name);
}

static KObject *print(int argc, KObject **argv)
{
    for (int i = 0; i < argc; i++)
    {
        KObject *o = argv[i];
        switch (o->kind)
        {
        case NIL:
            printf("null");
            break;
        case BOOL:
            printf(o->i ? "true" : "false");
            break;
        case INT:
            printf("%lld", o->i);
            break;
        case FLOAT:
            printf("%g", o->f);
            break;
        case STR:
            printf("%s", o->s);
            break;
        default:
            printf("<objeto>");
        }
    }
    printf("\n");
    return kpp_null();
}

void kpp_init(void)
{
    kpp_push();
    kpp_define("print", kpp_native(print));
}
