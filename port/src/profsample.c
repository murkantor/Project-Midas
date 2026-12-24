/**
 * profsample.c - GE_PROFSAMPLE=<file>: a sampling CPU profile of this process
 * (Linux only; Murk 2026-11-20: "we're CPU bound, could we optimize it" - the
 * dedicated server's breakdown, measured before anything is changed).
 *
 * SIGPROF every 1 ms of CPU time (ITIMER_PROF: only while the process runs);
 * each sample keeps the interrupted address and its callers (backtrace).
 * At exit the samples go to <file>: line 1 "base <hex>" (the executable's load
 * address), then one line per sample, addresses in hex, leaf first. Symbolize
 * offline (addr2line -f -e ProjectMidas, address - base). Off - nothing at all -
 * unless the variable is set. Not async-signal-perfect (backtrace), which is
 * fine for a measurement run.
 */
#if defined(__linux__) && !defined(_WIN32)
#define _GNU_SOURCE
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <ucontext.h>

#define PS_DEPTH 24
#define PS_MAX   400000

static void **s_PsBuf;          /* PS_MAX x (1 + PS_DEPTH): [0] = frame count */
static volatile long s_PsN;
static char s_PsPath[512];

static void psHandler(int sig, siginfo_t *si, void *ctx)
{
	void *b[PS_DEPTH + 4];
	const ucontext_t *uc = (const ucontext_t *)ctx;
	void *leaf;
	long n = s_PsN;
	int k, i, j;
	(void)sig;
	(void)si;
	if (s_PsBuf == NULL || n >= PS_MAX) {
		return;
	}
#if defined(__x86_64__)
	leaf = (void *)uc->uc_mcontext.gregs[REG_RIP];
#else
	leaf = NULL;
#endif
	k = backtrace(b, PS_DEPTH + 4);
	/* the frames past the signal trampoline: from the interrupted address on */
	for (i = 0; i < k && b[i] != leaf; i++) {
	}
	if (i >= k) {
		i = (k > 2) ? 2 : 0;   /* not found: skip the handler and the trampoline */
	}
	{
		void **row = &s_PsBuf[n * (1 + PS_DEPTH)];
		row[1] = leaf;
		for (j = 1; j < PS_DEPTH && i + j < k; j++) {
			row[1 + j] = b[i + j];
		}
		row[0] = (void *)(long)j;
	}
	s_PsN = n + 1;
}

static void psWrite(void)
{
	FILE *f;
	Dl_info di;
	long n, s;
	if (s_PsBuf == NULL || (f = fopen(s_PsPath, "w")) == NULL) {
		return;
	}
	memset(&di, 0, sizeof(di));
	dladdr((void *)psWrite, &di);
	fprintf(f, "base %lx\n", (unsigned long)di.dli_fbase);
	n = s_PsN;
	for (s = 0; s < n; s++) {
		void **row = &s_PsBuf[s * (1 + PS_DEPTH)];
		const long m = (long)row[0];
		long j;
		for (j = 0; j < m; j++) {
			fprintf(f, "%s%lx", j ? " " : "", (unsigned long)row[1 + j]);
		}
		fputc('\n', f);
	}
	fclose(f);
	fprintf(stderr, "ge: profsample: %ld samples to %s\n", n, s_PsPath);
}

__attribute__((constructor)) static void psInit(void)
{
	const char *e = getenv("GE_PROFSAMPLE");
	struct sigaction sa;
	struct itimerval it;
	void *warm[4];
	if (e == NULL || e[0] == '\0') {
		return;
	}
	snprintf(s_PsPath, sizeof(s_PsPath), "%s", e);
	s_PsBuf = (void **)calloc((size_t)PS_MAX * (1 + PS_DEPTH), sizeof(void *));
	if (s_PsBuf == NULL) {
		return;
	}
	backtrace(warm, 4);   /* loads the unwinder now, not inside the first signal */
	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = psHandler;
	sa.sa_flags = SA_SIGINFO | SA_RESTART;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGPROF, &sa, NULL);
	it.it_interval.tv_sec = 0;
	it.it_interval.tv_usec = 1000;
	it.it_value = it.it_interval;
	setitimer(ITIMER_PROF, &it, NULL);
	atexit(psWrite);
}
#endif
