/*
 * Strand Native DAG Pipeline Orchestrator (strand_dag.c)
 *
 * Pure C11, zero third-party dependencies, GCC & MSVC compatible:
 *   - Directed Acyclic Graph task registration with dependencies & retries
 *   - Kahn's topological sort & cycle detection
 *   - True multi-threaded parallel worker execution (Win32 / POSIX)
 *   - Automatic exponential-ish retry backoff & upstream failure propagation (SKIPPED)
 *   - Thread-safe shared pipeline context (d.set / d.get / d.has) & execution logs
 *   - Structured execution report table (task, status, attempts, duration_ms, deps, worker)
 */

#include "strand_rt.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef CRITICAL_SECTION DagMutex;
static void dag_mutex_init(DagMutex *m) { InitializeCriticalSection(m); }
static void dag_mutex_lock(DagMutex *m) { EnterCriticalSection(m); }
static void dag_mutex_unlock(DagMutex *m) { LeaveCriticalSection(m); }
static void dag_mutex_destroy(DagMutex *m) { DeleteCriticalSection(m); }
static void dag_sleep_ms(int64_t ms) { if (ms > 0) Sleep((DWORD)ms); }
#else
#include <pthread.h>
#include <unistd.h>
typedef pthread_mutex_t DagMutex;
static void dag_mutex_init(DagMutex *m) { pthread_mutex_init(m, NULL); }
static void dag_mutex_lock(DagMutex *m) { pthread_mutex_lock(m); }
static void dag_mutex_unlock(DagMutex *m) { pthread_mutex_unlock(m); }
static void dag_mutex_destroy(DagMutex *m) { pthread_mutex_destroy(m); }
static void dag_sleep_ms(int64_t ms) { if (ms > 0) usleep((useconds_t)(ms * 1000)); }
#endif

static const char *dag_cstr(const char *s) { return s ? s : ""; }

static char *dag_text_new(const char *data, int64_t len) {
    if (len < 0) len = 0;
    char *out = (char *)strand_data_new(len + 1, 1);
    if (!out) return NULL;
    if (data && len > 0) memcpy(out, data, (size_t)len);
    out[len] = '\0';
    strand_data_set_len(out, len);
    return out;
}

static char *dag_text_dup(const char *s) {
    s = dag_cstr(s);
    return dag_text_new(s, (int64_t)strlen(s));
}

