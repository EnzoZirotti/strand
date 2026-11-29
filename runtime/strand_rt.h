#ifndef STRAND_RT_H
#define STRAND_RT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

void *strand_alloc(int64_t nbytes);
void strand_free(void *ptr);

void *strand_data_new(int64_t count, int64_t elem);
int64_t strand_data_len(const void *ptr);
void strand_data_set_len(void *ptr, int64_t len);
void strand_data_free(void *ptr);
int64_t strand_data_sum_i64(const int64_t *ptr);
double strand_data_sum_f64(const double *ptr);
float strand_data_sum_f32(const float *ptr);

int64_t strand_open(const char *path, int64_t mode);
int64_t strand_open_mode(const char *path, const char *mode);
uint8_t *strand_read_file(const char *path, int64_t *out_len);
char *strand_open_text(const char *path);
char *strand_open_text_enc(const char *path, const char *encoding);
void *strand_open_type(const char *kind, const char *path, const char *extra, int as_text);
int64_t strand_write_text(const char *path, const char *text);
int64_t strand_write_text_enc(const char *path, const char *text, const char *encoding);
void *strand_table_parse(const char *text, int64_t n, char sep);
void *strand_open_csv(const char *path);
double strand_cell_number(const char *text);
int64_t strand_csv_rows(const void *table);
int64_t strand_csv_cols(const void *table);
const char *strand_csv_at(const void *table, int64_t row, int64_t col);
double strand_csv_num(const void *table, int64_t row, int64_t col);
double strand_csv_sum(const void *table);
void strand_csv_free(void *table);
void strand_print_csv(const void *table);

#define STRAND_CSV_MAGIC 0x43535631

typedef struct StrandCsv {
    int64_t magic;
    int64_t rows;
    int64_t cols;
    int64_t blob_len;
    int64_t blob_cap;
    double *nums;
    int64_t *offs;
    char *blob;
} StrandCsv;
int64_t strand_read(int64_t fd, void *buf, int64_t n);
int64_t strand_write(int64_t fd, const void *buf, int64_t n);
void strand_close(int64_t fd);

void strand_print_i64(int64_t value);
void strand_print_f32(float value);
void strand_print_f64(double value);
void strand_print_bool(bool value);
void strand_print_str(const char *value);
void strand_print_ptr(const void *value);

int64_t strand_clock_ns(void);

typedef void (*strand_range_fn)(int64_t begin, int64_t end, void *ctx, void *acc);

void strand_parallel_for(int64_t begin, int64_t end, void *ctx, strand_range_fn fn);
void strand_reduce_add_i8(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int8_t *acc);
void strand_reduce_add_i32(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int32_t *acc);
void strand_reduce_add_i64(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int64_t *acc);
void strand_reduce_add_f32(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, float *acc);
void strand_reduce_add_f64(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, double *acc);
void strand_reduce_mul_i8(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int8_t *acc);
void strand_reduce_mul_i32(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int32_t *acc);
void strand_reduce_mul_i64(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, int64_t *acc);
void strand_reduce_mul_f32(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, float *acc);
void strand_reduce_mul_f64(int64_t begin, int64_t end, void *ctx, strand_range_fn fn, double *acc);

int64_t strand_spawn(void (*fn)(void *), void *arg);
void strand_join(int64_t handle);

int32_t strand_atomic_load_i32(const int32_t *ptr);
int64_t strand_atomic_load_i64(const int64_t *ptr);
void strand_atomic_store_i32(int32_t *ptr, int32_t value);
void strand_atomic_store_i64(int64_t *ptr, int64_t value);
int32_t strand_atomic_add_i32(int32_t *ptr, int32_t value);
int64_t strand_atomic_add_i64(int64_t *ptr, int64_t value);

