/* runtime estilo Objective-C: todo valor é um KObject* e operações são mensagens */
#pragma once
#include <stddef.h>

typedef struct KObject KObject;
typedef KObject *(*KBody)(void);
typedef KObject *(*KNative)(int argc, KObject **argv);

void kpp_init(void);

KObject *kpp_null(void);
KObject *kpp_bool(int v);
KObject *kpp_int(long long v);
KObject *kpp_float(double v);
KObject *kpp_cstr(char const *v);
KObject *kpp_ptr(void *v);
long long kpp_as_int(KObject *o);
double kpp_as_float(KObject *o);
void *kpp_as_ptr(KObject *o);
int kpp_truthy(KObject *o);

KObject *kpp_function(KBody body, char const *const *params, int nparams);
KObject *kpp_block(KBody body);
KObject *kpp_native(KNative fn);

size_t kpp_push(void);
void kpp_pop_to(size_t depth);
void kpp_define(char const *name, KObject *v);
void kpp_assign(char const *name, KObject *v);
KObject *kpp_lookup(char const *name);

KObject *kpp_class(char const *name);
void kpp_add_method(KObject *cls, char const *name, KObject *fn);
void kpp_add_field(KObject *cls, char const *name, KObject *v);
void kpp_add_static(KObject *cls, char const *name, KObject *v);
KObject *kpp_instance(KObject *cls); /* usado pelo new gerado */

KObject *kpp_member(KObject *o, char const *name);
KObject *kpp_static(KObject *cls, char const *name);
void kpp_set(KObject *o, char const *name, KObject *v);
KObject *kpp_call(KObject *callee, int argc, KObject **argv);
KObject *kpp_send1(KObject *self, char const *sel, KObject *arg);
int kpp_equals(KObject *a, KObject *b);
void kpp_arity(int got, int want, char const *name);
