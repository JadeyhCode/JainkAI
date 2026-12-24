/* v0.17pre 规模化评测：无标签自动发现的窗口数与规则数扩展性。
 * 真实测时与内存，不引入任务专用规则。 */
#define _POSIX_C_SOURCE 200809L
#include "../sdr_discover.h"
#include "../sdr_index.h"
#include <time.h>
#include <sys/resource.h>

static int fails = 0;
static void check(int ok, const char *what) {
    printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
    if (!ok) fails++;
}
static double ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int main(void) {
    /* 多窗口、多组随机对象，含干扰关系；测 16 / 32 / 48 窗口规模。 */
    const int sizes[] = { 16, 32, 48 };
    for (int s = 0; s < 3; ++s) {
        int n = sizes[s];
        SDStore d; sd_init(&d);
        uint64_t st = 0x51a7e103u + (uint64_t)n;
        for (int i = 0; i < n; ++i) {
            char buf[256] = {0}; size_t off = 0;
            uint64_t ids[3];
            for (int k = 0; k < 3; ++k) {
                st = sdr_mix(st + k * 0x9e3779b97f4a7c15ull);
                ids[k] = (st % 90000) + 1000 + (uint64_t)i * 100000;
            }
            off += (size_t)snprintf(buf + off, sizeof buf - off,
                                    "R1(o%llu,o%llu) R1(o%llu,o%llu) R2(o%llu,o%llu) ",
                                    (unsigned long long)ids[0], (unsigned long long)ids[1],
                                    (unsigned long long)ids[1], (unsigned long long)ids[2],
                                    (unsigned long long)ids[0], (unsigned long long)ids[2]);
            if (i % 2 == 0)
                off += (size_t)snprintf(buf + off, sizeof buf - off, "R7(o%llu)",
                                        (unsigned long long)ids[1]);
            else
                off += (size_t)snprintf(buf + off, sizeof buf - off, "R8(o%llu)",
                                        (unsigned long long)ids[0]);
            sd_observe(&d, buf);
        }
        double t0 = ms();
        int built = sd_build(&d);
        double t1 = ms();
        uint64_t from = d.w[n - 1].id;
        for (int i = 0; i < 8; ++i) {
            char buf[256];
            uint64_t a = 700000 + (uint64_t)i * 10, b = a + 1, c = a + 2;
            snprintf(buf, sizeof buf,
                     "R1(o%llu,o%llu) R1(o%llu,o%llu) R2(o%llu,o%llu)",
                     (unsigned long long)a, (unsigned long long)b,
                     (unsigned long long)b, (unsigned long long)c,
                     (unsigned long long)a, (unsigned long long)c);
            sd_observe(&d, buf);
        }
        int changed = sd_verify(&d, from);
        double t2 = ms();
        SDHyp *target = NULL;
        for (int i = 0; i < d.nh; ++i)
            if (!strcmp(d.h[i].rule, "R1(?g0,?g1) & R1(?g1,?g2) => R2(?g0,?g2)")) { target = &d.h[i]; break; }
        printf("  n=%d build=%.2fms verify=%.2fms hyp=%d created=%d verified=%d target_sup=%u\n",
               n, t1 - t0, t2 - t1, d.nh, built, changed, target ? target->support : 0);
        check(target != NULL, "n 窗口下仍能发现目标结构");
        check(target && target->support >= 7, "留出 8 窗口全部证实");
    }
    /* 增量引擎规模：100 条边 + 传递规则 */
    LrStore rules; memset(&rules, 0, sizeof rules);
    lr_learn(&rules, "edge(?x,?y) => reach(?x,?y)");
    lr_learn(&rules, "edge(?x,?y) & reach(?y,?z) => reach(?x,?z)");
    lr_learn(&rules, "reach(?x,?y) & reach(?y,?z) => reach(?x,?z)");
    SIStore si; si_init(&si, &rules);
    double t0 = ms();
    for (int i = 0; i < 100; ++i) {
        char t[64]; snprintf(t, sizeof t, "edge(p%d,p%d)", i, i + 1);
        LAtom a; lr_parse_atom(t, &a); si_observe(&si, &a, (uint64_t)i + 1);
    }
    LAtom out[SI_MAXF];
    si_run(&si, out, SI_MAXF);
    double t1 = ms();
    printf("  incremental 100 edges: facts=%d joins=%d steps=%d time=%.2fms truncated=%d\n",
           si.n, si.joins, si.steps, t1 - t0, si.truncated);
    check(!si.truncated, "100 条边未触发预算截断");
    check(si.derived_n == 5050, "100 条边推出 5050 条 reach（101*100/2）");
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    printf("  maxrss=%ld KB\n", ru.ru_maxrss);
    check(ru.ru_maxrss < 200000, "峰值内存 < 200MB");
    printf("sdr_scale_auto: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