static char *dag_c_strdup(const char *s) {
    s = dag_cstr(s);
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

enum {
    DAG_PENDING = 0,
    DAG_RUNNING = 1,
    DAG_SUCCESS = 2,
    DAG_FAILED = 3,
    DAG_SKIPPED = 4
};

static const char *dag_status_name(int st) {
    switch (st) {
        case DAG_PENDING: return "PENDING";
        case DAG_RUNNING: return "RUNNING";
        case DAG_SUCCESS: return "SUCCESS";
        case DAG_FAILED: return "FAILED";
        case DAG_SKIPPED: return "SKIPPED";
        default: return "UNKNOWN";
    }
}

typedef struct {
    char *id;
    StrandDagFn fn;
    char *deps_csv;
    char **dep_names;
    int ndep_names;
    int *dep_idx;
    int ndeps;
    int max_retries;
    int status;
    int attempts;
    double duration_ms;
    int worker_id;
} DagTask;

typedef struct {
    char *key;
    char *val;
} DagKv;

typedef struct {
    char *name;
    DagTask *tasks;
    int ntasks;
    int cap_tasks;
    int64_t retry_delay_ms;

    DagKv *kvs;
    int nkvs;
    int cap_kvs;

    char **logs;
    int nlogs;
    int cap_logs;

    double total_ms;
    int last_workers;
    DagMutex mu;
} StrandDag;

static void dag_log_unlocked(StrandDag *d, const char *msg) {
    if (!d || !msg) return;
    if (d->nlogs >= d->cap_logs) {
        int cap = d->cap_logs ? d->cap_logs * 2 : 32;
        char **nl = (char **)realloc(d->logs, (size_t)cap * sizeof(char *));
        if (!nl) return;
        d->logs = nl;
        d->cap_logs = cap;
    }
    d->logs[d->nlogs++] = dag_c_strdup(msg);
}

static int dag_find_task(const StrandDag *d, const char *id) {
    if (!d || !id) return -1;
    for (int i = 0; i < d->ntasks; i++) {
        if (strcmp(d->tasks[i].id, id) == 0) return i;
    }
    return -1;
}

static void dag_resolve_deps(StrandDag *d) {
    for (int i = 0; i < d->ntasks; i++) {
        DagTask *t = &d->tasks[i];
        free(t->dep_idx);
        t->dep_idx = NULL;
        t->ndeps = 0;
        if (t->ndep_names > 0) {
            t->dep_idx = (int *)malloc((size_t)t->ndep_names * sizeof(int));
            for (int k = 0; k < t->ndep_names; k++) {
                int idx = dag_find_task(d, t->dep_names[k]);
                if (idx >= 0) t->dep_idx[t->ndeps++] = idx;
            }
        }
    }
}

void *strand_dag_new(const char *name) {
    StrandDag *d = (StrandDag *)calloc(1, sizeof(StrandDag));
    if (!d) return NULL;
    d->name = dag_c_strdup(name && *name ? name : "pipeline");
    d->retry_delay_ms = 10;
    dag_mutex_init(&d->mu);
    return d;
}

void strand_dag_task(void *dag_ptr, const char *id, StrandDagFn fn, const char *deps_csv, int64_t retries) {
    if (!dag_ptr || !id || !*id || !fn) return;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);

    if (d->ntasks >= d->cap_tasks) {
        int cap = d->cap_tasks ? d->cap_tasks * 2 : 16;
        DagTask *nt = (DagTask *)realloc(d->tasks, (size_t)cap * sizeof(DagTask));
        if (!nt) { dag_mutex_unlock(&d->mu); return; }
        d->tasks = nt;
        d->cap_tasks = cap;
    }

    DagTask *t = &d->tasks[d->ntasks++];
    memset(t, 0, sizeof(*t));
    t->id = dag_c_strdup(id);
    t->fn = fn;
    t->deps_csv = dag_c_strdup(deps_csv ? deps_csv : "");
    t->max_retries = (retries > 0) ? (int)retries : 0;
    t->status = DAG_PENDING;

    /* Parse comma-separated dependency names */
    const char *p = t->deps_csv;
    int cap_d = 0;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        const char *st = p;
        while (*p && *p != ',') p++;
        const char *en = p;
        while (en > st && isspace((unsigned char)en[-1])) en--;
        if (en > st) {
            if (t->ndep_names >= cap_d) {
                cap_d = cap_d ? cap_d * 2 : 4;
                char **nd = (char **)realloc(t->dep_names, (size_t)cap_d * sizeof(char *));
                if (nd) t->dep_names = nd;
            }
            size_t len = (size_t)(en - st);
            char *dn = (char *)malloc(len + 1);
            memcpy(dn, st, len);
            dn[len] = '\0';
            t->dep_names[t->ndep_names++] = dn;
        }
    }

    dag_mutex_unlock(&d->mu);
}

void strand_dag_retry_delay(void *dag_ptr, int64_t delay_ms) {
    if (!dag_ptr) return;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    d->retry_delay_ms = delay_ms >= 0 ? delay_ms : 0;
    dag_mutex_unlock(&d->mu);
}

