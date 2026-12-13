/* BTOS — bascule entre deux piles d'exécution, pour suspendre une fonction JavaScript au milieu
 * (générateurs, « await ») et la reprendre plus tard. Inclus par js.c seulement. */
#pragma once

/* range les registres à préserver et le pointeur de pile dans *ici, puis reprend la pile « la » */
extern void js_bascule(void **ici, void *la);

#if defined(__x86_64__)                              /* essais sur PC */
__asm__(".text\n.globl js_bascule\njs_bascule:\n"
        "pushq %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n"
        "movq %rsp, (%rdi)\n movq %rsi, %rsp\n"
        "popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n ret\n");
#define JS_REGISTRES 6
#else
__asm__(".text\n.globl js_bascule\njs_bascule:\n"
        "movl 4(%esp), %eax\n movl 8(%esp), %edx\n"
        "pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n"
        "movl %esp, (%eax)\n movl %edx, %esp\n"
        "popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n");
#define JS_REGISTRES 4
#endif

/* prépare une pile vierge : la première bascule vers elle entre dans f (qui ne doit jamais revenir) */
static inline void *js_pile_neuve(void *base, size_t taille, void (*f)(void)) {
#ifdef __SANITIZE_ADDRESS__                          /* le détecteur se souvient de l'ancien occupant de la pile */
    extern void __asan_unpoison_memory_region(void const volatile *, size_t);
    __asan_unpoison_memory_region(base, taille);
#endif
    void **p = (void **)(((uintptr_t)base + taille) & ~(uintptr_t)15);
    *--p = 0;                                        /* adresse de retour fictive */
    *--p = (void *)f;
    for (int i = 0; i < JS_REGISTRES; i++) *--p = 0;
    return p;
}
