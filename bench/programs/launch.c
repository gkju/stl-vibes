// launch CPU REPEATS OUTPUT COMMAND...: runs a command pinned to a processor and prints
// wall seconds, user seconds, system seconds (all for one repeat), peak memory in KB, page faults, exit status, and how many other processors were busy.
// A small program of its own, because Linux counts the memory of the process that starts another one towards its peak.
#define _GNU_SOURCE
#define _DEFAULT_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static double busy(void) { // Seconds that all processors together spent on anything.
    FILE* f = fopen("/proc/stat", "r"); double u, n, s, i, w, q, r; if (!f || fscanf(f, "cpu %lf %lf %lf %lf %lf %lf %lf", &u, &n, &s, &i, &w, &q, &r) != 7) return 0;
    fclose(f); return (u + n + s + q + r) / sysconf(_SC_CLK_TCK);
}
int main(int argc, char** argv) {
    if (argc < 5) return 2;
    const int repeats = atoi(argv[2]); double wall = 0; long peak = 0; int bad = 0; struct rusage all = {0};
    cpu_set_t one; CPU_ZERO(&one); CPU_SET(atoi(argv[1]), &one);
    const double before = busy(), start = now();
    for (int k = 0; k < repeats; ++k) {
        const double t = now(); const pid_t child = vfork();
        if (!child) {
            sched_setaffinity(0, sizeof one, &one);
            const int out = open(argv[3], O_WRONLY | O_CREAT | O_TRUNC, 0644), in = open("/dev/null", O_RDWR);
            dup2(in, 0); dup2(out, 1); dup2(in, 2); execvp(argv[4], argv + 4); _exit(127);
        }
        int status; struct rusage r; wait4(child, &status, 0, &r); wall += now() - t;
        if (r.ru_maxrss > peak) peak = r.ru_maxrss;
        if (status) bad = status;
        timeradd(&all.ru_utime, &r.ru_utime, &all.ru_utime); timeradd(&all.ru_stime, &r.ru_stime, &all.ru_stime); all.ru_minflt += r.ru_minflt;
    }
    const double user = all.ru_utime.tv_sec + all.ru_utime.tv_usec * 1e-6, sys = all.ru_stime.tv_sec + all.ru_stime.tv_usec * 1e-6, span = now() - start;
    printf("%.6f %.6f %.6f %ld %ld %d %.2f\n", wall / repeats, user / repeats, sys / repeats, peak, all.ru_minflt / repeats, bad, span > 0 ? (busy() - before - user - sys) / span : 0);
}