void strand_dag_set(void *dag_ptr, const char *key, const char *val) {
    if (!dag_ptr || !key) return;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    for (int i = 0; i < d->nkvs; i++) {
        if (strcmp(d->kvs[i].key, key) == 0) {
            free(d->kvs[i].val);
            d->kvs[i].val = dag_c_strdup(val);
            dag_mutex_unlock(&d->mu);
            return;
        }
    }
    if (d->nkvs >= d->cap_kvs) {
        int cap = d->cap_kvs ? d->cap_kvs * 2 : 16;
        DagKv *nk = (DagKv *)realloc(d->kvs, (size_t)cap * sizeof(DagKv));
        if (nk) { d->kvs = nk; d->cap_kvs = cap; }
    }
    if (d->nkvs < d->cap_kvs) {
        d->kvs[d->nkvs].key = dag_c_strdup(key);
        d->kvs[d->nkvs].val = dag_c_strdup(val);
        d->nkvs++;
    }
    dag_mutex_unlock(&d->mu);
}

char *strand_dag_get(const void *dag_ptr, const char *key) {
    if (!dag_ptr || !key) return dag_text_dup("");
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    char *out = NULL;
    for (int i = 0; i < d->nkvs; i++) {
        if (strcmp(d->kvs[i].key, key) == 0) {
            out = dag_text_dup(d->kvs[i].val);
            break;
        }
    }
    dag_mutex_unlock(&d->mu);
    return out ? out : dag_text_dup("");
}

bool strand_dag_has(const void *dag_ptr, const char *key) {
    if (!dag_ptr || !key) return false;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    bool found = false;
    for (int i = 0; i < d->nkvs; i++) {
        if (strcmp(d->kvs[i].key, key) == 0) { found = true; break; }
    }
    dag_mutex_unlock(&d->mu);
    return found;
}

int64_t strand_dag_attempts(const void *dag_ptr, const char *task_id) {
    if (!dag_ptr || !task_id) return 0;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    int idx = dag_find_task(d, task_id);
    int64_t a = (idx >= 0) ? d->tasks[idx].attempts : 0;
    dag_mutex_unlock(&d->mu);
    return a;
}

void strand_dag_log(void *dag_ptr, const char *msg) {
    if (!dag_ptr || !msg) return;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    dag_log_unlocked(d, msg);
    dag_mutex_unlock(&d->mu);
}

/* Kahn's algorithm: returns count of ordered tasks (< ntasks implies cycle) */
static int dag_topo_sort(StrandDag *d, int *out_order) {
    dag_resolve_deps(d);
    int n = d->ntasks;
    if (n == 0) return 0;
    int *indeg = (int *)calloc((size_t)n, sizeof(int));
    int *queue = (int *)malloc((size_t)n * sizeof(int));
    for (int i = 0; i < n; i++) {
        indeg[i] = d->tasks[i].ndeps;
    }
    int head = 0, tail = 0;
    for (int i = 0; i < n; i++) {
        if (indeg[i] == 0) queue[tail++] = i;
    }
    int count = 0;
    while (head < tail) {
        int u = queue[head++];
        if (out_order) out_order[count] = u;
        count++;
        for (int v = 0; v < n; v++) {
            for (int k = 0; k < d->tasks[v].ndeps; k++) {
                if (d->tasks[v].dep_idx[k] == u) {
                    indeg[v]--;
                    if (indeg[v] == 0) queue[tail++] = v;
                }
            }
        }
    }
    free(indeg);
    free(queue);
    return count;
}

bool strand_dag_has_cycle(void *dag_ptr) {
    if (!dag_ptr) return false;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    int ordered = dag_topo_sort(d, NULL);
    bool cyclic = (ordered < d->ntasks);
    dag_mutex_unlock(&d->mu);
    return cyclic;
}

void *strand_dag_order(void *dag_ptr) {
    void *lst = strand_list_new();
    if (!dag_ptr) return lst;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    int n = d->ntasks;
    if (n > 0) {
        int *ord = (int *)malloc((size_t)n * sizeof(int));
        int cnt = dag_topo_sort(d, ord);
        if (cnt == n) {
            for (int i = 0; i < n; i++) strand_list_push(lst, d->tasks[ord[i]].id);
        }
        free(ord);
    }
    dag_mutex_unlock(&d->mu);
    return lst;
}

