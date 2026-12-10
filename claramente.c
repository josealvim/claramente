/*
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * claramente — ISP connectivity monitor daemon
 *
 * Pings a target IPv4 address once per minute and logs the result
 * (up/down + round-trip time) to an append-only plain text file.
 *
 * Usage:
 *   claramente [--log <path>] [--target <ip>] [--timeout <seconds>]
 *
 * Defaults:
 *   --log     ~/.claramente/log.txt
 *   --target  1.1.1.1
 *   --timeout 5
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <time.h>
#include <errno.h>
#include <limits.h>

/* ------------------------------------------------------------------ */
/*  Globals                                                           */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t g_shutdown = 0;

/* ------------------------------------------------------------------ */
/*  Signal handling                                                   */
/* ------------------------------------------------------------------ */

static void handle_signal(int sig)
{
    (void)sig;
    g_shutdown = 1;
}

/* ------------------------------------------------------------------ */
/*  Utility: expand "~" in a path                                     */
/* ------------------------------------------------------------------ */

static void expand_tilde(const char *in, char *out, size_t out_size)
{
    if (in[0] == '~' && in[1] == '/' && in[2] != '\0') {
        const char *home = getenv("HOME");
        if (!home)
            home = "/root";
        snprintf(out, out_size, "%s/%s", home, in + 2);
    } else {
        strncpy(out, in, out_size - 1);
        out[out_size - 1] = '\0';
    }
}

/* ------------------------------------------------------------------ */
/*  Utility: ensure a directory exists                                */
/* ------------------------------------------------------------------ */

static int ensure_dir(const char *path)
{
    char *dir = strdup(path);
    if (!dir)
        return -1;

    /* Find last '/' to isolate directory component */
    char *last_slash = strrchr(dir, '/');
    if (last_slash)
        *last_slash = '\0';

    int rc = 0;
    if (strlen(dir) > 0) {
        /* mkdir -p style: walk path creating components */
        char *p = dir;
        while (*p == '/')
            p++;
        while (*p) {
            if (*p == '/') {
                *p = '\0';
                if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
                    rc = -1;
                    break;
                }
                *p = '/';
            }
            p++;
        }
        /* Create final component */
        if (rc == 0) {
            if (mkdir(dir, 0755) != 0 && errno != EEXIST)
                rc = -1;
        }
    }

    free(dir);
    return rc;
}

/* ------------------------------------------------------------------ */
/*  Ping & log a single check                                         */
/* ------------------------------------------------------------------ */

static int do_check(const char *target, int timeout, FILE *logfp)
{
    /*
     * Build command:
     *   ping -c 1 -W <timeout> <target>
     *
     * We capture stdout to parse RTT. stderr is discarded.
     */
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "ping -c 1 -W %d %s 2>/dev/null", timeout, target);

    /*
     * Time stamp: use local time + timezone offset
     */
    struct timeval tv;
    gettimeofday(&tv, NULL);

    struct tm *tm_info = localtime(&tv.tv_sec);
    int year  = tm_info->tm_year + 1900;
    int month = tm_info->tm_mon  + 1;
    int day   = tm_info->tm_mday;
    int hour  = tm_info->tm_hour;
    int min   = tm_info->tm_min;

    /*
     * Compute local timezone offset.
     * mktime() interprets its argument as local time. By passing the UTC
     * struct (from gmtime) to mktime, it applies the local timezone,
     * giving us utc_val + offset. Subtracting the original UTC time_t
     * yields the offset in seconds.
     */
    struct tm tm_utc;
    {
        struct tm *tmp = gmtime(&tv.tv_sec);
        tm_utc = *tmp;
    }
    long offset_sec = (long)tv.tv_sec - (long)mktime(&tm_utc);
    long offset_abs = labs(offset_sec);
    int  offset_hr  = (int)(offset_abs / 3600);
    int  offset_mn  = (int)((offset_abs % 3600) / 60);
    char offset_sign = (offset_sec >= 0) ? '+' : '-';

    /*
     * Fork + exec ping, capture stdout via pipe
     */
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        fprintf(stderr, "claramente: pipe() failed: %s\n", strerror(errno));
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "claramente: fork() failed: %s\n", strerror(errno));
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        /* Child */
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        close(pipefd[1]);
        execl("/bin/sh", "sh", "-c", cmd, (void *)NULL);
        _exit(127);
    }

    /* Parent */
    close(pipefd[1]);

    /* Read stdout into buffer */
    char buf[4096];
    size_t buflen = 0;
    ssize_t nread;
    while ((nread = read(pipefd[0], buf + buflen, sizeof(buf) - buflen)) > 0) {
        buflen += (size_t)nread;
        if (buflen >= sizeof(buf) - 1)
            break;
    }
    buf[buflen] = '\0';
    close(pipefd[0]);

    /* Wait for child */
    int status;
    waitpid(pid, &status, 0);
    int ping_ok = (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 1 : 0;

    /*
     * Parse RTT from ping output
     * Typical line: "64 bytes from 8.8.8.8: seq=0 ttl=115 time=12.345 ms"
     */
    float rtt = -1.0f;
    if (ping_ok) {
        char *time_tok = strstr(buf, "time=");
        if (time_tok) {
            sscanf(time_tok, "time=%f", &rtt);
        }
    }

    /*
     * Write log line
     * Format: YYYY-MM-DDTHH:MM+HH:MM status [RTTms]
     */
    fprintf(logfp, "%04d-%02d-%02dT%02d:%02d%c%02d:%02d",
            year, month, day, hour, min,
            offset_sign, offset_hr, offset_mn);

    if (ping_ok) {
        fprintf(logfp, " up %.2fms", rtt);
    } else {
        fprintf(logfp, " down");
    }
    fprintf(logfp, "\n");
    fflush(logfp);

    return 0;
}

