#ifndef STRAND_DB_INT_H
#define STRAND_DB_INT_H

#include "strand_rt.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

#define STRAND_DB_MAGIC 0x53444231

typedef enum {
    DB_NULL = 0,
    DB_INT = 1,
    DB_REAL = 2,
    DB_TEXT = 3
} DbValKind;

typedef struct {
    DbValKind kind;
    int64_t i;
    double d;
    char *s;
} DbVal;

typedef enum {
    COL_ANY = 0,
    COL_INT = 1,
    COL_REAL = 2,
    COL_TEXT = 3
} DbColType;

typedef struct {
    char *name;
    DbColType type;
    bool primary_key;
    bool autoinc;
    bool not_null;
    bool unique;
    bool has_default;
    DbVal default_val;
} DbColDef;

typedef struct {
    DbVal *cells;
} DbRow;

typedef struct {
    char *name;
    DbColDef *cols;
    int64_t ncols;
    int64_t col_cap;
    DbRow *rows;
    int64_t nrows;
    int64_t row_cap;
    int64_t next_rowid;
} DbTable;

typedef struct {
    char *name;
    char *table_name;
    char *col_name;
    bool unique;
} DbIndex;

typedef struct StrandDb {
    int64_t magic;
    char *path;
    DbTable *tables;
    int64_t ntables;
    int64_t table_cap;
    DbIndex *indexes;
    int64_t nindexes;
    int64_t index_cap;
    bool in_tx;
    struct StrandDb *snapshot;
    int64_t changes;
    int64_t last_id;
    char last_error[512];
#ifdef _WIN32
    CRITICAL_SECTION lock;
#else
    pthread_mutex_t lock;
#endif
    bool has_lock;
} StrandDb;

static inline void db_lock_init(StrandDb *db) {
    if (!db || db->has_lock) return;
#ifdef _WIN32
    InitializeCriticalSection(&db->lock);
#else
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&db->lock, &attr);
    pthread_mutexattr_destroy(&attr);
#endif
    db->has_lock = true;
}

static inline void db_lock_destroy(StrandDb *db) {
    if (!db || !db->has_lock) return;
#ifdef _WIN32
    DeleteCriticalSection(&db->lock);
#else
    pthread_mutex_destroy(&db->lock);
#endif
    db->has_lock = false;
}

static inline void db_lock(StrandDb *db) {
    if (!db || !db->has_lock) return;
#ifdef _WIN32
    EnterCriticalSection(&db->lock);
#else
    pthread_mutex_lock(&db->lock);
#endif
}

static inline void db_unlock(StrandDb *db) {
    if (!db || !db->has_lock) return;
#ifdef _WIN32
    LeaveCriticalSection(&db->lock);
#else
    pthread_mutex_unlock(&db->lock);
#endif
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} DbBuf;

typedef struct {
    char **headers;
    int64_t ncols;
    DbRow *rows;
    int64_t nrows;
    int64_t row_cap;
    bool has_result;
} DbRes;

/* Shared helpers implemented in strand_db_core.c */
int db_strcasecmp(const char *a, const char *b);
int db_strncasecmp(const char *a, const char *b, size_t n);
char *db_strdup(const char *s);
char *db_strndup(const char *s, size_t n);
char *db_text_new(const char *s, int64_t len);
char *db_text_dup(const char *s);

void db_buf_ch(DbBuf *b, char c);
void db_buf_add(DbBuf *b, const char *s, size_t n);
void db_buf_str(DbBuf *b, const char *s);
void db_buf_csv_cell(DbBuf *b, const char *s);
void db_buf_free(DbBuf *b);

DbVal db_val_null(void);
DbVal db_val_int(int64_t v);
DbVal db_val_real(double v);
DbVal db_val_text(const char *s);
DbVal db_val_text_n(const char *s, size_t n);
DbVal db_val_clone(const DbVal *v);
void db_val_free(DbVal *v);
bool db_val_is_num(const DbVal *v, double *out);
double db_val_as_real(const DbVal *v);
int64_t db_val_as_int(const DbVal *v);
bool db_val_truthy(const DbVal *v);
int db_val_cmp(const DbVal *a, const DbVal *b);
void db_val_format(const DbVal *v, DbBuf *b);
char *db_val_to_cstr(const DbVal *v);
DbVal db_val_coerce(const DbVal *v, DbColType t);

void db_set_error(StrandDb *db, const char *fmt, ...);
void db_clear_error(StrandDb *db);
DbTable *db_find_table(const StrandDb *db, const char *name);
int64_t db_find_table_idx(const StrandDb *db, const char *name);
int64_t db_find_col(const DbTable *t, const char *name);
void db_table_free(DbTable *t);
void db_table_add_col(DbTable *t, DbColDef col);
bool db_table_append_row(DbTable *t, DbVal *cells);
bool db_table_check_constraints(StrandDb *db, const DbTable *t, const DbVal *cells, int64_t skip_row);
void db_state_free_contents(StrandDb *db);
StrandDb *db_state_clone(const StrandDb *src);
void db_res_free(DbRes *r);
void *db_res_to_strand_table(const DbRes *r);
void *db_error_table(const char *msg);
void *db_ok_table(void);

bool db_save_file(StrandDb *db);
bool db_load_file(StrandDb *db);
bool db_auto_persist(StrandDb *db);

/* Core SQL entry implemented in strand_db_sql.c */
bool db_run_sql(StrandDb *db, const char *sql, const void *params_list, DbRes *out_res);

#endif