/* --- Multi-Threaded Worker Execution --- */

typedef struct {
    StrandDag *dag;
    int worker_id;
} DagWorkerArg;

static void dag_worker_loop(StrandDag *d, int worker_id) {
    for (;;) {
        int pick = -1;
        int done = 0;

        dag_mutex_lock(&d->mu);

        /* Propagate SKIPPED to any pending task whose upstream failed/skipped */
        int changed = 1;
        while (changed) {
            changed = 0;
            for (int i = 0; i < d->ntasks; i++) {
                if (d->tasks[i].status != DAG_PENDING) continue;
                for (int k = 0; k < d->tasks[i].ndeps; k++) {
                    int dep = d->tasks[i].dep_idx[k];
                    if (d->tasks[dep].status == DAG_FAILED || d->tasks[dep].status == DAG_SKIPPED) {
                        d->tasks[i].status = DAG_SKIPPED;
                        char msg[256];
                        snprintf(msg, sizeof(msg), "[SKIP] %s (upstream '%s' %s)",
                                 d->tasks[i].id, d->tasks[dep].id, dag_status_name(d->tasks[dep].status));
                        dag_log_unlocked(d, msg);
                        changed = 1;
                        break;
                    }
                }
            }
        }

        int any_pending = 0, any_running = 0;
        for (int i = 0; i < d->ntasks; i++) {
            if (d->tasks[i].status == DAG_RUNNING) {
                any_running = 1;
            } else if (d->tasks[i].status == DAG_PENDING) {
                any_pending = 1;
                if (pick < 0) {
                    int ready = 1;
                    for (int k = 0; k < d->tasks[i].ndeps; k++) {
                        if (d->tasks[d->tasks[i].dep_idx[k]].status != DAG_SUCCESS) {
                            ready = 0;
                            break;
                        }
                    }
                    if (ready) pick = i;
                }
            }
        }

        if (pick >= 0) {
            d->tasks[pick].status = DAG_RUNNING;
            d->tasks[pick].worker_id = worker_id;
        } else if (!any_pending && !any_running) {
            done = 1;
        }

        dag_mutex_unlock(&d->mu);

        if (done) break;
        if (pick < 0) {
            dag_sleep_ms(2);
            continue;
        }

        /* Execute task with retries */
        int max_att = 1 + d->tasks[pick].max_retries;
        int64_t t0 = strand_clock_ns();
        bool ok = false;

        for (int att = 1; att <= max_att; att++) {
            dag_mutex_lock(&d->mu);
            d->tasks[pick].attempts = att;
            char start_msg[256];
            snprintf(start_msg, sizeof(start_msg), "[RUN w%d] %s (attempt %d/%d)",
                     worker_id, d->tasks[pick].id, att, max_att);
            dag_log_unlocked(d, start_msg);
            StrandDagFn fn = d->tasks[pick].fn;
            int64_t delay_ms = d->retry_delay_ms;
            dag_mutex_unlock(&d->mu);

            ok = fn(d);
            if (ok) break;
            if (att < max_att) {
                dag_mutex_lock(&d->mu);
                char rmsg[256];
                snprintf(rmsg, sizeof(rmsg), "[RETRY] %s failed on attempt %d, backing off %lld ms",
                         d->tasks[pick].id, att, (long long)(delay_ms * att));
                dag_log_unlocked(d, rmsg);
                dag_mutex_unlock(&d->mu);
                dag_sleep_ms(delay_ms * att);
            }
        }

        int64_t t1 = strand_clock_ns();
        double elapsed_ms = (double)(t1 - t0) / 1e6;

        dag_mutex_lock(&d->mu);
        d->tasks[pick].duration_ms = elapsed_ms;
        d->tasks[pick].status = ok ? DAG_SUCCESS : DAG_FAILED;
        char emsg[256];
        snprintf(emsg, sizeof(emsg), "[%s w%d] %s in %.2f ms (attempts=%d)",
                 ok ? "OK" : "FAIL", worker_id, d->tasks[pick].id, elapsed_ms, d->tasks[pick].attempts);
        dag_log_unlocked(d, emsg);
        dag_mutex_unlock(&d->mu);
    }
}