char *strand_open_bytes(const char *path);
int64_t strand_write_bytes(const char *path, const void *buf, int64_t n);
int64_t strand_append_text(const char *path, const char *text);
int64_t strand_append_bytes(const char *path, const void *buf, int64_t n);
int64_t strand_replace_file(const char *path, const char *find, const char *repl);
void *strand_open_csv_enc(const char *path, const char *encoding);
void *strand_open_tsv(const char *path);
void *strand_open_tsv_enc(const char *path, const char *encoding);
void *strand_open_ini(const char *path);
void *strand_open_ini_enc(const char *path, const char *encoding);
void *strand_open_json(const char *path);
void *strand_open_json_enc(const char *path, const char *encoding);
char *strand_csv_text(const void *table);
char *strand_tsv_text(const void *table);
char *strand_ini_text(const void *table);
char *strand_json_text(const void *table);
int64_t strand_write_csv(const char *path, const void *table);
int64_t strand_write_csv_enc(const char *path, const void *table, const char *encoding);
int64_t strand_write_tsv(const char *path, const void *table);
int64_t strand_write_tsv_enc(const char *path, const void *table, const char *encoding);
int64_t strand_write_ini(const char *path, const void *table);
int64_t strand_write_ini_enc(const char *path, const void *table, const char *encoding);
int64_t strand_write_json(const char *path, const void *table);
int64_t strand_write_json_enc(const char *path, const void *table, const char *encoding);
void strand_csv_set(void *table, int64_t row, int64_t col, const char *text);
void strand_csv_set_num(void *table, int64_t row, int64_t col, double value);
void strand_csv_add_row(void *table);
void strand_csv_add_col(void *table);
void strand_csv_drop_row(void *table, int64_t row);
void strand_csv_drop_col(void *table, int64_t col);
void strand_csv_clear(void *table);
void *strand_csv_sort(const void *table, int64_t col);
void *strand_csv_sort_num(const void *table, int64_t col);
void *strand_csv_unique(const void *table, int64_t col);
void *strand_csv_select_eq(const void *table, int64_t col, const char *text);
void *strand_csv_select_num(const void *table, int64_t col, const char *op, double value);
void *strand_csv_append(const void *table, const void *other);
void *strand_csv_hstack(const void *table, const void *other);
void strand_csv_scale_col(void *table, int64_t col, double factor);
void strand_csv_add_col_num(void *table, int64_t col, double amount);
void *strand_csv_group_sum(const void *table, int64_t key_col, int64_t num_col);
int64_t strand_csv_header(const void *table, const char *name);
double strand_csv_min(const void *table);
double strand_csv_max(const void *table);
double strand_csv_mean(const void *table);
int64_t strand_csv_count(const void *table);
int64_t strand_text_len(const char *text);
char *strand_text_slice(const char *text, int64_t start, int64_t n);
int64_t strand_text_find(const char *text, const char *needle);
int64_t strand_text_count(const char *text, const char *needle);
bool strand_text_contains(const char *text, const char *needle);
bool strand_text_starts(const char *text, const char *needle);
bool strand_text_ends(const char *text, const char *needle);
char *strand_text_lower(const char *text);
char *strand_text_upper(const char *text);
char *strand_text_trim(const char *text);
char *strand_text_replace(const char *text, const char *find, const char *repl);
char *strand_text_replace_all(const char *text, const char *find, const char *repl);
void *strand_text_lines(const char *text);
void *strand_text_split(const char *text, const char *sep);
char *strand_text_join(const void *table, const char *sep);
int64_t strand_bytes_find(const void *buf, const char *needle);
void *strand_bytes_slice(const void *buf, int64_t start, int64_t n);
void *strand_bytes_replace(const void *buf, const char *find, const char *repl);
char *strand_html_text(const char *text);
void *strand_open_xlsx(const char *path, const char *sheet);
int64_t strand_write_xlsx(const char *path, const void *table);
char *strand_open_docx(const char *path);
int64_t strand_write_docx(const char *path, const char *text);
char *strand_open_pdf(const char *path);
int64_t strand_write_pdf(const char *path, const char *text);
void *strand_list_zip(const char *path);
char *strand_open_zip_text(const char *path, const char *name);
int64_t strand_extract_zip(const char *path, const char *folder);
int64_t strand_add_zip(const char *path, const char *name, const char *text);
void *strand_list_folder(const char *path);
void *strand_list_files(const char *path);
void *strand_list_dirs(const char *path);
void *strand_find_files(const char *folder, const char *name);
int64_t strand_folder_size(const char *path);
bool strand_file_exists(const char *path);
bool strand_is_file(const char *path);
bool strand_is_dir(const char *path);
int64_t strand_file_size(const char *path);
int64_t strand_file_modified(const char *path);
int64_t strand_make_folder(const char *path);
int64_t strand_remove_file(const char *path);
int64_t strand_remove_folder(const char *path);
int64_t strand_remove_tree(const char *path);
int64_t strand_touch(const char *path);
int64_t strand_rename(const char *from, const char *to);
int64_t strand_copy_file(const char *from, const char *to);
int64_t strand_copy_tree(const char *from, const char *to);
char *strand_current_folder(void);
int64_t strand_set_folder(const char *path);
char *strand_path_join(const char *left, const char *right);
char *strand_path_name(const char *path);
char *strand_path_parent(const char *path);
char *strand_path_ext(const char *path);
char *strand_env(const char *name);
int64_t strand_set_env(const char *name, const char *value);
void *strand_list_env(void);
char *strand_hostname(void);
char *strand_user_name(void);
char *strand_os_name(void);
int64_t strand_cpu_count(void);
int64_t strand_cpu_share(int64_t n);
char *strand_run(const char *command, const char *input);
char *strand_run_type(const char *kind, const char *path, const char *extra);
void *strand_query(const char *kind, const char *target, const char *sql);
char *strand_http(const char *method, const char *url, const char *body, const char *headers);
char *strand_cloud(const char *service, const char *action, const char *bucket, const char *name, const char *body);

#endif
