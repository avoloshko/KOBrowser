/* traptrace.so: on SIGTRAP/SIGILL/SIGSEGV/SIGBUS/SIGABRT print pc, lr and the
 * frame-pointer chain (Thumb-2: r7 points at {saved r7, lr}) as
 * "object+offset", then die with the same signal. For targets without core
 * dumps, e.g.
 *   ld-linux-armhf.so.3 --preload ./traptrace.so --library-path lib bin/content_shell
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

static void where(const char *tag, unsigned long a) {
    Dl_info di;
    if (dladdr((void *)a, &di) && di.dli_fname) {
        fprintf(stderr, "traptrace: %-4s %08lx %s+0x%lx (%s)\n", tag, a, di.dli_fname,
                a - (unsigned long)di.dli_fbase, di.dli_sname ? di.dli_sname : "?");
    } else {
        fprintf(stderr, "traptrace: %-4s %08lx ?\n", tag, a);
    }
}

static void handler(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *uc = ctx;
    mcontext_t *m = &uc->uc_mcontext;
    fprintf(stderr, "traptrace: signal %d code %d addr %p\n", sig, si->si_code, si->si_addr);
    where("pc", m->arm_pc);
    unsigned long *sp = (unsigned long *)m->arm_sp;
    fprintf(stderr, "traptrace: sp %08lx: %08lx %08lx %08lx %08lx  r0-r3 %08lx %08lx %08lx %08lx\n", m->arm_sp,
            sp[0], sp[1], sp[2], sp[3], m->arm_r0, m->arm_r1, m->arm_r2, m->arm_r3);
    where("lr", m->arm_lr);
    unsigned long fp = m->arm_r7;
    for (int i = 0; i < 40 && fp && !(fp & 3); i++) {
        unsigned long *f = (unsigned long *)fp;
        unsigned long next = f[0], ret = f[1];
        if (!ret) break;
        where("ret", ret);
        if (next <= fp) break;
        fp = next;
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

__attribute__((constructor)) static void init(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    int sigs[] = { SIGTRAP, SIGILL, SIGSEGV, SIGBUS, SIGABRT };
    for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++) sigaction(sigs[i], &sa, NULL);
}