#ifdef _WIN32
static DWORD WINAPI dag_win_thread(LPVOID arg) {
    DagWorkerArg *wa = (DagWorkerArg *)arg;
    dag_worker_loop(wa->dag, wa->worker_id);
    return 0;
}
#else
static void *dag_posix_thread(void *arg) {
    DagWorkerArg *wa = (DagWorkerArg *)arg;
    dag_worker_loop(wa->dag, wa->worker_id);
    return NULL;
}
#endif

bool strand_dag_run(void *dag_ptr, int64_t max_workers) {
    if (!dag_ptr) return false;
    StrandDag *d = (StrandDag *)dag_ptr;

    dag_mutex_lock(&d->mu);
    int n = d->ntasks;
    int ordered = dag_topo_sort(d, NULL);
    if (ordered < n) {
        dag_log_unlocked(d, "[ERROR] Cycle detected in DAG; aborting execution");
        dag_mutex_unlock(&d->mu);
        return false;
    }
    for (int i = 0; i < n; i++) {
        d->tasks[i].status = DAG_PENDING;
        d->tasks[i].attempts = 0;
        d->tasks[i].duration_ms = 0.0;
        d->tasks[i].worker_id = 0;
    }
    int workers = (int)max_workers;
    if (workers < 1) workers = 1;
    if (workers > 16) workers = 16;
    if (n > 0 && workers > n) workers = n;
    d->last_workers = workers;
    dag_mutex_unlock(&d->mu);

    int64_t t0 = strand_clock_ns();

    if (workers <= 1) {
        dag_worker_loop(d, 1);
    } else {
        DagWorkerArg *args = (DagWorkerArg *)calloc((size_t)workers, sizeof(DagWorkerArg));
#ifdef _WIN32
        HANDLE *threads = (HANDLE *)calloc((size_t)workers, sizeof(HANDLE));
        for (int w = 0; w < workers; w++) {
            args[w].dag = d;
            args[w].worker_id = w + 1;
            threads[w] = CreateThread(NULL, 0, dag_win_thread, &args[w], 0, NULL);
        }
        for (int w = 0; w < workers; w++) {
            if (threads[w]) {
                WaitForSingleObject(threads[w], INFINITE);
                CloseHandle(threads[w]);
            }
        }
        free(threads);
#else
        pthread_t *threads = (pthread_t *)calloc((size_t)workers, sizeof(pthread_t));
        for (int w = 0; w < workers; w++) {
            args[w].dag = d;
            args[w].worker_id = w + 1;
            pthread_create(&threads[w], NULL, dag_posix_thread, &args[w]);
        }
        for (int w = 0; w < workers; w++) {
            pthread_join(threads[w], NULL);
        }
        free(threads);
#endif
        free(args);
    }

    int64_t t1 = strand_clock_ns();
    bool all_ok = true;
    dag_mutex_lock(&d->mu);
    d->total_ms = (double)(t1 - t0) / 1e6;
    for (int i = 0; i < d->ntasks; i++) {
        if (d->tasks[i].status != DAG_SUCCESS) { all_ok = false; break; }
    }
    dag_mutex_unlock(&d->mu);
    return all_ok;
}