/* ------------------------------------------------------------------ */
/*  Sleep until the next clock minute (with signal interrupt)         */
/* ------------------------------------------------------------------ */

static void sleep_to_next_minute(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);

    int elapsed = (int)(tv.tv_sec % 60);
    int sleep_sec = 60 - elapsed;

    /*
     * Use sigtimedwait-safe approach: loop with small sleep intervals
     * so we can respond to signals promptly.
     */
    struct timespec ts;
    while (sleep_sec > 0 && !g_shutdown) {
        int wait = (sleep_sec > 1) ? 1 : sleep_sec;
        ts.tv_sec  = (time_t)wait;
        ts.tv_nsec = 0;
        /*
         * Use nanosleep so we can break out on signals.
         * On signal, nanosleep returns EINTR.
         */
        if (nanosleep(&ts, &ts) != 0 && errno != EINTR)
            break;
        sleep_sec -= (int)ts.tv_sec;
    }
}

/* ------------------------------------------------------------------ */
/*  Print usage                                                       */
/* ------------------------------------------------------------------ */

static void usage(const char *prog)
{
    fprintf(stderr,
            "Usage: %s [OPTIONS]\n"
            "\n"
            "Options:\n"
            "  --log PATH       Log file path (default: ~/.claramente/log.txt)\n"
            "  --target IP      Ping target IP (default: 1.1.1.1)\n"
            "  --timeout SECS   Ping timeout in seconds (default: 5)\n"
            "  --help           Show this help\n"
            "\n", prog);
}

/* ------------------------------------------------------------------ */
/*  main                                                              */
/* ------------------------------------------------------------------ */

int main(int argc, char *argv[])
{
    /* Default config */
    char *log_path   = NULL;  /* resolved later */
    char  target[64]  = "1.1.1.1";
    int   timeout     = 5;

    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--log") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "claramente: --log requires an argument\n");
                return 1;
            }
            log_path = argv[i];
        } else if (strcmp(argv[i], "--target") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "claramente: --target requires an argument\n");
                return 1;
            }
            strncpy(target, argv[i], sizeof(target) - 1);
        } else if (strcmp(argv[i], "--timeout") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "claramente: --timeout requires an argument\n");
                return 1;
            }
            timeout = atoi(argv[i]);
            if (timeout <= 0) {
                fprintf(stderr, "claramente: --timeout must be > 0\n");
                return 1;
            }
        } else {
            fprintf(stderr, "claramente: unknown option '%s'\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    /* Resolve log path */
    char log_path_resolved[PATH_MAX];
    if (log_path) {
        expand_tilde(log_path, log_path_resolved, sizeof(log_path_resolved));
    } else {
        expand_tilde("~/.claramente/log.txt", log_path_resolved, sizeof(log_path_resolved));
    }

    /* Ensure log directory exists */
    if (ensure_dir(log_path_resolved) != 0) {
        fprintf(stderr,
                "claramente: failed to create log directory '%s'\n",
                log_path_resolved);
        return 1;
    }

    /* Open log file (append mode) */
    FILE *logfp = fopen(log_path_resolved, "a");
    if (!logfp) {
        fprintf(stderr,
                "claramente: failed to open log file '%s': %s\n",
                log_path_resolved, strerror(errno));
        return 1;
    }
    /* Line buffering for the log file */
    setvbuf(logfp, NULL, _IOLBF, 0);

    /* Install signal handlers */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags   = 0;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT,  &sa, NULL);

    fprintf(stderr,
            "claramente: started (target=%s timeout=%ds log=%s)\n",
            target, timeout, log_path_resolved);

    /* Main daemon loop */
    while (!g_shutdown) {
        /* Perform check */
        if (do_check(target, timeout, logfp) != 0) {
            fprintf(stderr, "claramente: ping check failed\n");
        }

        /* Sleep until next minute */
        sleep_to_next_minute();
    }

    fprintf(stderr, "claramente: shutting down\n");
    fclose(logfp);
    return 0;
}