void *strand_dag_report(const void *dag_ptr) {
    if (!dag_ptr) return strand_table_parse("", 0, ',');
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    int64_t rows = 1 + d->ntasks;
    int64_t cols = 6;
    char **cells = (char **)calloc((size_t)(rows * cols), sizeof(char *));
    cells[0] = dag_text_dup("task");
    cells[1] = dag_text_dup("status");
    cells[2] = dag_text_dup("attempts");
    cells[3] = dag_text_dup("duration_ms");
    cells[4] = dag_text_dup("deps");
    cells[5] = dag_text_dup("worker");

    for (int i = 0; i < d->ntasks; i++) {
        const DagTask *t = &d->tasks[i];
        char ba[32], bd[32], bw[32];
        snprintf(ba, sizeof(ba), "%d", t->attempts);
        snprintf(bd, sizeof(bd), "%.2f", t->duration_ms);
        snprintf(bw, sizeof(bw), "w%d", t->worker_id);
        int64_t base = (int64_t)(i + 1) * cols;
        cells[base + 0] = dag_text_dup(t->id);
        cells[base + 1] = dag_text_dup(dag_status_name(t->status));
        cells[base + 2] = dag_text_dup(ba);
        cells[base + 3] = dag_text_dup(bd);
        cells[base + 4] = dag_text_dup(t->deps_csv);
        cells[base + 5] = dag_text_dup(bw);
    }
    dag_mutex_unlock(&d->mu);
    return strand_csv_from_grid(cells, rows, cols);
}

void *strand_dag_logs(const void *dag_ptr) {
    void *lst = strand_list_new();
    if (!dag_ptr) return lst;
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    for (int i = 0; i < d->nlogs; i++) strand_list_push(lst, d->logs[i]);
    dag_mutex_unlock(&d->mu);
    return lst;
}

char *strand_dag_status(const void *dag_ptr, const char *task_id) {
    if (!dag_ptr || !task_id) return dag_text_dup("UNKNOWN");
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    int idx = dag_find_task(d, task_id);
    const char *st = (idx >= 0) ? dag_status_name(d->tasks[idx].status) : "UNKNOWN";
    char *out = dag_text_dup(st);
    dag_mutex_unlock(&d->mu);
    return out;
}

char *strand_dag_summary(const void *dag_ptr) {
    if (!dag_ptr) return dag_text_dup("");
    StrandDag *d = (StrandDag *)dag_ptr;
    dag_mutex_lock(&d->mu);
    int ok = 0, fail = 0, skip = 0;
    for (int i = 0; i < d->ntasks; i++) {
        if (d->tasks[i].status == DAG_SUCCESS) ok++;
        else if (d->tasks[i].status == DAG_FAILED) fail++;
        else if (d->tasks[i].status == DAG_SKIPPED) skip++;
    }
    char buf[256];
    snprintf(buf, sizeof(buf),
             "DAG '%s': %d tasks (%d ok, %d failed, %d skipped), workers=%d, elapsed=%.2f ms",
             d->name, d->ntasks, ok, fail, skip, d->last_workers, d->total_ms);
    dag_mutex_unlock(&d->mu);
    return dag_text_dup(buf);
}

void strand_dag_print(const void *dag_ptr) {
    char *sum = strand_dag_summary(dag_ptr);
    printf("%s\n", sum ? sum : "");
    strand_data_free(sum);
}

void strand_dag_free(void *dag_ptr) {
    if (!dag_ptr) return;
    StrandDag *d = (StrandDag *)dag_ptr;
    free(d->name);
    for (int i = 0; i < d->ntasks; i++) {
        free(d->tasks[i].id);
        free(d->tasks[i].deps_csv);
        for (int k = 0; k < d->tasks[i].ndep_names; k++) free(d->tasks[i].dep_names[k]);
        free(d->tasks[i].dep_names);
        free(d->tasks[i].dep_idx);
    }
    free(d->tasks);
    for (int i = 0; i < d->nkvs; i++) {
        free(d->kvs[i].key);
        free(d->kvs[i].val);
    }
    free(d->kvs);
    for (int i = 0; i < d->nlogs; i++) free(d->logs[i]);
    free(d->logs);
    dag_mutex_destroy(&d->mu);
    free(d);
}
