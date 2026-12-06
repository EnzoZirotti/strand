use std::cell::RefCell;
use std::collections::{HashMap, HashSet};

use crate::ast::{self, AssignOp, BinOp, UnaryOp};
use crate::error::{CompileError, Result, Span};
use crate::ir::{self, CallKind, LValue, ReduceOp, Ty};

const RESERVED: &[&str] = &[
    "alloc",
    "free",
    "open",
    "read",
    "write",
    "close",
    "print",
    "join",
    "clock_ns",
    "atomic_load",
    "atomic_store",
    "atomic_add",
    "data_i64",
    "data_f64",
    "data_f32",
    "data_bytes",
    "data_len",
    "data_free",
    "data_sum",
    "open_text",
    "write_text",
    "open_csv",
    "csv_rows",
    "csv_cols",
    "csv_at",
    "csv_num",
    "csv_sum",
    "csv_free",
    "csv_min",
    "csv_max",
    "csv_mean",
    "csv_count",
    "csv_set",
    "csv_set_num",
    "csv_add_row",
    "csv_add_col",
    "csv_drop_row",
    "csv_drop_col",
    "csv_clear",
    "csv_sort",
    "csv_sort_num",
    "csv_unique",
    "csv_select_eq",
    "csv_select_num",
    "csv_append",
    "csv_hstack",
    "csv_scale_col",
    "csv_add_col_num",
    "csv_group_sum",
    "csv_group_mean",
    "csv_group_min",
    "csv_group_max",
    "csv_group_count",
    "csv_header",
    "csv_column",
    "csv_pick",
    "csv_median",
    "csv_stdev",
    "csv_var",
    "csv_quantile",
    "csv_corr",
    "csv_counts",
    "csv_describe",
    "csv_drop_na",
    "csv_fill",
    "csv_rename",
    "csv_head",
    "csv_tail",
    "csv_top",
    "csv_bottom",
    "csv_join",
    "csv_left_join",
    "csv_calc",
    "csv_cumsum",
    "csv_rank",
    "csv_clip",
    "csv_round_col",
    "csv_abs_col",
    "csv_select_ne",
    "csv_between",
    "csv_right_join",
    "csv_outer_join",
    "csv_anti_join",
    "csv_pivot",
    "csv_melt",
    "csv_transpose",
    "csv_dummies",
    "csv_bin",
    "csv_qcut",
    "csv_replace",
    "csv_lower_col",
    "csv_upper_col",
    "csv_trim_col",
    "csv_select_has",
    "csv_select_starts",
    "csv_select_ends",
    "csv_select_in",
    "csv_shift",
    "csv_diff",
    "csv_pct",
    "csv_fill_down",
    "csv_fill_up",
    "csv_coalesce",
    "csv_nunique",
    "csv_names",
    "csv_mode",
    "csv_prod",
    "csv_sem",
    "csv_mad",
    "csv_skew",
    "csv_kurtosis",
    "csv_cov",
    "csv_log_col",
    "csv_log10_col",
    "csv_exp_col",
    "csv_sqrt_col",
    "csv_pow_col",
    "csv_zscore",
    "csv_minmax",
    "csv_percent_rank",
    "csv_dense_rank",
    "csv_row_number",
    "csv_ntile",
    "csv_rolling_mean",
    "csv_rolling_sum",
    "csv_cumprod",
    "csv_cummin",
    "csv_cummax",
    "csv_sample",
    "csv_corr_matrix",
    "csv_outliers",
    "csv_group_nunique",
    "csv_linreg",
    "csv_predict",
    "csv_resid",
    "csv_logistic",
    "csv_mae",
    "csv_rmse",
    "csv_mape",
    "csv_errors",
    "csv_histogram",
    "csv_crosstab",
    "csv_ewma",
    "csv_acf",
    "csv_kmeans",
    "csv_mark",
    "csv_chart",
    "csv_apply_line",
    "csv_profile",
    "csv_date_col",
    "csv_group_linreg",
    "csv_group_corr",
    "csv_mlinreg",
    "csv_replace_part",
    "read_rows",
    "failed",
    "assert",
    "type_name",
    "variant",
    "is_case",
    "fields",
    "arg_count",
    "arg",
    "format",
    "json_get",
    "time_parse",
    "hash",
    "file_hash",
    "map_file",
    "map_len",
    "unmap",
    "write_cols",
    "read_cols",
    "tcp_connect",
    "tcp_send",
    "tcp_recv",
    "tcp_close",
    "serve",
    "text_match_re",
    "text_replace_re",
    "replace_re",
    "csv_match_col",
    "csv_replace_re",
    "csv_asof",
    "csv_query",
    "csv_time_col",
    "csv_confusion",
    "csv_tree",
    "data_dot",
    "data_matmul",
    "write_book",
    "csv_text",
    "tsv_text",
    "json_text",
    "ini_text",
    "value_free",
    "value_count",
    "value_len",
    "value_slice",
    "value_find",
    "value_json",
    "value_set",
    "value_set_num",
    "value_num",
    "value_clear",
    "value_sort",
    "value_sort_num",
    "value_join",
    "value_get",
    "value_has",
    "value_del",
    "text_concat",
    "text_eq",
    "to_text",
    "to_int",
    "to_float",
    "json_escape",
    "json_quote",
    "list_new",
    "list_parse_json",
    "list_push",
    "list_push_num",
    "list_pop",
    "list_get",
    "list_num",
    "list_set",
    "list_set_num",
    "list_del",
    "list_len",
    "list_find",
    "list_has",
    "list_join",
    "list_sort",
    "list_sort_num",
    "list_reverse",
    "list_slice",
    "list_clear",
    "list_json",
    "list_free",
    "map_new",
    "map_parse_json",
    "map_set",
    "map_set_num",
    "map_get",
    "map_get_or",
    "map_num",
    "map_has",
    "map_del",
    "dict_len",
    "map_keys",
    "map_values",
    "map_clear",
    "map_json",
    "map_free",
    "rand_seed",
    "rand_float",
    "rand_range",
    "rand_uniform",
    "rand_normal",
    "rand_shuffle",
    "rand_choice",
    "crypto_sha256",
    "crypto_hmac_sha256",
    "crypto_hmac_sha256_b64url",
    "crypto_pbkdf2",
    "crypto_eq",
    "crypto_b64_enc",
    "crypto_b64_dec",
    "crypto_b64url_enc",
    "crypto_b64url_dec",
    "crypto_url_enc",
    "crypto_url_dec",
    "crypto_random_hex",
    "crypto_uuid",
    "log_level",
    "log_file",
    "log_json",
    "log_debug",
    "log_info",
    "log_warn",
    "log_error",
    "value_query",
    "value_close",
    "value_header",
    "db_open",
    "db_close",
    "db_last_error",
    "db_changes",
    "db_last_id",
    "db_exec",
    "db_exec_params",
    "db_query",
    "db_query_params",
    "db_query_one",
    "db_query_one_params",
    "db_scalar",
    "db_scalar_params",
    "db_begin",
    "db_commit",
    "db_rollback",
    "db_tables",
    "db_schema",
    "db_load_table",
    "db_load_csv",
    "db_dump_sql",
    "value_config",
    "web_app",
    "web_route",
    "web_get",
    "web_post",
    "web_put",
    "web_patch",
    "web_delete",
    "web_use",
    "web_after",
    "web_on_error",
    "web_static",
    "web_templates",
    "web_secret",
    "web_set_config",
    "web_get_config",
    "web_listen",
    "web_listen_host",
    "web_start",
    "web_port",
    "web_stop",
    "web_dispatch",
    "web_free",
    "web_method",
    "web_path",
    "web_raw_query",
    "web_body",
    "web_remote",
    "web_param",
    "web_query",
    "web_query_or",
    "web_header",
    "web_form",
    "web_json_body",
    "web_json_list",
    "web_cookie",
    "web_session_get",
    "web_session_set",
    "web_session_del",
    "web_session_clear",
    "web_local_set",
    "web_local_get",
    "web_ctx_config",
    "web_status",
    "web_get_status",
    "web_set_header",
    "web_set_cookie",
    "web_set_cookie_opts",
    "web_clear_cookie",
    "web_send",
    "web_resp_text",
    "web_resp_html",
    "web_resp_json",
    "web_resp_json_map",
    "web_resp_json_list",
    "web_redirect",
    "web_send_file",
    "web_render",
    "web_abort",
    "web_html_escape",
    "web_render_string",
    "web_render_file",
    "web_attach_db",
    "web_api_info",
    "web_doc_route",
    "web_openapi_json",
    "web_enable_docs",
    "web_ws_route",
    "web_bg_run",
    "web_ctx_bg",
    "web_task_status",
    "web_task_result",
    "web_wait_tasks",
    "web_validate",
    "web_is_aborted",
    "web_bearer",
    "web_require_jwt",
    "web_require_role",
    "web_ctx_db",
    "web_resp_json_table",
    "web_resp_json_row",
    "web_json_error",
    "value_path",
    "value_param",
    "value_send",
    "value_db",
    "value_background",
    "auth_hash_password",
    "auth_hash_password_iters",
    "auth_verify_password",
    "auth_jwt_sign",
    "auth_jwt_verify",
    "auth_jwt_valid",
    "auth_jwt_decode",
    "auth_bearer",
    "auth_has_role",
    "auth_has_any_role",
    "api_validate",
    "api_to_json",
    "api_schema_json",
    "api_table_json",
    "api_row_json",
    "task_id",
    "task_name",
    "task_payload",
    "task_db",
    "task_config",
    "task_set_result",
    "ws_connect",
    "ws_send",
    "ws_recv",
    "ws_is_open",
    "ws_path",
    "ws_param",
    "ws_query",
    "ws_header",
    "ws_db",
    "ws_config",
    "ws_join",
    "ws_broadcast",
    "ws_close",
    "ws_free",
    "value_html",
    "value_theme",
    "value_save_html",
    "viz_chart",
    "viz_size",
    "viz_axis",
    "viz_theme",
    "viz_palette",
    "viz_bins",
    "viz_labels",
    "viz_add_series",
    "viz_add_xy",
    "viz_add_ohlc",
    "viz_from_table",
    "viz_from_table_groups",
    "viz_from_table_matrix",
    "viz_from_table_ohlc",
    "viz_svg",
    "viz_embed_html",
    "viz_html",
    "viz_save_svg",
    "viz_save_html",
    "viz_save_png",
    "viz_free",
    "web_send_chart_png",
    "dash_new",
    "dash_subtitle",
    "dash_theme",
    "dash_export_url",
    "dash_kpi",
    "dash_filter_select",
    "dash_filter_range",
    "dash_filter_search",
    "dash_add_chart",
    "dash_add_table",
    "dash_add_note",
    "dash_html",
    "dash_save_html",
    "dash_free",
    "value_size",
    "value_rows",
    "value_cols",
    "value_sum",
    "value_mean",
    "value_min",
    "value_max",
    "value_var",
    "value_stdev",
    "value_prod",
    "value_median",
    "value_quantile",
    "value_transpose",
    "value_clip",
    "value_cumsum",
    "value_cumprod",
    "np_seed",
    "np_zeros",
    "np_ones",
    "np_full",
    "np_arange",
    "np_linspace",
    "np_logspace",
    "np_eye",
    "np_diag",
    "np_rand",
    "np_randn",
    "np_uniform",
    "np_array",
    "np_from_table",
    "np_concat",
    "np_stack",
    "np_vstack",
    "np_hstack",
    "np_where",
    "np_outer",
    "nd_free",
    "nd_ndim",
    "nd_size",
    "nd_len",
    "nd_dim",
    "nd_rows",
    "nd_cols",
    "nd_shape",
    "nd_get",
    "nd_at2",
    "nd_at3",
    "nd_at_nd",
    "nd_set",
    "nd_set2",
    "nd_set3",
    "nd_set_nd",
    "nd_json",
    "nd_text",
    "nd_to_list",
    "nd_to_table",
    "nd_copy",
    "nd_flatten",
    "nd_reshape",
    "nd_squeeze",
    "nd_unsqueeze",
    "nd_permute",
    "nd_transpose",
    "nd_slice",
    "nd_mask",
    "nd_add",
    "nd_sub",
    "nd_mul",
    "nd_div",
    "nd_pow",
    "nd_gt",
    "nd_ge",
    "nd_lt",
    "nd_le",
    "nd_eq",
    "nd_maximum",
    "nd_minimum",
    "nd_add_s",
    "nd_sub_s",
    "nd_rsub_s",
    "nd_mul_s",
    "nd_div_s",
    "nd_rdiv_s",
    "nd_pow_s",
    "nd_gt_s",
    "nd_lt_s",
    "nd_neg",
    "nd_abs",
    "nd_sqrt",
    "nd_exp",
    "nd_log",
    "nd_log10",
    "nd_sin",
    "nd_cos",
    "nd_tan",
    "nd_floor",
    "nd_ceil",
    "nd_round",
    "nd_clip",
    "nd_sum",
    "nd_prod",
    "nd_mean",
    "nd_min",
    "nd_max",
    "nd_argmin",
    "nd_argmax",
    "nd_var",
    "nd_std",
    "nd_quantile",
    "nd_median",
    "nd_any",
    "nd_all",
    "nd_sort",
    "nd_cumsum",
    "nd_cumprod",
    "nd_sum_axis",
    "nd_mean_axis",
    "nd_min_axis",
    "nd_max_axis",
    "nd_var_axis",
    "nd_std_axis",
    "nd_argmin_axis",
    "nd_argmax_axis",
    "nd_dot",
    "nd_matmul",
    "nd_norm",
    "linalg_det",
    "linalg_solve",
    "linalg_inv",
    "linalg_pinv",
    "linalg_lstsq",
    "linalg_cholesky",
    "linalg_lu_l",
    "linalg_lu_u",
    "linalg_lu_p",
    "linalg_qr_q",
    "linalg_qr_r",
    "linalg_svd_u",
    "linalg_svd_s",
    "linalg_svd_vt",
    "linalg_eigvals",
    "linalg_eigvecs",
    "linalg_eig_real",
    "linalg_rank",
    "linalg_cond",
    "linalg_trace",
    "linalg_norm",
    "sci_fft_real",
    "sci_fft_imag",
    "sci_ifft_real",
    "sci_ifft_imag",
    "sci_rfft_mag",
    "sci_fftfreq",
    "sci_convolve",
    "sci_trapz",
    "sci_simpson",
    "sci_quad",
    "sci_ode_rk4",
    "sci_ode_rk45",
    "sci_ode_sys_rk4",
    "sci_interp_linear",
    "sci_interp_cubic",
    "sci_polyfit",
    "sci_polyval",
    "sci_brentq",
    "sci_newton",
    "sci_minimize_1d",
    "sci_minimize_nm",
    "sci_minimize_bfgs",
    "stats_norm_pdf",
    "stats_norm_cdf",
    "stats_norm_ppf",
    "stats_t_pdf",
    "stats_t_cdf",
    "stats_t_ppf",
    "stats_chi2_pdf",
    "stats_chi2_cdf",
    "stats_chi2_ppf",
    "stats_f_cdf",
    "stats_binom_pmf",
    "stats_binom_cdf",
    "stats_poisson_pmf",
    "stats_poisson_cdf",
    "stats_ttest_1samp",
    "stats_ttest_ind",
    "stats_ttest_rel",
    "stats_chisquare",
    "stats_chi2_contingency",
    "stats_anova",
    "stats_pearsonr",
    "stats_spearmanr",
    "stats_mannwhitneyu",
    "value_predict",
    "value_labels",
    "ml_linear_reg",
    "ml_ridge",
    "ml_lasso",
    "ml_logistic_reg",
    "ml_tree_clf",
    "ml_tree_reg",
    "ml_rf_clf",
    "ml_rf_reg",
    "ml_gbdt_reg",
    "ml_gbdt_clf",
    "ml_knn_clf",
    "ml_knn_reg",
    "ml_svm_clf",
    "ml_naive_bayes",
    "ml_kmeans",
    "ml_dbscan",
    "ml_pca",
    "ml_standard_scaler",
    "ml_minmax_scaler",
    "ml_fit_any",
    "ml_fit",
    "ml_fit_x",
    "ml_predict",
    "ml_predict_proba",
    "ml_fit_predict",
    "ml_transform",
    "ml_inverse_transform",
    "ml_score",
    "ml_weights",
    "ml_intercept",
    "ml_feature_importances",
    "ml_centers",
    "ml_labels",
    "ml_inertia",
    "ml_components",
    "ml_explained_variance_ratio",
    "ml_summary",
    "ml_save",
    "ml_load",
    "ml_free",
    "ml_accuracy",
    "ml_precision",
    "ml_recall",
    "ml_f1",
    "ml_roc_auc",
    "ml_roc_curve",
    "ml_confusion_matrix",
    "ml_classification_report",
    "ml_mse",
    "ml_rmse",
    "ml_mae",
    "ml_r2",
    "ml_silhouette",
    "ml_split_mask",
    "ml_take_rows",
    "ml_cross_val_score",
    "value_histogram",
    "value_save_png",
    "value_ndim",
    "value_shape",
    "value_at2",
    "value_set2",
    "value_reshape",
    "value_add",
    "value_sub",
    "value_mul",
    "value_div",
    "value_neg",
    "value_sum_axis",
    "value_mean_axis",
    "value_matmul",
    "value_fit",
    "value_summary",
    "value_save",
    "value_zero_grad",
    "value_to_ndarray",
    "nn_seed",
    "nn_gpu_available",
    "nn_use_gpu",
    "nn_device",
    "nn_set_grad",
    "nn_clear_graph",
    "nn_tensor",
    "nn_from_ndarray",
    "nn_zeros",
    "nn_ones",
    "nn_randn",
    "nn_rand",
    "nn_mse_loss",
    "nn_mae_loss",
    "nn_bce_loss",
    "nn_cross_entropy",
    "tensor_backward",
    "tensor_zero_grad",
    "tensor_item",
    "tensor_grad",
    "tensor_detach",
    "tensor_to_ndarray",
    "tensor_ndim",
    "tensor_size",
    "tensor_len",
    "tensor_shape",
    "tensor_get",
    "tensor_get2",
    "tensor_set",
    "tensor_set2",
    "tensor_text",
    "tensor_free",
    "tensor_add",
    "tensor_sub",
    "tensor_mul",
    "tensor_div",
    "tensor_add_s",
    "tensor_sub_s",
    "tensor_rsub_s",
    "tensor_mul_s",
    "tensor_div_s",
    "tensor_rdiv_s",
    "tensor_neg",
    "tensor_matmul",
    "tensor_transpose",
    "tensor_reshape",
    "tensor_sum",
    "tensor_mean",
    "tensor_sum_axis",
    "tensor_mean_axis",
    "tensor_pow",
    "tensor_exp",
    "tensor_log",
    "tensor_sqrt",
    "tensor_abs",
    "tensor_relu",
    "tensor_leaky_relu",
    "tensor_sigmoid",
    "tensor_tanh",
    "tensor_gelu",
    "tensor_silu",
    "tensor_softmax",
    "tensor_log_softmax",
    "nn_linear",
    "nn_conv2d",
    "nn_maxpool2d",
    "nn_flatten",
    "nn_rnn",
    "nn_rnn_last",
    "nn_attention",
    "nn_layernorm",
    "nn_embedding",
    "nn_dropout",
    "nn_act_relu",
    "nn_act_gelu",
    "nn_act_tanh",
    "nn_act_sigmoid",
    "nn_sequential",
    "layer_add",
    "layer_train",
    "layer_forward",
    "layer_weight",
    "layer_bias",
    "layer_param_count",
    "layer_summary",
    "layer_save",
    "layer_load",
    "layer_free",
    "nn_sgd",
    "nn_adam",
    "optim_add_layer",
    "optim_add_tensor",
    "optim_zero_grad",
    "optim_clip_grad",
    "optim_set_lr",
    "optim_step",
    "optim_free",
    "nlp_tokenize",
    "nlp_ngrams",
    "nlp_word_freq",
    "nlp_dot_sim",
    "nlp_cosine_sim",
    "nlp_l2_dist",
    "nlp_bm25_search",
    "nlp_vocab_new",
    "vocab_fit",
    "vocab_size",
    "vocab_encode",
    "vocab_decode",
    "vocab_tfidf",
    "vocab_tfidf_query",
    "vocab_embed",
    "vocab_free",
    "nlp_index_new",
    "vidx_add",
    "vidx_len",
    "vidx_search",
    "vidx_search_l2",
    "vidx_save",
    "nlp_load_index",
    "vidx_free",
    "img_new",
    "img_load",
    "img_save_png",
    "img_save_ppm",
    "img_width",
    "img_height",
    "img_get_pixel",
    "img_set_pixel",
    "img_fill_rect",
    "img_draw_circle",
    "img_from_ndarray",
    "img_to_ndarray",
    "img_to_tensor",
    "img_to_gray_tensor",
    "img_resize",
    "img_crop",
    "img_flip_h",
    "img_flip_v",
    "img_rotate90",
    "img_grayscale",
    "img_invert",
    "img_brightness",
    "img_contrast",
    "img_threshold",
    "img_convolve",
    "img_blur",
    "img_sharpen",
    "img_edges",
    "img_histogram",
    "img_summary",
    "img_free",
    "etl_validate",
    "etl_is_valid",
    "etl_valid_rows",
    "etl_invalid_rows",
    "etl_profile",
    "etl_dedup",
    "etl_dedup_keep",
    "etl_duplicates",
    "etl_cdc",
    "etl_apply_cdc",
    "etl_watermark_get",
    "etl_watermark_set",
    "etl_filter_since",
    "parquet_write",
    "parquet_read",
    "parquet_schema",
    "parquet_info",
    "xml_parse",
    "xml_open",
    "html_parse",
    "html_open",
    "dom_select",
    "dom_select_one",
    "dom_select_attr",
    "dom_select_one_attr",
    "dom_select_html",
    "dom_count",
    "dom_table",
    "dom_extract",
    "dom_text",
    "dom_to_xml",
    "dom_free",
    "dag_new",
    "dag_task",
    "dag_retry_delay",
    "dag_set",
    "dag_get",
    "dag_has",
    "dag_attempts",
    "dag_log",
    "dag_has_cycle",
    "dag_order",
    "dag_run",
    "dag_report",
    "dag_logs",
    "dag_status",
    "dag_summary",
    "dag_free",
    "cli_new",
    "cli_flag",
    "cli_option",
    "cli_required",
    "cli_parse_argv",
    "cli_parse",
    "cli_parse_str",
    "cli_has",
    "cli_get",
    "cli_get_int",
    "cli_get_float",
    "cli_positionals",
    "cli_error",
    "cli_help",
    "cli_free",
    "term_set_color",
    "term_bold",
    "term_dim",
    "term_underline",
    "term_red",
    "term_green",
    "term_yellow",
    "term_blue",
    "term_magenta",
    "term_cyan",
    "term_gray",
    "term_badge",
    "term_strip",
    "term_rule",
    "term_box",
    "term_table",
    "term_progress",
    "term_kv",
    "suite_new",
    "suite_case",
    "suite_assert_true",
    "suite_assert_false",
    "suite_assert_eq",
    "suite_assert_eq_i64",
    "suite_assert_eq_bool",
    "suite_assert_eq_str",
    "suite_assert_near",
    "suite_assert_contains",
    "suite_assert_gt",
    "suite_assert_lt",
    "suite_passed",
    "suite_failed",
    "suite_total",
    "suite_ok",
    "suite_results",
    "suite_report",
    "suite_free",
    "value_status",
    "value_text",
    "value_report",
    "open_bytes",
    "write_bytes",
    "append_text",
    "append_bytes",
    "replace_file",
    "open_tsv",
    "open_ini",
    "open_json",
    "open_xlsx",
    "open_html",
    "open_docx",
    "open_pdf",
    "open_zip_text",
    "write_csv",
    "write_tsv",
    "write_ini",
    "write_json",
    "write_xlsx",
    "write_html",
    "write_docx",
    "write_pdf",
    "list_zip",
    "extract_zip",
    "add_zip",
    "list_folder",
    "list_files",
    "list_dirs",
    "find_files",
    "folder_size",
    "file_exists",
    "is_file",
    "is_dir",
    "file_size",
    "file_modified",
    "make_folder",
    "remove_file",
    "remove_folder",
    "remove_tree",
    "touch",
    "rename",
    "copy_file",
    "copy_tree",
    "current_folder",
    "set_folder",
    "path_join",
    "path_name",
    "path_parent",
    "path_ext",
    "env",
    "set_env",
    "list_env",
    "hostname",
    "user_name",
    "os_name",
    "cpu_count",
    "run",
    "http_get",
    "http_post",
    "http_call",
    "html_text",
    "text_len",
    "text_slice",
    "text_find",
    "text_count",
    "text_contains",
    "text_starts",
    "text_ends",
    "text_lower",
    "text_upper",
    "text_trim",
    "text_replace",
    "text_replace_all",
    "text_lines",
    "table_parse",
    "text_split",
    "text_join",
    "bytes_find",
    "bytes_slice",
    "bytes_replace",
];

#[derive(Clone)]
struct Sig {
    params: Vec<(String, Ty)>,
    ret: Ty,
    gpu: bool,
    is_extern: bool,
    span: Span,
}

struct Scope {
    vars: HashMap<String, Ty>,
    immutable: HashSet<String>,
    texts: HashMap<String, String>,
}

struct Checker<'a> {
    sigs: &'a HashMap<String, Sig>,
    scopes: Vec<Scope>,
    ret: Ty,
    gpu: bool,
    loops: i32,
}

thread_local! {
    static STRUCTS: RefCell<Vec<(String, Vec<(String, Ty)>)>> = RefCell::new(Vec::new());
    static ENUMS: RefCell<Vec<ir::EnumDef>> = RefCell::new(Vec::new());
}

pub fn check(program: ast::Program) -> Result<ir::Program> {
    let structs = load_structs(&program.items)?;
    let enums = load_enums(&program.items)?;
    let mut sigs = HashMap::new();
    for item in &program.items {
        match item {
            ast::Item::Struct { .. } | ast::Item::Enum { .. } | ast::Item::Import { .. } => {}
            ast::Item::Extern {
                name,
                params,
                ret,
                span,
            } => {
                insert_sig(&mut sigs, name, extern_sig(params, ret, *span)?)?;
            }
            ast::Item::Function {
                gpu,
                name,
                params,
                ret,
                span,
                ..
            } => {
                let mut sig = fn_sig(*gpu, params, ret.as_ref(), *span)?;
                if name == "main" && ret.is_none() && !gpu {
                    sig.ret = Ty::I32;
                }
                insert_sig(&mut sigs, name, sig)?;
            }
        }
    }

    let mut externs = Vec::new();
    let mut functions = Vec::new();
    for item in &program.items {
        match item {
            ast::Item::Extern { name, .. } => {
                let sig = &sigs[name];
                externs.push(ir::Extern {
                    name: name.clone(),
                    params: sig.params.clone(),
                    ret: sig.ret.clone(),
                });
            }
            ast::Item::Struct { .. } | ast::Item::Enum { .. } | ast::Item::Import { .. } => {}
            ast::Item::Function {
                gpu,
                name,
                body,
                ret,
                span,
                ..
            } => {
                let sig = &sigs[name];
                let mut checker = Checker {
                    sigs: &sigs,
                    scopes: Vec::new(),
                    ret: sig.ret.clone(),
                    gpu: *gpu,
                    loops: 0,
                };
                checker.push();
                for (pname, pty) in &sig.params {
                    checker.define(pname, pty.clone(), *span)?;
                }
                if *gpu {
                    checker.define("gid", Ty::I64, *span)?;
                    checker.scopes.last_mut().unwrap().immutable.insert("gid".into());
                }
                let mut source = body.clone();
                if ret.is_some() && sig.ret != Ty::Void {
                    promote_tail(&mut source);
                }
                let mut body = checker.check_block(&source)?;
                if name == "main" && sig.ret == Ty::I32 && !always_returns(&body) {
                    body.push(ir::Stmt {
                        kind: ir::StmtKind::Return(Some(ir::Expr {
                            kind: ir::ExprKind::Int(0),
                            ty: Ty::I32,
                            span: *span,
                        })),
                        span: *span,
                    });
                }
                if sig.ret != Ty::Void && !always_returns(&body) {
                    return Err(CompileError::new(
                        *span,
                        format!("'{name}' must return {} on every path", sig.ret.display()),
                    ));
                }
                if name == "main" && (sig.gpu || sig.ret != Ty::I32 || !sig.params.is_empty()) {
                    return Err(CompileError::new(
                        *span,
                        "main takes no parameters and returns i32",
                    ));
                }
                let launch_param = if *gpu {
                    Some(
                        sig.params
                            .iter()
                            .position(|(_, ty)| *ty == Ty::I64)
                            .expect("gpu launch param checked earlier"),
                    )
                } else {
                    None
                };
                functions.push(ir::Function {
                    name: name.clone(),
                    gpu: *gpu,
                    params: sig.params.clone(),
                    ret: sig.ret.clone(),
                    body,
                    span: *span,
                    launch_param,
                });
            }
        }
    }

    let safe = parallel_safe_set(&functions);
    for function in &functions {
        validate_parallel(function, &safe)?;
        if function.gpu {
            validate_gpu(function)?;
        }
    }

    Ok(ir::Program {
        externs,
        functions,
        structs,
        enums,
        break_line: 0,
    })
}

fn load_structs(items: &[ast::Item]) -> Result<Vec<ir::StructDef>> {
    STRUCTS.with(|slots| slots.borrow_mut().clear());
    let mut defs = Vec::new();
    for item in items {
        let ast::Item::Struct { name, fields, span } = item else {
            continue;
        };
        if STRUCTS.with(|slots| slots.borrow().iter().any(|(found, _)| found == name)) {
            return Err(CompileError::new(*span, format!("'{name}' is already defined")));
        }
        STRUCTS.with(|slots| slots.borrow_mut().push((name.clone(), Vec::new())));
        let mut resolved = Vec::new();
        let mut seen = HashSet::new();
        for field in fields {
            if !seen.insert(field.name.clone()) {
                return Err(CompileError::new(
                    field.span,
                    format!("duplicate field '{}'", field.name),
                ));
            }
            let ty = resolve_type(&field.ty)?;
            if ty == Ty::Void {
                return Err(CompileError::new(field.span, "a field cannot have type void"));
            }
            if matches!(&ty, Ty::Struct(found) if found == name) {
                return Err(CompileError::new(
                    field.span,
                    "a struct cannot contain itself by value",
                ));
            }
            resolved.push((field.name.clone(), ty));
        }
        STRUCTS.with(|slots| {
            if let Some(slot) = slots.borrow_mut().iter_mut().find(|(found, _)| found == name) {
                slot.1 = resolved.clone();
            }
        });
        defs.push(ir::StructDef {
            name: name.clone(),
            fields: resolved,
        });
    }
    Ok(defs)
}

fn insert_sig(sigs: &mut HashMap<String, Sig>, name: &str, sig: Sig) -> Result<()> {
    if is_module(name) {
        return Err(CompileError::new(
            sig.span,
            format!("'{name}' is a module"),
        ));
    }
    if STRUCTS.with(|slots| slots.borrow().iter().any(|(found, _)| found == name)) {
        return Err(CompileError::new(sig.span, format!("'{name}' is a struct")));
    }
    if variant_owner(name).is_some() {
        return Err(CompileError::new(sig.span, format!("'{name}' is a case")));
    }
    if RESERVED.contains(&name)
        || crate::math::lookup(name).is_some()
        || is_open_kind(name)
        || is_run_kind(name)
        || is_query_kind(name)
        || is_cloud_kind(name)
    {
        return Err(CompileError::new(
            sig.span,
            format!("'{name}' is a prelude function"),
        ));
    }
    if sigs.contains_key(name) {
        return Err(CompileError::new(
            sig.span,
            format!("'{name}' is already defined"),
        ));
    }
    sigs.insert(name.to_string(), sig);
    Ok(())
}

fn extern_sig(params: &[ast::Param], ret: &ast::AstTy, span: Span) -> Result<Sig> {
    let ret = resolve_type(ret)?;
    Ok(Sig {
        params: value_params(params)?,
        ret,
        gpu: false,
        is_extern: true,
        span,
    })
}

fn fn_sig(
    gpu: bool,
    params: &[ast::Param],
    ret: Option<&ast::AstTy>,
    span: Span,
) -> Result<Sig> {
    if gpu && ret.is_some() {
        return Err(CompileError::new(
            span,
            "a gpu function cannot return a value",
        ));
    }
    let params = value_params(params)?;
    if gpu && params.iter().any(|(n, _)| n == "gid") {
        return Err(CompileError::new(
            span,
            "'gid' is the gpu thread index and cannot be a parameter",
        ));
    }
    if gpu && params.iter().any(|(_, ty)| ty.is_handle()) {
        return Err(CompileError::new(span, "a gpu function cannot use a table, list, or map"));
    }
    if gpu && !params.iter().any(|(_, ty)| *ty == Ty::I64) {
        return Err(CompileError::new(
            span,
            "a gpu function needs an i64 parameter; it is the launch count and the length of each pointer buffer",
        ));
    }
    let ret = match ret {
        Some(ty) => resolve_type(ty)?,
        None => Ty::Void,
    };
    Ok(Sig {
        params,
        ret,
        gpu,
        is_extern: false,
        span,
    })
}

fn value_params(params: &[ast::Param]) -> Result<Vec<(String, Ty)>> {
    let mut out = Vec::new();
    let mut seen = HashSet::new();
    for param in params {
        if !seen.insert(param.name.clone()) {
            return Err(CompileError::new(
                param.span,
                format!("duplicate parameter '{}'", param.name),
            ));
        }
        let ty = resolve_type(&param.ty)?;
        if ty == Ty::Void {
            return Err(CompileError::new(
                param.span,
                "a parameter cannot have type void",
            ));
        }
        out.push((param.name.clone(), ty));
    }
    Ok(out)
}

fn load_enums(items: &[ast::Item]) -> Result<Vec<ir::EnumDef>> {
    ENUMS.with(|slots| slots.borrow_mut().clear());
    for item in items {
        let ast::Item::Enum { name, span, .. } = item else {
            continue;
        };
        if STRUCTS.with(|slots| slots.borrow().iter().any(|(found, _)| found == name))
            || ENUMS.with(|slots| slots.borrow().iter().any(|def| def.name == *name))
        {
            return Err(CompileError::new(*span, format!("'{name}' is already defined")));
        }
        ENUMS.with(|slots| {
            slots.borrow_mut().push(ir::EnumDef {
                name: name.clone(),
                variants: Vec::new(),
            })
        });
    }
    for item in items {
        let ast::Item::Enum { name, variants, span } = item else {
            continue;
        };
        let mut resolved = Vec::new();
        let mut seen = HashSet::new();
        for variant in variants {
            if !seen.insert(variant.name.clone()) || variant_owner(&variant.name).is_some() {
                return Err(CompileError::new(
                    variant.span,
                    format!("'{}' is already a case", variant.name),
                ));
            }
            let mut fields = Vec::new();
            let mut field_names = HashSet::new();
            for field in &variant.fields {
                if !field_names.insert(field.name.clone()) {
                    return Err(CompileError::new(
                        field.span,
                        format!("duplicate field '{}'", field.name),
                    ));
                }
                let ty = resolve_type(&field.ty)?;
                if matches!(&ty, Ty::Enum(found) if found == name) {
                    return Err(CompileError::new(*span, format!("'{name}' cannot contain itself")));
                }
                fields.push((field.name.clone(), ty));
            }
            resolved.push((variant.name.clone(), fields));
        }
        ENUMS.with(|slots| {
            if let Some(def) = slots.borrow_mut().iter_mut().find(|def| def.name == *name) {
                def.variants = resolved.clone();
            }
        });
    }
    Ok(ENUMS.with(|slots| slots.borrow().clone()))
}

pub fn enum_variant_names(name: &str) -> Vec<String> {
    ENUMS.with(|slots| {
        slots
            .borrow()
            .iter()
            .find(|def| def.name == name)
            .map(|def| def.variants.iter().map(|(variant, _)| variant.clone()).collect())
            .unwrap_or_default()
    })
}

fn variant_owner(name: &str) -> Option<(String, i64, Vec<(String, Ty)>)> {
    ENUMS.with(|slots| {
        for def in slots.borrow().iter() {
            for (index, (variant, fields)) in def.variants.iter().enumerate() {
                if variant == name {
                    return Some((def.name.clone(), index as i64, fields.clone()));
                }
            }
        }
        None
    })
}

fn promote_tail(stmts: &mut [ast::Stmt]) {
    let Some(last) = stmts.last_mut() else {
        return;
    };
    if last.semi {
        return;
    }
    match &mut last.kind {
        ast::StmtKind::Expr(expr) => {
            let expr = expr.clone();
            last.kind = ast::StmtKind::Return(Some(expr));
        }
        ast::StmtKind::If { then_body, else_body, .. } => {
            promote_tail(then_body);
            promote_tail(else_body);
        }
        ast::StmtKind::Switch { cases, default, .. } => {
            for (_, body) in cases {
                promote_tail(body);
            }
            promote_tail(default);
        }
        ast::StmtKind::Match { arms, default, .. } => {
            for arm in arms {
                promote_tail(&mut arm.body);
            }
            promote_tail(default);
        }
        _ => {}
    }
}

fn resolve_type(ty: &ast::AstTy) -> Result<Ty> {
    match ty {
        ast::AstTy::Named(name, span) => match name.as_str() {
            "i8" | "byte" => Ok(Ty::I8),
            "i32" => Ok(Ty::I32),
            "i64" | "int" => Ok(Ty::I64),
            "f32" => Ok(Ty::F32),
            "f64" | "float" => Ok(Ty::F64),
            "bool" => Ok(Ty::Bool),
            "void" => Ok(Ty::Void),
            "csv" | "table" => Ok(Ty::Table),
            "list" => Ok(Ty::List),
            "map" => Ok(Ty::Map),
            "db" => Ok(Ty::Db),
            "app" => Ok(Ty::WebApp),
            "web" => Ok(Ty::WebCtx),
            "ws" => Ok(Ty::WsConn),
            "task" => Ok(Ty::WebTask),
            "chart" => Ok(Ty::Chart),
            "dash" => Ok(Ty::Dash),
            "array" => Ok(Ty::Array),
            "model" => Ok(Ty::Model),
            "tensor" => Ok(Ty::Tensor),
            "layer" => Ok(Ty::Layer),
            "optimizer" => Ok(Ty::Optim),
            "vocab" => Ok(Ty::Vocab),
            "vecindex" => Ok(Ty::VecIndex),
            "image" => Ok(Ty::Image),
            "dom" => Ok(Ty::Dom),
            "dag" => Ok(Ty::Dag),
            "cli" => Ok(Ty::Cli),
            "suite" => Ok(Ty::Suite),
            "text" => Ok(Ty::Ptr(Box::new(Ty::I8))),
            other => {
                let known = STRUCTS.with(|slots| slots.borrow().iter().any(|(found, _)| found == other));
                if known {
                    Ok(Ty::Struct(other.to_string()))
                } else if ENUMS.with(|slots| slots.borrow().iter().any(|def| def.name == other)) {
                    Ok(Ty::Enum(other.to_string()))
                } else {
                    Err(CompileError::new(*span, format!("unknown type '{name}'")))
                }
            }
        },
        ast::AstTy::Ptr(inner) => Ok(Ty::Ptr(Box::new(resolve_type(inner)?))),
    }
}

impl<'a> Checker<'a> {
    fn push(&mut self) {
        self.scopes.push(Scope {
            vars: HashMap::new(),
            immutable: HashSet::new(),
            texts: HashMap::new(),
        });
    }

    fn pop(&mut self) {
        self.scopes.pop();
    }

    fn define(&mut self, name: &str, ty: Ty, span: Span) -> Result<()> {
        if is_module(name) {
            return Err(CompileError::new(span, format!("'{name}' is a module")));
        }
        let scope = self.scopes.last_mut().unwrap();
        if scope.vars.contains_key(name) {
            return Err(CompileError::new(
                span,
                format!("'{name}' is already defined in this block"),
            ));
        }
        scope.vars.insert(name.to_string(), ty);
        Ok(())
    }

    fn note_text(&mut self, name: &str, expr: &ast::Expr) {
        let text = match &expr.kind {
            ast::ExprKind::Str(text) => Some(text.clone()),
            _ => None,
        };
        for scope in self.scopes.iter_mut().rev() {
            if scope.vars.contains_key(name) {
                if let Some(text) = text {
                    scope.texts.insert(name.to_string(), text);
                } else {
                    scope.texts.remove(name);
                }
                return;
            }
        }
    }

    fn known_text(&self, name: &str) -> Option<String> {
        for scope in self.scopes.iter().rev() {
            if scope.vars.contains_key(name) {
                return scope.texts.get(name).cloned();
            }
        }
        None
    }

    fn lookup(&self, name: &str) -> Option<Ty> {
        for scope in self.scopes.iter().rev() {
            if let Some(ty) = scope.vars.get(name) {
                return Some(ty.clone());
            }
        }
        None
    }

    fn is_immutable(&self, name: &str) -> bool {
        for scope in self.scopes.iter().rev() {
            if scope.immutable.contains(name) {
                return true;
            }
            if scope.vars.contains_key(name) {
                return false;
            }
        }
        false
    }

    fn check_block(&mut self, stmts: &[ast::Stmt]) -> Result<Vec<ir::Stmt>> {
        let mut out = Vec::new();
        for stmt in stmts {
            out.push(self.check_stmt(stmt)?);
        }
        Ok(out)
    }

    fn check_stmt(&mut self, stmt: &ast::Stmt) -> Result<ir::Stmt> {
        let span = stmt.span;
        let kind = match &stmt.kind {
            ast::StmtKind::Let { name, ty, init } => {
                if self.gpu && name == "gid" {
                    return Err(CompileError::new(span, "cannot redeclare 'gid'"));
                }
                let source = init.as_ref();
                let (ty, init) = if let Some(ann) = ty {
                    let ty = resolve_type(ann)?;
                    if ty == Ty::Void {
                        return Err(CompileError::new(span, "a variable cannot have type void"));
                    }
                    let init = match init {
                        Some(expr) => Some(self.check_expr(expr, Some(&ty))?),
                        None => None,
                    };
                    (ty, init)
                } else {
                    let expr = init.as_ref().unwrap();
                    let checked = self.check_expr(expr, None)?;
                    if checked.ty == Ty::Void {
                        return Err(CompileError::new(span, "cannot store a void value"));
                    }
                    (checked.ty.clone(), Some(checked))
                };
                self.define(name, ty.clone(), span)?;
                if let Some(expr) = source {
                    self.note_text(name, expr);
                }
                ir::StmtKind::Let {
                    name: name.clone(),
                    ty,
                    init,
                }
            }
            ast::StmtKind::Set { lhs, op, rhs } => {
                if let ast::ExprKind::Index {
                    base,
                    index,
                    index2: Some(col),
                } = &lhs.kind
                {
                    if !matches!(op, AssignOp::Eq) {
                        return Err(CompileError::new(span, "an indexed cell is assigned with ="));
                    }
                    let base = self.check_expr(base, None)?;
                    if base.ty == Ty::Array {
                        if self.gpu {
                            return Err(CompileError::new(span, "a gpu function cannot use an array"));
                        }
                        let row = self.expect_int(index)?;
                        let col_i = self.expect_int(col)?;
                        let val = self.arg_f64(rhs)?;
                        ir::StmtKind::Expr(ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "nd_set2".into(),
                                args: vec![base, row, col_i, val],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Void,
                            span,
                        })
                    } else if base.ty == Ty::Tensor {
                        if self.gpu {
                            return Err(CompileError::new(span, "a gpu function cannot use a tensor"));
                        }
                        let row = self.expect_int(index)?;
                        let col_i = self.expect_int(col)?;
                        let val = self.arg_f64(rhs)?;
                        ir::StmtKind::Expr(ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "tensor_set2".into(),
                                args: vec![base, row, col_i, val],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Void,
                            span,
                        })
                    } else if base.ty != Ty::Table {
                        return Err(CompileError::new(span, "a table or array cell is written x[row, col]"));
                    } else {
                    let row = self.check_expr(index, Some(&Ty::I64))?;
                    let col = self.check_expr(col, Some(&Ty::I64))?;
                    let value = self.check_expr(rhs, None)?;
                    let (call_name, value) = if value.ty == str_ty() {
                        ("csv_set", value)
                    } else if value.ty.is_numeric() {
                        let value = if value.ty == Ty::F64 {
                            value
                        } else {
                            ir::Expr {
                                kind: ir::ExprKind::Cast { expr: Box::new(value) },
                                ty: Ty::F64,
                                span,
                            }
                        };
                        ("csv_set_num", value)
                    } else {
                        return Err(CompileError::new(span, "a table cell is text or a number"));
                    };
                    ir::StmtKind::Expr(ir::Expr {
                        kind: ir::ExprKind::Call {
                            name: call_name.to_string(),
                            args: vec![base, row, col, value],
                            kind: CallKind::Builtin,
                        },
                        ty: Ty::Void,
                        span,
                    })
                    }
                } else if let ast::ExprKind::Index {
                    base,
                    index,
                    index2: None,
                } = &lhs.kind
                {
                    let base_checked = self.check_expr(base, None)?;
                    if base_checked.ty == Ty::List {
                        if !matches!(op, AssignOp::Eq) {
                            return Err(CompileError::new(span, "a list element is assigned with ="));
                        }
                        if self.gpu {
                            return Err(CompileError::new(span, "a gpu function cannot use a list"));
                        }
                        let idx = self.check_expr(index, Some(&Ty::I64))?;
                        let (call_name, val) = self.typed_val_call("list_set", rhs, span)?;
                        ir::StmtKind::Expr(ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: call_name.to_string(),
                                args: vec![base_checked, idx, val],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Void,
                            span,
                        })
                    } else if base_checked.ty == Ty::Map {
                        if !matches!(op, AssignOp::Eq) {
                            return Err(CompileError::new(span, "a map entry is assigned with ="));
                        }
                        if self.gpu {
                            return Err(CompileError::new(span, "a gpu function cannot use a map"));
                        }
                        let key = self.arg_str(index)?;
                        let (call_name, val) = self.typed_val_call("map_set", rhs, span)?;
                        ir::StmtKind::Expr(ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: call_name.to_string(),
                                args: vec![base_checked, key, val],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Void,
                            span,
                        })
                    } else if base_checked.ty == Ty::Array {
                        if !matches!(op, AssignOp::Eq) {
                            return Err(CompileError::new(span, "an array element is assigned with ="));
                        }
                        if self.gpu {
                            return Err(CompileError::new(span, "a gpu function cannot use an array"));
                        }
                        let idx = self.expect_int(index)?;
                        let val = self.arg_f64(rhs)?;
                        ir::StmtKind::Expr(ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "nd_set".into(),
                                args: vec![base_checked, idx, val],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Void,
                            span,
                        })
                    } else if base_checked.ty == Ty::Tensor {
                        if !matches!(op, AssignOp::Eq) {
                            return Err(CompileError::new(span, "a tensor element is assigned with ="));
                        }
                        if self.gpu {
                            return Err(CompileError::new(span, "a gpu function cannot use a tensor"));
                        }
                        let idx = self.expect_int(index)?;
                        let val = self.arg_f64(rhs)?;
                        ir::StmtKind::Expr(ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "tensor_set".into(),
                                args: vec![base_checked, idx, val],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Void,
                            span,
                        })
                    } else {
                        let lhs = self.as_lvalue(lhs)?;
                        let rhs = self.check_expr(rhs, Some(lhs.ty()))?;
                        if !matches!(op, AssignOp::Eq) && !lhs.ty().is_numeric() {
                            return Err(CompileError::new(
                                span,
                                format!("cannot update a {}", lhs.ty().display()),
                            ));
                        }
                        ir::StmtKind::Set {
                            lhs,
                            op: *op,
                            rhs,
                        }
                    }
                } else if matches!(op, AssignOp::Eq) && matches!(&lhs.kind, ast::ExprKind::Var(_)) {
                    let ast::ExprKind::Var(name) = &lhs.kind else {
                        unreachable!()
                    };
                    if self.lookup(name).is_none() {
                        let checked = self.check_expr(rhs, None)?;
                        if checked.ty == Ty::Void {
                            return Err(CompileError::new(span, "cannot store a void value"));
                        }
                        let ty = checked.ty.clone();
                        self.define(name, ty.clone(), span)?;
                        self.note_text(name, rhs);
                        ir::StmtKind::Let {
                            name: name.clone(),
                            ty,
                            init: Some(checked),
                        }
                    } else {
                        self.note_text(name, rhs);
                        let lhs = self.as_lvalue(lhs)?;
                        if let LValue::Var { name, .. } = &lhs {
                            if self.is_immutable(name) {
                                return Err(CompileError::new(
                                    span,
                                    format!("'{name}' cannot be assigned"),
                                ));
                            }
                        }
                        let rhs = self.check_expr(rhs, Some(lhs.ty()))?;
                        ir::StmtKind::Set { lhs, op: *op, rhs }
                    }
                } else if let Some(place) = self.struct_place(lhs)? {
                    if !matches!(op, AssignOp::Eq) && !place.ty().is_numeric() {
                        return Err(CompileError::new(span, "a field is updated with ="));
                    }
                    let rhs = self.check_expr(rhs, Some(place.ty()))?;
                    ir::StmtKind::Set {
                        lhs: place,
                        op: *op,
                        rhs,
                    }
                } else {
                let lhs = self.as_lvalue(lhs)?;
                if let LValue::Var { name, .. } = &lhs {
                    if self.is_immutable(name) {
                        return Err(CompileError::new(
                            span,
                            format!("'{name}' cannot be assigned"),
                        ));
                    }
                }
                let rhs = self.check_expr(rhs, Some(lhs.ty()))?;
                if !matches!(op, AssignOp::Eq) && !lhs.ty().is_numeric() {
                    return Err(CompileError::new(
                        span,
                        format!("cannot update a {}", lhs.ty().display()),
                    ));
                }
                ir::StmtKind::Set {
                    lhs,
                    op: *op,
                    rhs,
                }
                }
            }
            ast::StmtKind::Expr(expr) => ir::StmtKind::Expr(self.check_expr(expr, None)?),
            ast::StmtKind::If {
                cond,
                then_body,
                else_body,
            } => {
                let cond = self.check_expr(cond, Some(&Ty::Bool))?;
                self.push();
                let then_body = self.check_block(then_body)?;
                self.pop();
                self.push();
                let else_body = self.check_block(else_body)?;
                self.pop();
                ir::StmtKind::If {
                    cond,
                    then_body,
                    else_body,
                }
            }
            ast::StmtKind::While { cond, body } => {
                let cond = self.check_expr(cond, Some(&Ty::Bool))?;
                self.loops += 1;
                self.push();
                let body = self.check_block(body)?;
                self.pop();
                self.loops -= 1;
                ir::StmtKind::While { cond, body }
            }
            ast::StmtKind::Break => {
                if self.loops == 0 {
                    return Err(CompileError::new(span, "break is outside a loop"));
                }
                ir::StmtKind::Break
            }
            ast::StmtKind::Continue => {
                if self.loops == 0 {
                    return Err(CompileError::new(span, "continue is outside a loop"));
                }
                ir::StmtKind::Continue
            }
            ast::StmtKind::Match { expr, arms, default } => self.check_match(expr, arms, default, span)?,
            ast::StmtKind::Switch { expr, cases, default } => {
                let expr = self.check_expr(expr, None)?;
                let text = expr.ty == str_ty();
                if !text && !expr.ty.is_int() {
                    return Err(CompileError::new(span, "switch needs an int or text"));
                }
                let mut out = Vec::new();
                for (label, body) in cases {
                    let label = self.check_expr(label, Some(&expr.ty))?;
                    self.push();
                    let body = self.check_block(body)?;
                    self.pop();
                    out.push((label, body));
                }
                self.push();
                let default = self.check_block(default)?;
                self.pop();
                ir::StmtKind::Switch {
                    expr,
                    cases: out,
                    default,
                }
            }
            ast::StmtKind::For {
                parallel,
                index,
                start,
                end,
                reduce,
                body,
            } => {
                if *parallel && self.gpu {
                    return Err(CompileError::new(
                        span,
                        "parallel for is not allowed inside a gpu function",
                    ));
                }
                let start = self.expect_int(start)?;
                let end = self.expect_int(end)?;
                let reduce = if let Some(name) = reduce {
                    let ty = self.lookup(name).ok_or_else(|| {
                        CompileError::new(span, format!("reduction variable '{name}' is not defined"))
                    })?;
                    if !ty.is_numeric() {
                        return Err(CompileError::new(
                            span,
                            format!("reduction variable '{name}' must be numeric"),
                        ));
                    }
                    if name == index {
                        return Err(CompileError::new(
                            span,
                            "the loop index cannot be the reduction variable",
                        ));
                    }
                    Some((name.clone(), ty))
                } else {
                    None
                };
                self.push();
                self.define(index, Ty::I64, span)?;
                self.scopes.last_mut().unwrap().immutable.insert(index.clone());
                if !*parallel {
                    self.loops += 1;
                }
                let body = self.check_block(body)?;
                if !*parallel {
                    self.loops -= 1;
                }
                self.pop();
                if *parallel {
                    let reduce = match reduce {
                        Some((var, ty)) => Some(infer_reduce(&body, &var, ty, span)?),
                        None => None,
                    };
                    ir::StmtKind::Parallel {
                        index: index.clone(),
                        start,
                        end,
                        reduce,
                        body,
                    }
                } else {
                    if reduce.is_some() {
                        return Err(CompileError::new(
                            span,
                            "reduce is only valid on parallel for",
                        ));
                    }
                    ir::StmtKind::For {
                        index: index.clone(),
                        start,
                        end,
                        body,
                    }
                }
            }
            ast::StmtKind::Return(value) => {
                let value = match value {
                    None => {
                        if self.ret != Ty::Void {
                            return Err(CompileError::new(
                                span,
                                format!("return a {}", self.ret.display()),
                            ));
                        }
                        None
                    }
                    Some(expr) => {
                        if self.ret == Ty::Void {
                            return Err(CompileError::new(span, "this function does not return a value"));
                        }
                        Some(self.check_expr(expr, Some(&self.ret.clone()))?)
                    }
                };
                ir::StmtKind::Return(value)
            }
            ast::StmtKind::Overlap { cpu, gpu } => {
                if self.gpu {
                    return Err(CompileError::new(span, "overlap is not allowed inside a gpu function"));
                }
                self.push();
                let cpu = self.check_block(cpu)?;
                self.pop();
                if gpu.len() != 1 {
                    return Err(CompileError::new(
                        span,
                        "the gpu block must be a single gpu function call",
                    ));
                }
                let ast::StmtKind::Expr(expr) = &gpu[0].kind else {
                    return Err(CompileError::new(
                        span,
                        "the gpu block must be a single gpu function call",
                    ));
                };
                let gpu = self.check_expr(expr, None)?;
                match &gpu.kind {
                    ir::ExprKind::Call { kind: CallKind::GpuLaunch, .. } => {}
                    _ => {
                        return Err(CompileError::new(
                            span,
                            "the gpu block must call a gpu function",
                        ));
                    }
                }
                ir::StmtKind::Overlap { cpu, gpu }
            }
            ast::StmtKind::AtomicAdd { lhs, rhs } => {
                if self.gpu {
                    return Err(CompileError::new(span, "atomics are not allowed inside a gpu function"));
                }
                let lhs = self.as_lvalue(lhs)?;
                let elem = atomic_place_ty(lhs.ty()).ok_or_else(|| {
                    CompileError::new(span, "atomic += supports i32, i64, *i32, and *i64")
                })?;
                let rhs = self.check_expr(rhs, Some(&elem))?;
                ir::StmtKind::AtomicAdd { lhs, rhs }
            }
        };
        Ok(ir::Stmt { kind, span })
    }

    fn expect_int(&mut self, expr: &ast::Expr) -> Result<ir::Expr> {
        let checked = if is_num_lit(expr) {
            self.check_expr(expr, Some(&Ty::I64))?
        } else {
            self.check_expr(expr, None)?
        };
        if !checked.ty.is_int() {
            return Err(CompileError::new(
                expr.span,
                format!("expected an integer, found {}", checked.ty.display()),
            ));
        }
        self.cast_int(checked, &Ty::I64)
    }

    fn cast_int(&self, expr: ir::Expr, want: &Ty) -> Result<ir::Expr> {
        if expr.ty == *want {
            return Ok(expr);
        }
        let span = expr.span;
        Ok(ir::Expr {
            kind: ir::ExprKind::Cast { expr: Box::new(expr) },
            ty: want.clone(),
            span,
        })
    }

    fn check_expr(&mut self, expr: &ast::Expr, expect: Option<&Ty>) -> Result<ir::Expr> {
        let span = expr.span;
        let built = match &expr.kind {
            ast::ExprKind::Int(text) => self.int_literal(text, span, expect)?,
            ast::ExprKind::Float(text) => self.float_literal(text, span, expect)?,
            ast::ExprKind::Bool(value) => ir::Expr {
                kind: ir::ExprKind::Bool(*value),
                ty: Ty::Bool,
                span,
            },
            ast::ExprKind::Str(value) => ir::Expr {
                kind: ir::ExprKind::Str(value.clone()),
                ty: Ty::Ptr(Box::new(Ty::I8)),
                span,
            },
            ast::ExprKind::Null => {
                let ty = match expect {
                    Some(Ty::Ptr(inner)) => Ty::Ptr(inner.clone()),
                    Some(other) => {
                        return Err(CompileError::new(
                            span,
                            format!("null is a pointer, not {}", other.display()),
                        ));
                    }
                    None => Ty::Ptr(Box::new(Ty::Void)),
                };
                ir::Expr {
                    kind: ir::ExprKind::Null,
                    ty,
                    span,
                }
            }
            ast::ExprKind::Var(name) => {
                if let Some(ty) = self.lookup(name) {
                    ir::Expr {
                        kind: ir::ExprKind::Var(name.clone()),
                        ty,
                        span,
                    }
                } else if let Some(expr) = self.unit_case(name, span)? {
                    expr
                } else if crate::math::lookup(name).is_some_and(|(_, form)| form == crate::math::Form::Const)
                {
                    math_const(name, span, expect)
                } else {
                    return Err(CompileError::new(span, format!("'{name}' is not defined")));
                }
            }
            ast::ExprKind::Unary { op, expr } => self.check_unary(*op, expr, span, expect)?,
            ast::ExprKind::Binary { op, left, right } => {
                self.check_binary(*op, left, right, span, expect)?
            }
            ast::ExprKind::Call { name, args } => self.check_call(name, args, span, expect)?,
            ast::ExprKind::Index { base, index, index2 } => {
                if let Some(col) = index2 {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use 2D handle indexing"));
                    }
                    let base = self.check_expr(base, None)?;
                    if base.ty == Ty::Array {
                        let row = self.expect_int(index)?;
                        let col = self.expect_int(col)?;
                        ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "nd_at2".into(),
                                args: vec![base, row, col],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::F64,
                            span,
                        }
                    } else if base.ty == Ty::Tensor {
                        let row = self.expect_int(index)?;
                        let col = self.expect_int(col)?;
                        ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "tensor_get2".into(),
                                args: vec![base, row, col],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::F64,
                            span,
                        }
                    } else if base.ty != Ty::Table {
                        return Err(CompileError::new(span, "a csv or array cell is written x[row, col]"));
                    } else {
                        let row = self.check_expr(index, Some(&Ty::I64))?;
                        let col = self.check_expr(col, Some(&Ty::I64))?;
                        ir::Expr {
                            kind: ir::ExprKind::Call {
                                name: "csv_at".into(),
                                args: vec![base, row, col],
                                kind: CallKind::Builtin,
                            },
                            ty: Ty::Ptr(Box::new(Ty::I8)),
                            span,
                        }
                    }
                } else {
                let base = self.check_expr(base, None)?;
                if base.ty == Ty::Table {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use a csv"));
                    }
                    let index = self.check_expr(index, None)?;
                    if index.ty != str_ty() {
                        return Err(CompileError::new(
                            span,
                            "a column is sheet['name'], and a cell is sheet[row, col]",
                        ));
                    }
                    ir::Expr {
                        kind: ir::ExprKind::Call {
                            name: "csv_column".into(),
                            args: vec![base, index],
                            kind: CallKind::Builtin,
                        },
                        ty: Ty::Table,
                        span,
                    }
                } else if base.ty == Ty::List {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use a list"));
                    }
                    let index = self.expect_int(index)?;
                    ir::Expr {
                        kind: ir::ExprKind::Call {
                            name: "list_get".into(),
                            args: vec![base, index],
                            kind: CallKind::Builtin,
                        },
                        ty: str_ty(),
                        span,
                    }
                } else if base.ty == Ty::Map {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use a map"));
                    }
                    let index = self.arg_str(index)?;
                    ir::Expr {
                        kind: ir::ExprKind::Call {
                            name: "map_get".into(),
                            args: vec![base, index],
                            kind: CallKind::Builtin,
                        },
                        ty: str_ty(),
                        span,
                    }
                } else if base.ty == Ty::Array {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use an array"));
                    }
                    let index = self.expect_int(index)?;
                    ir::Expr {
                        kind: ir::ExprKind::Call {
                            name: "nd_get".into(),
                            args: vec![base, index],
                            kind: CallKind::Builtin,
                        },
                        ty: Ty::F64,
                        span,
                    }
                } else if base.ty == Ty::Tensor {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use a tensor"));
                    }
                    let index = self.expect_int(index)?;
                    ir::Expr {
                        kind: ir::ExprKind::Call {
                            name: "tensor_get".into(),
                            args: vec![base, index],
                            kind: CallKind::Builtin,
                        },
                        ty: Ty::F64,
                        span,
                    }
                } else {
                let elem = match &base.ty {
                    Ty::Ptr(inner) if **inner != Ty::Void => (**inner).clone(),
                    _ => {
                        return Err(CompileError::new(
                            span,
                            format!("cannot index a {}", base.ty.display()),
                        ));
                    }
                };
                let index = self.expect_int(index)?;
                ir::Expr {
                    kind: ir::ExprKind::Index {
                        base: Box::new(base),
                        index: Box::new(index),
                    },
                    ty: elem,
                    span,
                }
                }
                }
            }
            ast::ExprKind::Cast { expr, ty } => {
                let ty = resolve_type(ty)?;
                if ty == Ty::Void {
                    return Err(CompileError::new(span, "cannot cast to void"));
                }
                let expr = self.check_expr(expr, None)?;
                if !cast_allowed(&expr.ty, &ty) {
                    return Err(CompileError::new(
                        span,
                        format!("cannot cast {} to {}", expr.ty.display(), ty.display()),
                    ));
                }
                ir::Expr {
                    kind: ir::ExprKind::Cast { expr: Box::new(expr) },
                    ty,
                    span,
                }
            }
            ast::ExprKind::Sizeof(ty) => {
                let ty = resolve_type(ty)?;
                if ty == Ty::Void {
                    return Err(CompileError::new(span, "sizeof(void) is not valid"));
                }
                ir::Expr {
                    kind: ir::ExprKind::Sizeof(ty),
                    ty: Ty::I64,
                    span,
                }
            }
            ast::ExprKind::Spawn { name, args } => self.check_spawn(name, args, span)?,
        };
        self.finish(built, expect)
    }

    fn finish(&self, expr: ir::Expr, expect: Option<&Ty>) -> Result<ir::Expr> {
        let Some(want) = expect else {
            return Ok(expr);
        };
        if expr.ty == *want {
            return Ok(expr);
        }
        if can_coerce(&expr.ty, want) {
            let span = expr.span;
            return Ok(ir::Expr {
                kind: ir::ExprKind::Cast { expr: Box::new(expr) },
                ty: want.clone(),
                span,
            });
        }
        Err(CompileError::new(
            expr.span,
            format!("expected {}, found {}", want.display(), expr.ty.display()),
        ))
    }

    fn int_literal(&self, text: &str, span: Span, expect: Option<&Ty>) -> Result<ir::Expr> {
        let value = parse_int_token(text).map_err(|_| {
            CompileError::new(span, format!("invalid integer literal '{text}'"))
        })?;
        if let Some(ty) = expect.filter(|ty| ty.is_float()) {
            let f = int_to_f64(value).map_err(|_| {
                CompileError::new(span, "integer literal is too large to convert to a float")
            })?;
            return Ok(ir::Expr {
                kind: ir::ExprKind::Float(f),
                ty: ty.clone(),
                span,
            });
        }
        let ty = match expect {
            Some(ty) if ty.is_int() => ty.clone(),
            Some(ty) => {
                return Err(CompileError::new(
                    span,
                    format!("expected {}, found an integer", ty.display()),
                ));
            }
            None => Ty::I64,
        };
        if !int_fits(value, &ty) {
            return Err(CompileError::new(
                span,
                format!("integer literal does not fit in {}", ty.display()),
            ));
        }
        Ok(ir::Expr {
            kind: ir::ExprKind::Int(value as i64),
            ty,
            span,
        })
    }

    fn float_literal(&self, text: &str, span: Span, expect: Option<&Ty>) -> Result<ir::Expr> {
        let value: f64 = text.parse().map_err(|_| {
            CompileError::new(span, format!("invalid float literal '{text}'"))
        })?;
        let ty = match expect {
            Some(Ty::F32) => Ty::F32,
            Some(Ty::F64) => Ty::F64,
            Some(ty) => {
                return Err(CompileError::new(
                    span,
                    format!("expected {}, found a float", ty.display()),
                ));
            }
            None => Ty::F64,
        };
        Ok(ir::Expr {
            kind: ir::ExprKind::Float(value),
            ty,
            span,
        })
    }

    fn check_unary(
        &mut self,
        op: UnaryOp,
        expr: &ast::Expr,
        span: Span,
        expect: Option<&Ty>,
    ) -> Result<ir::Expr> {
        match op {
            UnaryOp::Not => {
                let expr = self.check_expr(expr, Some(&Ty::Bool))?;
                Ok(ir::Expr {
                    kind: ir::ExprKind::Unary {
                        op,
                        expr: Box::new(expr),
                    },
                    ty: Ty::Bool,
                    span,
                })
            }
            UnaryOp::Neg => {
                let hint = expect.filter(|ty| ty.is_numeric());
                let expr = self.check_expr(expr, hint)?;
                if expr.ty == Ty::Array {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use an array"));
                    }
                    return Ok(Self::builtin_call("nd_neg", vec![expr], Ty::Array, span));
                }
                if expr.ty == Ty::Tensor {
                    if self.gpu {
                        return Err(CompileError::new(span, "a gpu function cannot use a tensor"));
                    }
                    return Ok(Self::builtin_call("tensor_neg", vec![expr], Ty::Tensor, span));
                }
                if !expr.ty.is_numeric() {
                    return Err(CompileError::new(
                        span,
                        format!("cannot negate a {}", expr.ty.display()),
                    ));
                }
                let ty = expr.ty.clone();
                let kind = match &expr.kind {
                    ir::ExprKind::Int(value) => ir::ExprKind::Int(value.wrapping_neg()),
                    ir::ExprKind::Float(value) => ir::ExprKind::Float(-value),
                    _ => ir::ExprKind::Unary {
                        op,
                        expr: Box::new(expr),
                    },
                };
                Ok(ir::Expr { kind, ty, span })
            }
            UnaryOp::Deref => {
                let expr = self.check_expr(expr, None)?;
                let ty = match &expr.ty {
                    Ty::Ptr(inner) if **inner != Ty::Void => (**inner).clone(),
                    _ => {
                        return Err(CompileError::new(
                            span,
                            format!("cannot dereference a {}", expr.ty.display()),
                        ));
                    }
                };
                Ok(ir::Expr {
                    kind: ir::ExprKind::Unary {
                        op,
                        expr: Box::new(expr),
                    },
                    ty,
                    span,
                })
            }
            UnaryOp::Addr => {
                let lvalue = self.as_lvalue(expr)?;
                let ty = Ty::Ptr(Box::new(lvalue.ty().clone()));
                Ok(ir::Expr {
                    kind: ir::ExprKind::Addr(Box::new(lvalue)),
                    ty,
                    span,
                })
            }
        }
    }

    fn check_binary(
        &mut self,
        op: BinOp,
        left: &ast::Expr,
        right: &ast::Expr,
        span: Span,
        expect: Option<&Ty>,
    ) -> Result<ir::Expr> {
        if matches!(op, BinOp::And | BinOp::Or) {
            let left = self.check_expr(left, Some(&Ty::Bool))?;
            let right = self.check_expr(right, Some(&Ty::Bool))?;
            return Ok(ir::Expr {
                kind: ir::ExprKind::Binary {
                    op,
                    left: Box::new(left),
                    right: Box::new(right),
                },
                ty: Ty::Bool,
                span,
            });
        }
        let arith_expect = if matches!(
            op,
            BinOp::Add | BinOp::Sub | BinOp::Mul | BinOp::Div | BinOp::Mod
        ) {
            expect.filter(|ty| ty.is_numeric())
        } else {
            None
        };
        let (left, right) = self.check_pair(left, right, arith_expect)?;
        if op == BinOp::Add && left.ty == str_ty() && right.ty == str_ty() {
            if self.gpu {
                return Err(CompileError::new(span, "a gpu function cannot concatenate text"));
            }
            return Ok(ir::Expr {
                kind: ir::ExprKind::Call {
                    name: "text_concat".into(),
                    args: vec![left, right],
                    kind: CallKind::Builtin,
                },
                ty: str_ty(),
                span,
            });
        }
        if matches!(op, BinOp::Add | BinOp::Sub | BinOp::Mul | BinOp::Div)
            && (left.ty == Ty::Array || right.ty == Ty::Array)
        {
            if self.gpu {
                return Err(CompileError::new(span, "a gpu function cannot use an array"));
            }
            let to_f64 = |e: ir::Expr| {
                if e.ty == Ty::F64 {
                    e
                } else {
                    ir::Expr { kind: ir::ExprKind::Cast { expr: Box::new(e) }, ty: Ty::F64, span }
                }
            };
            if left.ty == Ty::Array && right.ty == Ty::Array {
                let bname = match op {
                    BinOp::Add => "nd_add",
                    BinOp::Sub => "nd_sub",
                    BinOp::Mul => "nd_mul",
                    BinOp::Div => "nd_div",
                    _ => unreachable!(),
                };
                return Ok(Self::builtin_call(bname, vec![left, right], Ty::Array, span));
            } else if left.ty == Ty::Array && right.ty.is_numeric() {
                let bname = match op {
                    BinOp::Add => "nd_add_s",
                    BinOp::Sub => "nd_sub_s",
                    BinOp::Mul => "nd_mul_s",
                    BinOp::Div => "nd_div_s",
                    _ => unreachable!(),
                };
                return Ok(Self::builtin_call(bname, vec![left, to_f64(right)], Ty::Array, span));
            } else if left.ty.is_numeric() && right.ty == Ty::Array {
                return match op {
                    BinOp::Add => Ok(Self::builtin_call("nd_add_s", vec![right, to_f64(left)], Ty::Array, span)),
                    BinOp::Mul => Ok(Self::builtin_call("nd_mul_s", vec![right, to_f64(left)], Ty::Array, span)),
                    BinOp::Sub => Ok(Self::builtin_call("nd_rsub_s", vec![to_f64(left), right], Ty::Array, span)),
                    BinOp::Div => Ok(Self::builtin_call("nd_rdiv_s", vec![to_f64(left), right], Ty::Array, span)),
                    _ => unreachable!(),
                };
            }
        }
        if matches!(op, BinOp::Add | BinOp::Sub | BinOp::Mul | BinOp::Div)
            && (left.ty == Ty::Tensor || right.ty == Ty::Tensor)
        {
            if self.gpu {
                return Err(CompileError::new(span, "a gpu function cannot use a tensor"));
            }
            let to_f64 = |e: ir::Expr| {
                if e.ty == Ty::F64 {
                    e
                } else {
                    ir::Expr { kind: ir::ExprKind::Cast { expr: Box::new(e) }, ty: Ty::F64, span }
                }
            };
            if left.ty == Ty::Tensor && right.ty == Ty::Tensor {
                let bname = match op {
                    BinOp::Add => "tensor_add",
                    BinOp::Sub => "tensor_sub",
                    BinOp::Mul => "tensor_mul",
                    BinOp::Div => "tensor_div",
                    _ => unreachable!(),
                };
                return Ok(Self::builtin_call(bname, vec![left, right], Ty::Tensor, span));
            } else if left.ty == Ty::Tensor && right.ty.is_numeric() {
                let bname = match op {
                    BinOp::Add => "tensor_add_s",
                    BinOp::Sub => "tensor_sub_s",
                    BinOp::Mul => "tensor_mul_s",
                    BinOp::Div => "tensor_div_s",
                    _ => unreachable!(),
                };
                return Ok(Self::builtin_call(bname, vec![left, to_f64(right)], Ty::Tensor, span));
            } else if left.ty.is_numeric() && right.ty == Ty::Tensor {
                return match op {
                    BinOp::Add => Ok(Self::builtin_call("tensor_add_s", vec![right, to_f64(left)], Ty::Tensor, span)),
                    BinOp::Mul => Ok(Self::builtin_call("tensor_mul_s", vec![right, to_f64(left)], Ty::Tensor, span)),
                    BinOp::Sub => Ok(Self::builtin_call("tensor_rsub_s", vec![to_f64(left), right], Ty::Tensor, span)),
                    BinOp::Div => Ok(Self::builtin_call("tensor_rdiv_s", vec![to_f64(left), right], Ty::Tensor, span)),
                    _ => unreachable!(),
                };
            }
        }
        let ty = match op {
            BinOp::Add | BinOp::Sub => self.arith_or_ptr(op, &left, &right, span)?,
            BinOp::Mul | BinOp::Div => {
                self.same_numeric(&left, &right, span)?;
                left.ty.clone()
            }
            BinOp::Mod => {
                if !(left.ty.is_int() && left.ty == right.ty) {
                    return Err(CompileError::new(span, "% requires two integers of the same type"));
                }
                left.ty.clone()
            }
            BinOp::Lt | BinOp::Gt | BinOp::Le | BinOp::Ge => {
                self.same_numeric(&left, &right, span)?;
                Ty::Bool
            }
            BinOp::Eq | BinOp::Ne => {
                if left.ty.is_handle() || right.ty.is_handle() {
                    let other_ok = if left.ty.is_handle() {
                        right.ty == left.ty || right.ty.is_ptr()
                    } else {
                        left.ty.is_ptr()
                    };
                    if !other_ok {
                        return Err(CompileError::new(
                            span,
                            format!(
                                "cannot compare {} and {}",
                                left.ty.display(),
                                right.ty.display()
                            ),
                        ));
                    }
                } else if left.ty.is_numeric() || left.ty == Ty::Bool {
                    if left.ty != right.ty {
                        return Err(CompileError::new(
                            span,
                            format!(
                                "cannot compare {} and {}",
                                left.ty.display(),
                                right.ty.display()
                            ),
                        ));
                    }
                } else if left.ty.is_ptr() || right.ty.is_ptr() {
                    return self.pointer_eq(op, left, right, span);
                } else {
                    return Err(CompileError::new(
                        span,
                        format!("cannot compare {}", left.ty.display()),
                    ));
                }
                Ty::Bool
            }
            BinOp::And | BinOp::Or => unreachable!("handled above"),
        };
        Ok(ir::Expr {
            kind: ir::ExprKind::Binary {
                op,
                left: Box::new(left),
                right: Box::new(right),
            },
            ty,
            span,
        })
    }

    fn pointer_eq(
        &self,
        op: BinOp,
        left: ir::Expr,
        right: ir::Expr,
        span: Span,
    ) -> Result<ir::Expr> {
        let (left, right) = if left.ty.is_ptr() && right.ty.is_ptr() {
            if left.ty == right.ty {
                (left, right)
            } else if can_coerce(&left.ty, &right.ty) {
                (self.finish(left, Some(&right.ty.clone()))?, right)
            } else if can_coerce(&right.ty, &left.ty) {
                (left.clone(), self.finish(right, Some(&left.ty))?)
            } else {
                return Err(CompileError::new(
                    span,
                    format!(
                        "cannot compare {} and {}",
                        left.ty.display(),
                        right.ty.display()
                    ),
                ));
            }
        } else {
            return Err(CompileError::new(span, "pointer comparison needs two pointers"));
        };
        Ok(ir::Expr {
            kind: ir::ExprKind::Binary {
                op,
                left: Box::new(left),
                right: Box::new(right),
            },
            ty: Ty::Bool,
            span,
        })
    }

    fn arith_or_ptr(&self, op: BinOp, left: &ir::Expr, right: &ir::Expr, span: Span) -> Result<Ty> {
        if left.ty.is_ptr() && right.ty.is_int() {
            return Ok(left.ty.clone());
        }
        if op == BinOp::Add && right.ty.is_ptr() && left.ty.is_int() {
            return Ok(right.ty.clone());
        }
        if op == BinOp::Sub && left.ty.is_ptr() && left.ty == right.ty {
            return Ok(Ty::I64);
        }
        if left.ty.is_numeric() && left.ty == right.ty {
            return Ok(left.ty.clone());
        }
        Err(CompileError::new(
            span,
            format!(
                "cannot {} {} and {}",
                if op == BinOp::Add { "add" } else { "subtract" },
                left.ty.display(),
                right.ty.display()
            ),
        ))
    }

    fn same_numeric(&self, left: &ir::Expr, right: &ir::Expr, span: Span) -> Result<()> {
        if left.ty.is_numeric() && left.ty == right.ty {
            Ok(())
        } else {
            Err(CompileError::new(
                span,
                format!(
                    "expected two numbers of the same type, found {} and {}",
                    left.ty.display(),
                    right.ty.display()
                ),
            ))
        }
    }

    fn check_pair(
        &mut self,
        left: &ast::Expr,
        right: &ast::Expr,
        expect: Option<&Ty>,
    ) -> Result<(ir::Expr, ir::Expr)> {
        match (is_num_lit(left), is_num_lit(right)) {
            (true, false) => {
                let right = self.check_expr(right, None)?;
                let hint = pair_hint(&right.ty);
                let left = self.check_expr(left, hint.as_ref())?;
                Ok((left, right))
            }
            (false, true) => {
                let left = self.check_expr(left, None)?;
                let hint = pair_hint(&left.ty);
                let right = self.check_expr(right, hint.as_ref())?;
                Ok((left, right))
            }
            (true, true) => {
                let ty = match expect {
                    Some(ty) if ty.is_numeric() => ty.clone(),
                    _ if is_float_lit(left) || is_float_lit(right) => Ty::F64,
                    _ => Ty::I64,
                };
                let left = self.check_expr(left, Some(&ty))?;
                let right = self.check_expr(right, Some(&ty))?;
                Ok((left, right))
            }
            (false, false) => {
                let left = self.check_expr(left, None)?;
                let right = self.check_expr(right, None)?;
                Ok((left, right))
            }
        }
    }

    fn check_match(
        &mut self,
        expr: &ast::Expr,
        arms: &[ast::MatchArm],
        default: &[ast::Stmt],
        span: Span,
    ) -> Result<ir::StmtKind> {
        let expr = self.check_expr(expr, None)?;
        let Ty::Enum(enum_name) = expr.ty.clone() else {
            return Err(CompileError::new(span, "match needs an enum value"));
        };
        let variants = ENUMS.with(|slots| {
            slots
                .borrow()
                .iter()
                .find(|def| def.name == enum_name)
                .map(|def| def.variants.clone())
                .unwrap_or_default()
        });
        let mut seen = HashSet::new();
        let mut out = Vec::new();
        for arm in arms {
            let Some(index) = variants.iter().position(|(name, _)| name == &arm.variant) else {
                return Err(CompileError::new(
                    arm.span,
                    format!("'{}' is not a case of {enum_name}", arm.variant),
                ));
            };
            if !seen.insert(arm.variant.clone()) {
                return Err(CompileError::new(arm.span, format!("'{}' is already matched", arm.variant)));
            }
            let fields = &variants[index].1;
            if fields.len() != arm.bindings.len() {
                return Err(CompileError::new(
                    arm.span,
                    format!("'{}' has {} fields", arm.variant, fields.len()),
                ));
            }
            self.push();
            let mut bindings = Vec::new();
            for (name, (_, ty)) in arm.bindings.iter().zip(fields) {
                self.define(name, ty.clone(), arm.span)?;
                bindings.push((name.clone(), ty.clone()));
            }
            let body = self.check_block(&arm.body)?;
            self.pop();
            out.push(ir::MatchArm {
                tag: index as i64,
                bindings,
                body,
            });
        }
        self.push();
        let default = self.check_block(default)?;
        self.pop();
        if default.is_empty() {
            for (name, _) in &variants {
                if !seen.contains(name) {
                    return Err(CompileError::new(span, format!("match needs a case for {name}")));
                }
            }
        }
        Ok(ir::StmtKind::Match {
            expr,
            arms: out,
            default,
        })
    }

    fn unit_case(&self, name: &str, span: Span) -> Result<Option<ir::Expr>> {
        let Some((enum_name, tag, fields)) = variant_owner(name) else {
            return Ok(None);
        };
        if !fields.is_empty() {
            return Err(CompileError::new(
                span,
                format!("'{name}' needs {} fields", fields.len()),
            ));
        }
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Make { tag, args: Vec::new() },
            ty: Ty::Enum(enum_name),
            span,
        }))
    }

    fn case_call(&mut self, name: &str, args: &[ast::Expr], span: Span) -> Result<Option<ir::Expr>> {
        let Some((enum_name, tag, fields)) = variant_owner(name) else {
            return Ok(None);
        };
        if args.len() != fields.len() {
            return Err(CompileError::new(
                span,
                format!("'{name}' needs {} fields", fields.len()),
            ));
        }
        let mut checked = Vec::new();
        for (arg, (_, ty)) in args.iter().zip(&fields) {
            checked.push(self.check_expr(arg, Some(ty))?);
        }
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Make { tag, args: checked },
            ty: Ty::Enum(enum_name),
            span,
        }))
    }

    fn reflect_call(&mut self, name: &str, args: &[ast::Expr], span: Span) -> Result<Option<ir::Expr>> {
        match name {
            "type_name" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "type_name expects one value"));
                }
                let base = self.check_expr(&args[0], None)?;
                let shown = base.ty.display();
                Ok(Some(ir::Expr {
                    kind: ir::ExprKind::TypeName {
                        base: Box::new(base),
                        name: shown,
                    },
                    ty: str_ty(),
                    span,
                }))
            }
            "variant" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "variant expects one enum"));
                }
                let base = self.check_expr(&args[0], None)?;
                let Ty::Enum(enum_name) = &base.ty else {
                    return Err(CompileError::new(span, "variant expects an enum"));
                };
                let names = ENUMS.with(|slots| {
                    slots
                        .borrow()
                        .iter()
                        .find(|def| def.name == *enum_name)
                        .map(|def| def.variants.iter().map(|(name, _)| name.clone()).collect())
                        .unwrap_or_default()
                });
                Ok(Some(ir::Expr {
                    kind: ir::ExprKind::VariantName {
                        base: Box::new(base),
                        names,
                    },
                    ty: str_ty(),
                    span,
                }))
            }
            "is_case" => {
                if args.len() != 2 {
                    return Err(CompileError::new(span, "is_case expects an enum and a name"));
                }
                let base = self.check_expr(&args[0], None)?;
                let Ty::Enum(enum_name) = &base.ty else {
                    return Err(CompileError::new(span, "is_case expects an enum"));
                };
                let name_expr = self.check_expr(&args[1], Some(&str_ty()))?;
                let tag = if let ir::ExprKind::Str(text) = &name_expr.kind {
                    let variants = ENUMS.with(|slots| {
                        slots
                            .borrow()
                            .iter()
                            .find(|def| def.name == *enum_name)
                            .map(|def| def.variants.clone())
                            .unwrap_or_default()
                    });
                    let Some(index) = variants.iter().position(|(variant, _)| variant == text) else {
                        return Err(CompileError::new(span, format!("'{text}' is not a case of {enum_name}")));
                    };
                    Some(index as i64)
                } else {
                    None
                };
                Ok(Some(ir::Expr {
                    kind: ir::ExprKind::IsCase {
                        base: Box::new(base),
                        name: Box::new(name_expr),
                        tag,
                    },
                    ty: Ty::Bool,
                    span,
                }))
            }
            "fields" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "fields expects one value"));
                }
                let base = self.check_expr(&args[0], None)?;
                let groups = match &base.ty {
                    Ty::Struct(struct_name) => {
                        let fields = STRUCTS.with(|slots| {
                            slots
                                .borrow()
                                .iter()
                                .find(|(name, _)| name == struct_name)
                                .map(|(_, fields)| fields.clone())
                                .unwrap_or_default()
                        });
                        if fields.len() > 8 {
                            return Err(CompileError::new(span, "fields keeps up to 8 names"));
                        }
                        vec![ir::FieldGroup { tag: -1, fields }]
                    }
                    Ty::Enum(enum_name) => {
                        let variants = ENUMS.with(|slots| {
                            slots
                                .borrow()
                                .iter()
                                .find(|def| def.name == *enum_name)
                                .map(|def| def.variants.clone())
                                .unwrap_or_default()
                        });
                        let mut groups = Vec::new();
                        for (index, (_, fields)) in variants.into_iter().enumerate() {
                            if fields.len() > 8 {
                                return Err(CompileError::new(span, "fields keeps up to 8 names"));
                            }
                            groups.push(ir::FieldGroup {
                                tag: index as i64,
                                fields,
                            });
                        }
                        groups
                    }
                    _ => return Err(CompileError::new(span, "fields expects a struct or an enum")),
                };
                Ok(Some(ir::Expr {
                    kind: ir::ExprKind::Fields {
                        base: Box::new(base),
                        groups,
                    },
                    ty: Ty::Table,
                    span,
                }))
            }
            _ => Ok(None),
        }
    }

    fn check_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
        expect: Option<&Ty>,
    ) -> Result<ir::Expr> {
        if let Some(expr) = self.case_call(name, args, span)? {
            return Ok(expr);
        }
        if let Some(expr) = self.reflect_call(name, args, span)? {
            return Ok(expr);
        }
        if let Some(expr) = self.struct_read(name, args, span)? {
            return Ok(expr);
        }
        if crate::math::lookup(name).is_some() {
            return self.check_math(name, args, span, expect);
        }
        if is_builtin(name) {
            return self.check_builtin(name, args, span);
        }
        let (params, ret, gpu, is_extern) = {
            let sig = self.sigs.get(name).ok_or_else(|| {
                CompileError::new(span, format!("'{name}' is not defined"))
            })?;
            (sig.params.clone(), sig.ret.clone(), sig.gpu, sig.is_extern)
        };
        if self.gpu && !gpu {
            return Err(CompileError::new(
                span,
                format!("a gpu function cannot call '{name}'"),
            ));
        }
        if is_extern && self.gpu {
            return Err(CompileError::new(
                span,
                "a gpu function cannot call an extern function",
            ));
        }
        let checked = self.check_args(&params, args, span)?;
        let kind = if gpu && self.gpu {
            CallKind::GpuDevice
        } else if gpu {
            CallKind::GpuLaunch
        } else if is_extern {
            CallKind::Extern
        } else {
            CallKind::User
        };
        Ok(ir::Expr {
            kind: ir::ExprKind::Call {
                name: name.to_string(),
                args: checked,
                kind,
            },
            ty: ret,
            span,
        })
    }

    fn check_args(
        &mut self,
        params: &[(String, Ty)],
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Vec<ir::Expr>> {
        if params.len() != args.len() {
            return Err(CompileError::new(
                span,
                format!("expected {} arguments, found {}", params.len(), args.len()),
            ));
        }
        let mut out = Vec::new();
        for ((_, ty), arg) in params.iter().zip(args) {
            out.push(self.check_expr(arg, Some(ty))?);
        }
        Ok(out)
    }

    fn arg_str(&mut self, expr: &ast::Expr) -> Result<ir::Expr> {
        self.check_expr(expr, Some(&str_ty()))
    }

    fn arg_i64(&mut self, expr: &ast::Expr) -> Result<ir::Expr> {
        self.check_expr(expr, Some(&Ty::I64))
    }

    fn arg_col(&mut self, expr: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let arg = self.check_expr(expr, None)?;
        if arg.ty == str_ty() {
            return Ok(arg);
        }
        if arg.ty.is_int() {
            return self.finish(arg, Some(&Ty::I64));
        }
        Err(CompileError::new(
            span,
            format!("{name} expects a column number or a column name"),
        ))
    }

    fn arg_f64(&mut self, expr: &ast::Expr) -> Result<ir::Expr> {
        self.check_expr(expr, Some(&Ty::F64))
    }

    fn arg_table(&mut self, expr: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let arg = self.check_expr(expr, None)?;
        if arg.ty != Ty::Table {
            return Err(CompileError::new(span, format!("{name} expects a table")));
        }
        Ok(arg)
    }

    fn arg_text_val(&mut self, expr: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let arg = self.check_expr(expr, None)?;
        if arg.ty != str_ty() {
            return Err(CompileError::new(span, format!("{name} expects text")));
        }
        Ok(arg)
    }

    fn one_name(&self, args: &[ast::Expr], n: usize, span: Span, name: &str) -> Result<()> {
        if args.len() != n {
            return Err(CompileError::new(
                span,
                format!("{name} expects {n} arguments"),
            ));
        }
        Ok(())
    }

    fn check_preset(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<ir::Expr>> {
        if is_open_kind(name) {
            return self.open_kind_call(name, args, span);
        }
        if is_run_kind(name) {
            return self.run_kind_call(name, args, span);
        }
        if is_query_kind(name) {
            return self.query_kind_call(name, args, span);
        }
        if is_cloud_kind(name) {
            return self.cloud_kind_call(name, args, span);
        }
        let built = self.preset_call(name, args, span)?;
        let Some((checked, ty)) = built else {
            return Ok(None);
        };
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Call {
                name: name.to_string(),
                args: checked,
                kind: CallKind::Builtin,
            },
            ty,
            span,
        }))
    }

    fn open_kind_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<ir::Expr>> {
        if args.len() != 1 && args.len() != 2 {
            return Err(CompileError::new(span, format!("{name} expects a path")));
        }
        let path = self.arg_str(&args[0])?;
        let extra = if args.len() == 2 {
            self.arg_str(&args[1])?
        } else {
            ir::Expr {
                kind: ir::ExprKind::Null,
                ty: str_ty(),
                span,
            }
        };
        let named = name.strip_prefix("open_").unwrap();
        let written = match &args[0].kind {
            ast::ExprKind::Str(text) => Some(text.clone()),
            ast::ExprKind::Var(var) => self.known_text(var),
            _ => None,
        };
        let (kind, as_text) = if named == "file" {
            if let Some(text) = written {
                (canon_open_kind(path_extension(bare_path(&text))), false)
            } else {
                (String::new(), true)
            }
        } else {
            (canon_open_kind(named), false)
        };
        let ty = if !as_text && open_is_table(&kind) {
            Ty::Table
        } else {
            str_ty()
        };
        let kind_expr = ir::Expr {
            kind: ir::ExprKind::Str(kind),
            ty: str_ty(),
            span,
        };
        let flag = ir::Expr {
            kind: ir::ExprKind::Int(if as_text { 1 } else { 0 }),
            ty: Ty::I64,
            span,
        };
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Call {
                name: "open_type".into(),
                args: vec![kind_expr, path, extra, flag],
                kind: CallKind::Builtin,
            },
            ty,
            span,
        }))
    }

    fn run_kind_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<ir::Expr>> {
        if args.len() != 1 && args.len() != 2 {
            return Err(CompileError::new(span, format!("{name} expects a path")));
        }
        let path = self.arg_str(&args[0])?;
        let extra = if args.len() == 2 {
            self.arg_str(&args[1])?
        } else {
            ir::Expr {
                kind: ir::ExprKind::Null,
                ty: str_ty(),
                span,
            }
        };
        let named = name.strip_prefix("run_").unwrap();
        let kind = if named == "file" {
            if let ast::ExprKind::Str(text) = &args[0].kind {
                canon_open_kind(path_extension(text))
            } else {
                String::new()
            }
        } else {
            canon_open_kind(named)
        };
        let kind_expr = ir::Expr {
            kind: ir::ExprKind::Str(kind),
            ty: str_ty(),
            span,
        };
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Call {
                name: "run_type".into(),
                args: vec![kind_expr, path, extra],
                kind: CallKind::Builtin,
            },
            ty: str_ty(),
            span,
        }))
    }

    fn query_kind_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<ir::Expr>> {
        if args.len() != 2 {
            return Err(CompileError::new(
                span,
                format!("{name} expects a database and a statement"),
            ));
        }
        let target = self.arg_str(&args[0])?;
        let sql = self.arg_str(&args[1])?;
        let kind = canon_open_kind(name.strip_prefix("query_").unwrap());
        let kind_expr = ir::Expr {
            kind: ir::ExprKind::Str(kind),
            ty: str_ty(),
            span,
        };
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Call {
                name: "query_type".into(),
                args: vec![kind_expr, target, sql],
                kind: CallKind::Builtin,
            },
            ty: Ty::Table,
            span,
        }))
    }

    fn cloud_kind_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<ir::Expr>> {
        if args.len() < 2 || args.len() > 4 {
            return Err(CompileError::new(
                span,
                format!("{name} expects an action and a target"),
            ));
        }
        let service = match name {
            "cloud_s3" => "s3",
            "cloud_gcs" => "gcs",
            "cloud_azure" => "azure",
            _ => {
                return Err(CompileError::new(span, format!("'{name}' is not defined")));
            }
        };
        let mut checked = vec![ir::Expr {
            kind: ir::ExprKind::Str(service.into()),
            ty: str_ty(),
            span,
        }];
        for arg in args {
            checked.push(self.arg_str(arg)?);
        }
        while checked.len() < 5 {
            checked.push(ir::Expr {
                kind: ir::ExprKind::Null,
                ty: str_ty(),
                span,
            });
        }
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Call {
                name: "cloud".into(),
                args: checked,
                kind: CallKind::Builtin,
            },
            ty: str_ty(),
            span,
        }))
    }

    fn preset_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<(Vec<ir::Expr>, Ty)>> {
        let text = str_ty();
        let table_one = matches!(
            name,
            "csv_text"
                | "tsv_text"
                | "json_text"
                | "ini_text"
                | "csv_add_row"
                | "csv_add_col"
                | "csv_clear"
        );
        if table_one {
            self.one_name(args, 1, span, name)?;
            let arg = self.arg_table(&args[0], span, name)?;
            let ty = match name {
                "csv_add_row" | "csv_add_col" | "csv_clear" => Ty::Void,
                _ => text.clone(),
            };
            return Ok(Some((vec![arg], ty)));
        }
        match name {
            "value_free" => {
                self.one_name(args, 1, span, "free")?;
                let arg = self.check_expr(&args[0], None)?;
                if arg.ty != Ty::Table && !arg.ty.is_ptr() {
                    return Err(CompileError::new(span, "free expects a table or text"));
                }
                Ok(Some((vec![arg], Ty::Void)))
            }
            "value_count" => {
                if args.len() == 1 {
                    let arg = self.arg_table(&args[0], span, "count")?;
                    Ok(Some((vec![arg], Ty::I64)))
                } else if args.len() == 2 {
                    let first = self.check_expr(&args[0], None)?;
                    if first.ty == Ty::Table {
                        let col = self.arg_col(&args[1], span, "count")?;
                        Ok(Some((vec![first, col], Ty::I64)))
                    } else if first.ty == text {
                        let needle = self.arg_str(&args[1])?;
                        Ok(Some((vec![first, needle], Ty::I64)))
                    } else {
                        Err(CompileError::new(span, "count expects text and a needle, or a table"))
                    }
                } else {
                    Err(CompileError::new(span, "count expects text and a needle, or a table"))
                }
            }
            "text_len" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_text_val(&args[0], span, name)?], Ty::I64)))
            }
            "text_lower" | "text_upper" | "text_trim" | "html_text" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_text_val(&args[0], span, name)?], text)))
            }
            "text_lines" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_text_val(&args[0], span, name)?], Ty::Table)))
            }
            "table_parse" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, "table.parse expects text"));
                }
                let mut checked = vec![self.arg_str(&args[0])?];
                if args.len() == 2 {
                    checked.push(self.arg_str(&args[1])?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "text_find" | "text_count" | "text_contains" | "text_starts" | "text_ends" | "text_split" => {
                self.one_name(args, 2, span, name)?;
                let left = self.arg_text_val(&args[0], span, name)?;
                let right = self.arg_str(&args[1])?;
                let ty = if name == "text_split" {
                    Ty::Table
                } else if name == "text_find" || name == "text_count" {
                    Ty::I64
                } else {
                    Ty::Bool
                };
                Ok(Some((vec![left, right], ty)))
            }
            "text_slice" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_text_val(&args[0], span, name)?,
                        self.arg_i64(&args[1])?,
                        self.arg_i64(&args[2])?,
                    ],
                    text,
                )))
            }
            "text_replace" | "text_replace_all" | "replace_file" | "add_zip" => {
                self.one_name(args, 3, span, name)?;
                let ty = if name == "replace_file" || name == "add_zip" {
                    Ty::I64
                } else {
                    text
                };
                Ok(Some((
                    vec![
                        self.arg_str(&args[0])?,
                        self.arg_str(&args[1])?,
                        self.arg_str(&args[2])?,
                    ],
                    ty,
                )))
            }
            "text_join" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_str(&args[1])?],
                    text,
                )))
            }
            "bytes_find" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?],
                    Ty::I64,
                )))
            }
            "bytes_slice" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_str(&args[0])?,
                        self.arg_i64(&args[1])?,
                        self.arg_i64(&args[2])?,
                    ],
                    text,
                )))
            }
            "bytes_replace" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_str(&args[0])?,
                        self.arg_str(&args[1])?,
                        self.arg_str(&args[2])?,
                    ],
                    text,
                )))
            }
            "csv_sort" | "csv_sort_num" => {
                if args.len() != 2 && args.len() != 3 {
                    return Err(CompileError::new(span, format!("{name} expects one column, or two columns")));
                }
                let mut checked = vec![
                    self.arg_table(&args[0], span, name)?,
                    self.arg_col(&args[1], span, name)?,
                ];
                if args.len() == 3 {
                    checked.push(self.arg_col(&args[2], span, name)?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "csv_unique" | "csv_drop_row" | "csv_drop_col" | "csv_header" => {
                self.one_name(args, 2, span, name)?;
                let sheet = self.arg_table(&args[0], span, name)?;
                let second = if name == "csv_header" {
                    self.arg_str(&args[1])?
                } else if name == "csv_drop_row" {
                    self.arg_i64(&args[1])?
                } else {
                    self.arg_col(&args[1], span, name)?
                };
                let ty = if name == "csv_drop_row" || name == "csv_drop_col" {
                    Ty::Void
                } else if name == "csv_header" {
                    Ty::I64
                } else {
                    Ty::Table
                };
                Ok(Some((vec![sheet, second], ty)))
            }
            "csv_set" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_i64(&args[1])?,
                        self.arg_i64(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_set_num" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_i64(&args[1])?,
                        self.arg_i64(&args[2])?,
                        self.arg_f64(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_select_eq" | "csv_select_ne" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_select_num" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                        self.arg_f64(&args[3])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_scale_col" | "csv_add_col_num" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_f64(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_group_sum" | "csv_group_mean" | "csv_group_min" | "csv_group_max" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_append" | "csv_hstack" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_table(&args[1], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "open_bytes" | "open_docx" | "open_pdf" | "list_zip" | "list_folder" | "list_files"
            | "list_dirs" => {
                self.one_name(args, 1, span, name)?;
                let ty = if name == "open_bytes" || name == "open_docx" || name == "open_pdf" {
                    text
                } else {
                    Ty::Table
                };
                Ok(Some((vec![self.arg_str(&args[0])?], ty)))
            }
            "open_tsv" | "open_ini" | "open_json" | "open_xlsx" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, format!("{name} expects a path")));
                }
                let mut checked = vec![self.arg_str(&args[0])?];
                if args.len() == 2 {
                    checked.push(self.arg_str(&args[1])?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "write_csv" | "write_tsv" | "write_ini" | "write_json" => {
                if args.len() == 1 {
                    Ok(Some((vec![self.arg_table(&args[0], span, name)?], text)))
                } else if args.len() == 2 || args.len() == 3 {
                    let mut checked = vec![self.arg_str(&args[0])?, self.arg_table(&args[1], span, name)?];
                    if args.len() == 3 {
                        checked.push(self.arg_str(&args[2])?);
                    }
                    Ok(Some((checked, Ty::I64)))
                } else {
                    Err(CompileError::new(
                        span,
                        format!("{name} expects a table, or a path and a table"),
                    ))
                }
            }
            "write_xlsx" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_str(&args[0])?, self.arg_table(&args[1], span, name)?],
                    Ty::I64,
                )))
            }
            "write_docx" | "write_pdf" | "append_text" | "open_zip_text" | "extract_zip" | "find_files"
            | "rename" | "copy_file" | "copy_tree" | "path_join" | "set_env" => {
                self.one_name(args, 2, span, name)?;
                let ty = if matches!(
                    name,
                    "write_docx" | "write_pdf" | "append_text" | "extract_zip" | "rename" | "copy_file" | "copy_tree" | "set_env"
                ) {
                    Ty::I64
                } else if name == "open_zip_text" || name == "path_join" {
                    text
                } else {
                    Ty::Table
                };
                Ok(Some((
                    vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?],
                    ty,
                )))
            }
            "write_bytes" | "append_bytes" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_str(&args[0])?,
                        self.arg_str(&args[1])?,
                        self.arg_i64(&args[2])?,
                    ],
                    Ty::I64,
                )))
            }
            "file_exists" | "is_file" | "is_dir" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], Ty::Bool)))
            }
            "file_size" | "file_modified" | "folder_size" | "make_folder" | "remove_file"
            | "remove_folder" | "remove_tree" | "touch" | "set_folder" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], Ty::I64)))
            }
            "path_name" | "path_parent" | "path_ext" | "env" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], text)))
            }
            "current_folder" | "hostname" | "user_name" | "os_name" => {
                self.one_name(args, 0, span, name)?;
                Ok(Some((Vec::new(), text)))
            }
            "cpu_count" => {
                self.one_name(args, 0, span, name)?;
                Ok(Some((Vec::new(), Ty::I64)))
            }
            "list_env" => {
                self.one_name(args, 0, span, name)?;
                Ok(Some((Vec::new(), Ty::Table)))
            }
            "http_get" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], text)))
            }
            "http_post" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], text)))
            }
            "http_call" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_str(&args[0])?,
                        self.arg_str(&args[1])?,
                        self.arg_str(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    text,
                )))
            }
            "csv_min" | "csv_max" | "csv_mean" | "csv_median" | "csv_stdev" | "csv_var" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, format!("{name} expects a table")));
                }
                let mut checked = vec![self.arg_table(&args[0], span, name)?];
                if args.len() == 2 {
                    checked.push(self.arg_col(&args[1], span, name)?);
                }
                Ok(Some((checked, Ty::F64)))
            }
            "csv_column" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_str(&args[1])?],
                    Ty::Table,
                )))
            }
            "csv_pick" => {
                if args.len() < 2 || args.len() > 17 {
                    return Err(CompileError::new(span, "pick expects column names"));
                }
                let mut checked = vec![self.arg_table(&args[0], span, name)?];
                for arg in args.iter().skip(1) {
                    checked.push(self.arg_str(arg)?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "csv_quantile" => {
                if args.len() == 2 {
                    Ok(Some((
                        vec![self.arg_table(&args[0], span, name)?, self.arg_f64(&args[1])?],
                        Ty::F64,
                    )))
                } else if args.len() == 3 {
                    Ok(Some((
                        vec![
                            self.arg_table(&args[0], span, name)?,
                            self.arg_col(&args[1], span, name)?,
                            self.arg_f64(&args[2])?,
                        ],
                        Ty::F64,
                    )))
                } else {
                    Err(CompileError::new(span, "quantile expects a probability, or a column and a probability"))
                }
            }
            "csv_corr" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::F64,
                )))
            }
            "csv_counts" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    Ty::Table,
                )))
            }
            "csv_describe" | "csv_drop_na" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, format!("{name} expects a table")));
                }
                let mut checked = vec![self.arg_table(&args[0], span, name)?];
                if args.len() == 2 {
                    checked.push(self.arg_col(&args[1], span, name)?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "csv_fill" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_rename" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_str(&args[1])?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_head" | "csv_tail" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_i64(&args[1])?],
                    Ty::Table,
                )))
            }
            "csv_top" | "csv_bottom" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_between" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_f64(&args[2])?,
                        self.arg_f64(&args[3])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_join" | "csv_left_join" | "csv_right_join" | "csv_outer_join" | "csv_anti_join" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_table(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_calc" => {
                self.one_name(args, 5, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                        self.arg_col(&args[3], span, name)?,
                        self.arg_str(&args[4])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_cumsum" | "csv_rank" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_clip" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_f64(&args[2])?,
                        self.arg_f64(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_round_col" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_pivot" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                        self.arg_col(&args[3], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_melt" | "csv_dummies" | "csv_outliers" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    Ty::Table,
                )))
            }
            "csv_transpose" | "csv_names" | "csv_corr_matrix" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_table(&args[0], span, name)?], Ty::Table)))
            }
            "csv_bin" | "csv_qcut" | "csv_ntile" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_replace" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_lower_col" | "csv_upper_col" | "csv_trim_col" | "csv_fill_down" | "csv_fill_up"
            | "csv_log_col" | "csv_log10_col" | "csv_exp_col" | "csv_sqrt_col" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    Ty::Void,
                )))
            }
            "csv_select_has" | "csv_select_starts" | "csv_select_ends" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_select_in" => {
                if args.len() < 3 || args.len() > 18 {
                    return Err(CompileError::new(span, "select_in expects a column and values"));
                }
                let mut checked = vec![
                    self.arg_table(&args[0], span, name)?,
                    self.arg_col(&args[1], span, name)?,
                ];
                for arg in args.iter().skip(2) {
                    checked.push(self.arg_str(arg)?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "csv_shift" | "csv_rolling_mean" | "csv_rolling_sum" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_diff" | "csv_pct" | "csv_zscore" | "csv_minmax" | "csv_percent_rank" | "csv_dense_rank"
            | "csv_row_number" | "csv_cumprod" | "csv_cummin" | "csv_cummax" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_coalesce" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_nunique" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    Ty::I64,
                )))
            }
            "csv_mode" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    text,
                )))
            }
            "csv_prod" | "csv_sem" | "csv_mad" | "csv_skew" | "csv_kurtosis" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    Ty::F64,
                )))
            }
            "csv_cov" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::F64,
                )))
            }
            "csv_pow_col" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_f64(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_linreg" | "csv_logistic" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_predict" | "csv_resid" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_mae" | "csv_rmse" | "csv_mape" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::F64,
                )))
            }
            "csv_errors" | "csv_crosstab" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_histogram" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_ewma" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_f64(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_acf" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                    ],
                    Ty::F64,
                )))
            }
            "csv_kmeans" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_i64(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_mark" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_f64(&args[1])?,
                        self.arg_i64(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_apply_line" => {
                self.one_name(args, 5, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_f64(&args[1])?,
                        self.arg_f64(&args[2])?,
                        self.arg_col(&args[3], span, name)?,
                        self.arg_str(&args[4])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_profile" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_table(&args[0], span, name)?], Ty::Table)))
            }
            "csv_date_col" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                    ],
                    Ty::Void,
                )))
            }
            "csv_group_linreg" | "csv_group_corr" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                        self.arg_col(&args[3], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_mlinreg" => {
                if args.len() < 3 || args.len() > 6 {
                    return Err(CompileError::new(span, "mlinreg expects y and one to four x columns"));
                }
                let mut checked = vec![
                    self.arg_table(&args[0], span, name)?,
                    self.arg_col(&args[1], span, name)?,
                ];
                for arg in args.iter().skip(2) {
                    checked.push(self.arg_col(arg, span, name)?);
                }
                Ok(Some((checked, Ty::Table)))
            }
            "csv_replace_part" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                        self.arg_str(&args[3])?,
                    ],
                    Ty::Void,
                )))
            }
            "read_rows" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![self.arg_str(&args[0])?, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?],
                    Ty::Table,
                )))
            }
            "failed" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_table(&args[0], span, name)?], Ty::Bool)))
            }
            "assert" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, "assert expects a condition, or a condition and a message"));
                }
                let cond = self.check_expr(&args[0], None)?;
                if !(cond.ty == Ty::Bool || cond.ty.is_int()) {
                    return Err(CompileError::new(span, "assert expects a condition"));
                }
                let mut checked = vec![cond];
                if args.len() == 2 {
                    checked.push(self.arg_str(&args[1])?);
                }
                Ok(Some((checked, Ty::Void)))
            }
            "write_book" => {
                self.one_name(args, 5, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_str(&args[0])?,
                        self.arg_table(&args[1], span, name)?,
                        self.arg_str(&args[2])?,
                        self.arg_table(&args[3], span, name)?,
                        self.arg_str(&args[4])?,
                    ],
                    Ty::I64,
                )))
            }
            "csv_chart" => {
                if args.len() != 3 && args.len() != 4 {
                    return Err(CompileError::new(
                        span,
                        "chart expects a kind and a column, or a kind and two columns",
                    ));
                }
                let mut checked = vec![
                    self.arg_table(&args[0], span, name)?,
                    self.arg_str(&args[1])?,
                    self.arg_col(&args[2], span, name)?,
                ];
                if args.len() == 4 {
                    checked.push(self.arg_col(&args[3], span, name)?);
                }
                Ok(Some((checked, text)))
            }
            "csv_sample" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_i64(&args[1])?,
                        self.arg_i64(&args[2])?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_group_nunique" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        self.arg_table(&args[0], span, name)?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_abs_col" | "csv_group_count" => {
                self.one_name(args, 2, span, name)?;
                let ty = if name == "csv_group_count" { Ty::Table } else { Ty::Void };
                Ok(Some((
                    vec![self.arg_table(&args[0], span, name)?, self.arg_col(&args[1], span, name)?],
                    ty,
                )))
            }
            "run" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, "run expects a command"));
                }
                let mut checked = vec![self.arg_str(&args[0])?];
                if args.len() == 2 {
                    checked.push(self.arg_str(&args[1])?);
                }
                Ok(Some((checked, text)))
            }
            _ => self.added_call(name, args, span),
        }
    }

    fn struct_fields(name: &str) -> Vec<(String, Ty)> {
        STRUCTS.with(|slots| {
            slots
                .borrow()
                .iter()
                .find(|(found, _)| found == name)
                .map(|(_, fields)| fields.clone())
                .unwrap_or_default()
        })
    }

    fn struct_read(&mut self, name: &str, args: &[ast::Expr], span: Span) -> Result<Option<ir::Expr>> {
        if args.len() != 1 {
            return Ok(None);
        }
        let ast::ExprKind::Var(var) = &args[0].kind else {
            return Ok(None);
        };
        let Some(Ty::Struct(struct_name)) = self.lookup(var) else {
            return Ok(None);
        };
        let fields = Self::struct_fields(&struct_name);
        let Some((_, ty)) = fields.iter().find(|(field, _)| field == name) else {
            return Err(CompileError::new(
                span,
                format!("{struct_name} has no field '{name}'"),
            ));
        };
        let base = self.check_expr(&args[0], None)?;
        Ok(Some(ir::Expr {
            kind: ir::ExprKind::Field {
                base: Box::new(base),
                name: name.to_string(),
            },
            ty: ty.clone(),
            span,
        }))
    }

    fn struct_place(&mut self, expr: &ast::Expr) -> Result<Option<LValue>> {
        let ast::ExprKind::Call { name, args } = &expr.kind else {
            return Ok(None);
        };
        if args.len() != 1 {
            return Ok(None);
        }
        let ast::ExprKind::Var(var) = &args[0].kind else {
            return Ok(None);
        };
        let Some(Ty::Struct(struct_name)) = self.lookup(var) else {
            return Ok(None);
        };
        let fields = Self::struct_fields(&struct_name);
        let Some((_, ty)) = fields.iter().find(|(field, _)| field == name) else {
            return Err(CompileError::new(
                expr.span,
                format!("{struct_name} has no field '{name}'"),
            ));
        };
        let base = self.check_expr(&args[0], None)?;
        Ok(Some(LValue::Field {
            base,
            name: name.clone(),
            ty: ty.clone(),
        }))
    }

    fn added_call(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
    ) -> Result<Option<(Vec<ir::Expr>, Ty)>> {
        let text = str_ty();
        let table = |this: &mut Self, expr: &ast::Expr| this.arg_table(expr, span, name);
        match name {
            "arg_count" => {
                self.one_name(args, 0, span, name)?;
                Ok(Some((Vec::new(), Ty::I64)))
            }
            "arg" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_i64(&args[0])?], text)))
            }
            "format" => {
                if args.is_empty() || args.len() > 9 {
                    return Err(CompileError::new(span, "format expects a pattern and up to 8 values"));
                }
                let mut checked = vec![self.arg_str(&args[0])?];
                for arg in args.iter().skip(1) {
                    let value = self.check_expr(arg, None)?;
                    if value.ty != text && !value.ty.is_numeric() && value.ty != Ty::Bool && value.ty != Ty::List && value.ty != Ty::Map && value.ty != Ty::Array && value.ty != Ty::Model && value.ty != Ty::Tensor && value.ty != Ty::Layer && value.ty != Ty::Image && value.ty != Ty::Dag && value.ty != Ty::Suite {
                        return Err(CompileError::new(arg.span, "format fills {} with text, a number, bool, list, map, array, model, tensor, layer, image, dag, or suite"));
                    }
                    checked.push(value);
                }
                Ok(Some((checked, text)))
            }
            "json_get" | "hash" | "file_hash" => {
                self.one_name(args, if name == "json_get" { 2 } else { 1 }, span, name)?;
                let mut checked = vec![self.arg_str(&args[0])?];
                if name == "json_get" {
                    checked.push(self.arg_str(&args[1])?);
                }
                Ok(Some((checked, text)))
            }
            "time_parse" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], Ty::I64)))
            }
            "map_file" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], text.clone())))
            }
            "map_len" => {
                self.one_name(args, 1, span, name)?;
                let arg = self.check_expr(&args[0], None)?;
                if !arg.ty.is_ptr() {
                    return Err(CompileError::new(span, "map_len expects a mapped file"));
                }
                Ok(Some((vec![arg], Ty::I64)))
            }
            "unmap" | "tcp_close" => {
                self.one_name(args, 1, span, name)?;
                let arg = if name == "unmap" {
                    let arg = self.check_expr(&args[0], None)?;
                    if !arg.ty.is_ptr() {
                        return Err(CompileError::new(span, "unmap expects a mapped file"));
                    }
                    arg
                } else {
                    self.arg_i64(&args[0])?
                };
                Ok(Some((vec![arg], Ty::Void)))
            }
            "write_cols" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?, table(self, &args[1])?], Ty::I64)))
            }
            "read_cols" => {
                self.one_name(args, 1, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?], Ty::Table)))
            }
            "tcp_connect" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?, self.arg_i64(&args[1])?], Ty::I64)))
            }
            "tcp_send" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_i64(&args[0])?, self.arg_str(&args[1])?], Ty::I64)))
            }
            "tcp_recv" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_i64(&args[0])?, self.arg_i64(&args[1])?], text)))
            }
            "serve" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_i64(&args[0])?, table(self, &args[1])?], Ty::I64)))
            }
            "text_match_re" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], Ty::Bool)))
            }
            "text_replace_re" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?, self.arg_str(&args[2])?],
                    text,
                )))
            }
            "replace_re" | "csv_replace_re" => {
                if args.len() == 3 {
                    Ok(Some((
                        vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?, self.arg_str(&args[2])?],
                        text,
                    )))
                } else if args.len() == 4 {
                    Ok(Some((
                        vec![
                            table(self, &args[0])?,
                            self.arg_col(&args[1], span, name)?,
                            self.arg_str(&args[2])?,
                            self.arg_str(&args[3])?,
                        ],
                        Ty::Void,
                    )))
                } else {
                    Err(CompileError::new(span, "replace_re expects text or a column"))
                }
            }
            "csv_match_col" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![table(self, &args[0])?, self.arg_col(&args[1], span, name)?, self.arg_str(&args[2])?],
                    Ty::Table,
                )))
            }
            "csv_asof" => {
                self.one_name(args, 4, span, name)?;
                Ok(Some((
                    vec![
                        table(self, &args[0])?,
                        table(self, &args[1])?,
                        self.arg_col(&args[2], span, name)?,
                        self.arg_col(&args[3], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "csv_query" => {
                self.one_name(args, 2, span, name)?;
                Ok(Some((vec![table(self, &args[0])?, self.arg_str(&args[1])?], Ty::Table)))
            }
            "csv_time_col" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![table(self, &args[0])?, self.arg_col(&args[1], span, name)?, self.arg_str(&args[2])?],
                    Ty::Void,
                )))
            }
            "csv_confusion" | "csv_tree" => {
                self.one_name(args, 3, span, name)?;
                Ok(Some((
                    vec![
                        table(self, &args[0])?,
                        self.arg_col(&args[1], span, name)?,
                        self.arg_col(&args[2], span, name)?,
                    ],
                    Ty::Table,
                )))
            }
            "data_dot" => {
                self.one_name(args, 3, span, name)?;
                let a = self.check_expr(&args[0], Some(&Ty::Ptr(Box::new(Ty::F32))))?;
                let b = self.check_expr(&args[1], Some(&Ty::Ptr(Box::new(Ty::F32))))?;
                let n = self.arg_i64(&args[2])?;
                Ok(Some((vec![a, b, n], Ty::F32)))
            }
            "data_matmul" => {
                self.one_name(args, 6, span, name)?;
                let f32p = Ty::Ptr(Box::new(Ty::F32));
                Ok(Some((
                    vec![
                        self.check_expr(&args[0], Some(&f32p))?,
                        self.check_expr(&args[1], Some(&f32p))?,
                        self.check_expr(&args[2], Some(&f32p))?,
                        self.arg_i64(&args[3])?,
                        self.arg_i64(&args[4])?,
                        self.arg_i64(&args[5])?,
                    ],
                    Ty::Void,
                )))
            }
            _ => Ok(None),
        }
    }

    fn check_math(
        &mut self,
        name: &str,
        args: &[ast::Expr],
        span: Span,
        expect: Option<&Ty>,
    ) -> Result<ir::Expr> {
        let Some((_, form)) = crate::math::lookup(name) else {
            return Err(CompileError::new(span, format!("unknown prelude function '{name}'")));
        };
        if let Some(a0) = args.first() {
            let first_probe = self.check_expr(a0, None)?;
            if first_probe.ty == Ty::Array {
                if self.gpu {
                    return Err(CompileError::new(span, "a gpu function cannot use an array"));
                }
                if name == "pow" {
                    self.one_name(args, 2, span, "pow")?;
                    let rhs = self.check_expr(&args[1], None)?;
                    if rhs.ty == Ty::Array {
                        return Ok(Self::builtin_call("nd_pow", vec![first_probe, rhs], Ty::Array, span));
                    }
                    let rhs_f = self.arg_f64(&args[1])?;
                    return Ok(Self::builtin_call("nd_pow_s", vec![first_probe, rhs_f], Ty::Array, span));
                }
                let nd_fn = match name {
                    "abs" => Some("nd_abs"),
                    "sqrt" => Some("nd_sqrt"),
                    "exp" => Some("nd_exp"),
                    "log" => Some("nd_log"),
                    "log10" => Some("nd_log10"),
                    "sin" => Some("nd_sin"),
                    "cos" => Some("nd_cos"),
                    "tan" => Some("nd_tan"),
                    "floor" => Some("nd_floor"),
                    "ceil" => Some("nd_ceil"),
                    "round" => Some("nd_round"),
                    _ => None,
                };
                if let Some(target) = nd_fn {
                    self.one_name(args, 1, span, name)?;
                    return Ok(Self::builtin_call(target, vec![first_probe], Ty::Array, span));
                }
            } else if first_probe.ty == Ty::Tensor {
                if self.gpu {
                    return Err(CompileError::new(span, "a gpu function cannot use a tensor"));
                }
                if name == "pow" {
                    self.one_name(args, 2, span, "pow")?;
                    return Ok(Self::builtin_call("tensor_pow", vec![first_probe, self.arg_f64(&args[1])?], Ty::Tensor, span));
                }
                let t_fn = match name {
                    "abs" => Some("tensor_abs"),
                    "sqrt" => Some("tensor_sqrt"),
                    "exp" => Some("tensor_exp"),
                    "log" => Some("tensor_log"),
                    "tanh" => Some("tensor_tanh"),
                    _ => None,
                };
                if let Some(target) = t_fn {
                    self.one_name(args, 1, span, name)?;
                    return Ok(Self::builtin_call(target, vec![first_probe], Ty::Tensor, span));
                }
            }
        }
        let need = crate::math::arity(form);
        if args.len() != need {
            let message = if need == 0 {
                format!("{name} takes no arguments")
            } else {
                format!("{name} expects {need} arguments")
            };
            return Err(CompileError::new(span, message));
        }
        if form == crate::math::Form::Const {
            return Ok(math_const(name, span, expect));
        }
        let hint = match expect {
            Some(Ty::F32) | Some(Ty::F64) => expect,
            _ => None,
        };
        let mut checked = Vec::new();
        for arg in args {
            checked.push(self.check_math_arg(arg, hint)?);
        }
        if form == crate::math::Form::Pred {
            return Ok(ir::Expr {
                kind: ir::ExprKind::Call {
                    name: name.to_string(),
                    args: checked,
                    kind: CallKind::Builtin,
                },
                ty: Ty::Bool,
                span,
            });
        }
        let ty = if form == crate::math::Form::Abs {
            checked[0].ty.clone()
        } else if form == crate::math::Form::MinMax && checked.iter().all(|arg| arg.ty.is_int()) {
            if checked.iter().any(|arg| arg.ty == Ty::I64) {
                Ty::I64
            } else if checked.iter().any(|arg| arg.ty == Ty::I32) {
                Ty::I32
            } else {
                Ty::I8
            }
        } else if checked.iter().any(|arg| arg.ty == Ty::F64) {
            Ty::F64
        } else if checked.iter().any(|arg| arg.ty == Ty::F32) || expect == Some(&Ty::F32) {
            Ty::F32
        } else {
            Ty::F64
        };
        let mut casted = Vec::new();
        for arg in checked {
            casted.push(numeric_cast(arg, &ty));
        }
        Ok(ir::Expr {
            kind: ir::ExprKind::Call {
                name: name.to_string(),
                args: casted,
                kind: CallKind::Builtin,
            },
            ty,
            span,
        })
    }

    fn check_math_arg(&mut self, arg: &ast::Expr, hint: Option<&Ty>) -> Result<ir::Expr> {
        if let Some(want) = hint {
            if let Ok(expr) = self.check_expr(arg, Some(want)) {
                if expr.ty.is_numeric() {
                    return Ok(expr);
                }
            }
        }
        let expr = self.check_expr(arg, None)?;
        if !expr.ty.is_numeric() {
            return Err(CompileError::new(arg.span, "a math call expects a number"));
        }
        Ok(expr)
    }

    fn arg_list(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::List {
            return Err(CompileError::new(span, format!("{name} expects a list")));
        }
        Ok(expr)
    }

    fn arg_map(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Map {
            return Err(CompileError::new(span, format!("{name} expects a map")));
        }
        Ok(expr)
    }

    fn arg_db(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Db {
            return Err(CompileError::new(span, format!("{name} expects a db connection")));
        }
        Ok(expr)
    }

    fn arg_web_app(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::WebApp {
            return Err(CompileError::new(span, format!("{name} expects a web app")));
        }
        Ok(expr)
    }

    fn arg_web_ctx(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::WebCtx {
            return Err(CompileError::new(span, format!("{name} expects a web request context")));
        }
        Ok(expr)
    }

    fn arg_web_handler(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let ast::ExprKind::Var(fname) = &arg.kind else {
            return Err(CompileError::new(span, format!("{name} expects a handler function name")));
        };
        let Some(sig) = self.sigs.get(fname) else {
            return Err(CompileError::new(arg.span, format!("unknown handler function '{fname}'")));
        };
        if sig.gpu {
            return Err(CompileError::new(arg.span, format!("handler '{fname}' cannot be a gpu function")));
        }
        if sig.params.len() != 1 || sig.params[0].1 != Ty::WebCtx || sig.ret != Ty::Void {
            return Err(CompileError::new(
                arg.span,
                format!("web handler '{fname}' must have signature fn {fname}(c: web)"),
            ));
        }
        Ok(ir::Expr {
            kind: ir::ExprKind::FnRef(fname.clone()),
            ty: Ty::Ptr(Box::new(Ty::Void)),
            span: arg.span,
        })
    }

    fn arg_ws_conn(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::WsConn {
            return Err(CompileError::new(span, format!("{name} expects a ws connection")));
        }
        Ok(expr)
    }

    fn arg_web_task(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::WebTask {
            return Err(CompileError::new(span, format!("{name} expects a background task context")));
        }
        Ok(expr)
    }

    fn arg_chart(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Chart {
            return Err(CompileError::new(span, format!("{name} expects a chart")));
        }
        Ok(expr)
    }

    fn arg_dash(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Dash {
            return Err(CompileError::new(span, format!("{name} expects a dashboard")));
        }
        Ok(expr)
    }

    fn arg_array(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Array {
            return Err(CompileError::new(span, format!("{name} expects an array")));
        }
        Ok(expr)
    }

    fn arg_model(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Model {
            return Err(CompileError::new(span, format!("{name} expects a model")));
        }
        Ok(expr)
    }

    fn arg_tensor(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Tensor {
            return Err(CompileError::new(span, format!("{name} expects a tensor")));
        }
        Ok(expr)
    }

    fn arg_layer(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Layer {
            return Err(CompileError::new(span, format!("{name} expects a layer")));
        }
        Ok(expr)
    }

    fn arg_optim(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Optim {
            return Err(CompileError::new(span, format!("{name} expects an optimizer")));
        }
        Ok(expr)
    }

    fn arg_vocab(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Vocab {
            return Err(CompileError::new(span, format!("{name} expects a vocab")));
        }
        Ok(expr)
    }

    fn arg_vidx(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::VecIndex {
            return Err(CompileError::new(span, format!("{name} expects a vector index")));
        }
        Ok(expr)
    }

    fn arg_img(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Image {
            return Err(CompileError::new(span, format!("{name} expects an image")));
        }
        Ok(expr)
    }

    fn arg_dom(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Dom {
            return Err(CompileError::new(span, format!("{name} expects an XML/HTML dom handle")));
        }
        Ok(expr)
    }

    fn arg_dag(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Dag {
            return Err(CompileError::new(span, format!("{name} expects a dag handle")));
        }
        Ok(expr)
    }

    fn arg_cli(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Cli {
            return Err(CompileError::new(span, format!("{name} expects a cli handle")));
        }
        Ok(expr)
    }

    fn arg_suite(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, None)?;
        if expr.ty != Ty::Suite {
            return Err(CompileError::new(span, format!("{name} expects a test suite handle")));
        }
        Ok(expr)
    }

    fn arg_fn_sig(&mut self, arg: &ast::Expr, span: Span, name: &str, want_params: &[Ty], want_ret: &Ty, desc: &str) -> Result<ir::Expr> {
        let ast::ExprKind::Var(fname) = &arg.kind else {
            return Err(CompileError::new(span, format!("{name} expects a function name ({desc})")));
        };
        let Some(sig) = self.sigs.get(fname) else {
            return Err(CompileError::new(arg.span, format!("unknown function '{fname}'")));
        };
        if sig.gpu {
            return Err(CompileError::new(arg.span, format!("callback '{fname}' cannot be a gpu function")));
        }
        let ok = sig.params.len() == want_params.len()
            && sig.params.iter().zip(want_params.iter()).all(|((_, p), w)| p == w)
            && &sig.ret == want_ret;
        if !ok {
            return Err(CompileError::new(arg.span, format!("function '{fname}' must have signature {desc}")));
        }
        Ok(ir::Expr {
            kind: ir::ExprKind::FnRef(fname.clone()),
            ty: Ty::Ptr(Box::new(Ty::Void)),
            span: arg.span,
        })
    }

    fn arg_ws_handler(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let ast::ExprKind::Var(fname) = &arg.kind else {
            return Err(CompileError::new(span, format!("{name} expects a WebSocket handler function name")));
        };
        let Some(sig) = self.sigs.get(fname) else {
            return Err(CompileError::new(arg.span, format!("unknown handler function '{fname}'")));
        };
        if sig.gpu {
            return Err(CompileError::new(arg.span, format!("handler '{fname}' cannot be a gpu function")));
        }
        if sig.params.len() != 1 || sig.params[0].1 != Ty::WsConn || sig.ret != Ty::Void {
            return Err(CompileError::new(
                arg.span,
                format!("WebSocket handler '{fname}' must have signature fn {fname}(s: ws)"),
            ));
        }
        Ok(ir::Expr {
            kind: ir::ExprKind::FnRef(fname.clone()),
            ty: Ty::Ptr(Box::new(Ty::Void)),
            span: arg.span,
        })
    }

    fn arg_task_handler(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let ast::ExprKind::Var(fname) = &arg.kind else {
            return Err(CompileError::new(span, format!("{name} expects a task function name")));
        };
        let Some(sig) = self.sigs.get(fname) else {
            return Err(CompileError::new(arg.span, format!("unknown task function '{fname}'")));
        };
        if sig.gpu {
            return Err(CompileError::new(arg.span, format!("task '{fname}' cannot be a gpu function")));
        }
        if sig.params.len() != 1 || sig.params[0].1 != Ty::WebTask || sig.ret != Ty::Void {
            return Err(CompileError::new(
                arg.span,
                format!("background task '{fname}' must have signature fn {fname}(t: task)"),
            ));
        }
        Ok(ir::Expr {
            kind: ir::ExprKind::FnRef(fname.clone()),
            ty: Ty::Ptr(Box::new(Ty::Void)),
            span: arg.span,
        })
    }

    fn arg_bool(&mut self, arg: &ast::Expr, span: Span, name: &str) -> Result<ir::Expr> {
        let expr = self.check_expr(arg, Some(&Ty::Bool))?;
        if expr.ty != Ty::Bool {
            return Err(CompileError::new(span, format!("{name} expects a bool")));
        }
        Ok(expr)
    }

    fn typed_val_call(&mut self, base: &str, arg: &ast::Expr, span: Span) -> Result<(String, ir::Expr)> {
        let val = self.check_expr(arg, None)?;
        if val.ty == str_ty() {
            Ok((base.to_string(), val))
        } else if val.ty.is_int() {
            let val = if val.ty == Ty::I64 {
                val
            } else {
                ir::Expr { kind: ir::ExprKind::Cast { expr: Box::new(val) }, ty: Ty::I64, span }
            };
            Ok((format!("{base}_i64"), val))
        } else if val.ty.is_float() {
            let val = if val.ty == Ty::F64 {
                val
            } else {
                ir::Expr { kind: ir::ExprKind::Cast { expr: Box::new(val) }, ty: Ty::F64, span }
            };
            Ok((format!("{base}_f64"), val))
        } else if val.ty == Ty::Bool {
            Ok((format!("{base}_bool"), val))
        } else {
            Err(CompileError::new(span, "value must be text, a number, or a bool"))
        }
    }

    fn builtin_call(name: &str, args: Vec<ir::Expr>, ty: Ty, span: Span) -> ir::Expr {
        ir::Expr {
            kind: ir::ExprKind::Call {
                name: name.to_string(),
                args,
                kind: CallKind::Builtin,
            },
            ty,
            span,
        }
    }

    fn check_core_builtin(&mut self, name: &str, args: &[ast::Expr], span: Span) -> Result<Option<ir::Expr>> {
        let text = str_ty();
        match name {
            "value_free" => {
                self.one_name(args, 1, span, "free")?;
                let first = self.check_expr(&args[0], None)?;
                let target = match first.ty {
                    Ty::Table => "csv_free",
                    Ty::List => "list_free",
                    Ty::Map => "map_free",
                    Ty::Db => "db_close",
                    Ty::WebApp => "web_free",
                    Ty::WsConn => "ws_free",
                    Ty::Chart => "viz_free",
                    Ty::Dash => "dash_free",
                    Ty::Array => "nd_free",
                    Ty::Model => "ml_free",
                    Ty::Tensor => "tensor_free",
                    Ty::Layer => "layer_free",
                    Ty::Optim => "optim_free",
                    Ty::Vocab => "vocab_free",
                    Ty::VecIndex => "vidx_free",
                    Ty::Image => "img_free",
                    Ty::Dom => "dom_free",
                    Ty::Dag => "dag_free",
                    Ty::Cli => "cli_free",
                    Ty::Suite => "suite_free",
                    Ty::Ptr(_) => "data_free",
                    _ => return Err(CompileError::new(span, "free expects a table, list, map, db, app, ws, chart, dash, array, model, tensor, layer, optimizer, vocab, vecindex, image, dom, dag, cli, suite, or text")),
                };
                return Ok(Some(Self::builtin_call(target, vec![first], Ty::Void, span)));
            }
            "value_close" => {
                self.one_name(args, 1, span, "close")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::Db => Ok(Some(Self::builtin_call("db_close", vec![first], Ty::Void, span))),
                    Ty::WsConn => Ok(Some(Self::builtin_call("ws_close", vec![first], Ty::Void, span))),
                    _ => self.check_builtin("close", args, span).map(Some),
                };
            }
            "value_query" => {
                self.one_name(args, 2, span, "query")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::Db => {
                        let sql = self.arg_str(&args[1])?;
                        Ok(Some(Self::builtin_call("db_query", vec![first, sql], Ty::Table, span)))
                    }
                    Ty::WebCtx => {
                        let key = self.arg_str(&args[1])?;
                        Ok(Some(Self::builtin_call("web_query", vec![first, key], text, span)))
                    }
                    Ty::WsConn => {
                        let key = self.arg_str(&args[1])?;
                        Ok(Some(Self::builtin_call("ws_query", vec![first, key], text, span)))
                    }
                    _ => self.check_builtin("csv_query", args, span).map(Some),
                };
            }
            "value_config" => {
                self.one_name(args, 2, span, "config")?;
                let first = self.check_expr(&args[0], None)?;
                let key = self.arg_str(&args[1])?;
                return match first.ty {
                    Ty::WebApp => Ok(Some(Self::builtin_call("web_get_config", vec![first, key], text, span))),
                    Ty::WebCtx => Ok(Some(Self::builtin_call("web_ctx_config", vec![first, key], text, span))),
                    Ty::WsConn => Ok(Some(Self::builtin_call("ws_config", vec![first, key], text, span))),
                    Ty::WebTask => Ok(Some(Self::builtin_call("task_config", vec![first, key], text, span))),
                    _ => Err(CompileError::new(span, "config expects a web app, web context, ws, or task")),
                };
            }
            "value_header" => {
                self.one_name(args, 2, span, "header")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::WebCtx => {
                        let key = self.arg_str(&args[1])?;
                        Ok(Some(Self::builtin_call("web_header", vec![first, key], text, span)))
                    }
                    Ty::WsConn => {
                        let key = self.arg_str(&args[1])?;
                        Ok(Some(Self::builtin_call("ws_header", vec![first, key], text, span)))
                    }
                    _ => self.check_builtin("csv_header", args, span).map(Some),
                };
            }
            "value_path" => {
                self.one_name(args, 1, span, "path")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::WebCtx => Ok(Some(Self::builtin_call("web_path", vec![first], text, span))),
                    Ty::WsConn => Ok(Some(Self::builtin_call("ws_path", vec![first], text, span))),
                    _ => Err(CompileError::new(span, "path expects a web context or ws connection")),
                };
            }
            "value_param" => {
                self.one_name(args, 2, span, "param")?;
                let first = self.check_expr(&args[0], None)?;
                let key = self.arg_str(&args[1])?;
                return match first.ty {
                    Ty::WebCtx => Ok(Some(Self::builtin_call("web_param", vec![first, key], text, span))),
                    Ty::WsConn => Ok(Some(Self::builtin_call("ws_param", vec![first, key], text, span))),
                    _ => Err(CompileError::new(span, "param expects a web context or ws connection")),
                };
            }
            "value_send" => {
                if let Some(a0) = args.first() {
                    let t0 = self.check_expr(a0, None)?.ty;
                    if t0 == Ty::WsConn {
                        return self.check_core_builtin("ws_send", args, span);
                    }
                }
                return self.check_core_builtin("web_send", args, span);
            }
            "value_db" => {
                self.one_name(args, 1, span, "db")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::WebCtx => Ok(Some(Self::builtin_call("web_ctx_db", vec![first], Ty::Db, span))),
                    Ty::WsConn => Ok(Some(Self::builtin_call("ws_db", vec![first], Ty::Db, span))),
                    Ty::WebTask => Ok(Some(Self::builtin_call("task_db", vec![first], Ty::Db, span))),
                    _ => Err(CompileError::new(span, "db() expects a web context, ws connection, or task")),
                };
            }
            "value_background" => {
                self.one_name(args, 4, span, "background")?;
                let first = self.check_expr(&args[0], None)?;
                let tname = self.arg_str(&args[1])?;
                let handler = self.arg_task_handler(&args[2], span, "background")?;
                let payload = self.arg_str(&args[3])?;
                return match first.ty {
                    Ty::WebApp => Ok(Some(Self::builtin_call("web_bg_run", vec![first, tname, handler, payload], text, span))),
                    Ty::WebCtx => Ok(Some(Self::builtin_call("web_ctx_bg", vec![first, tname, handler, payload], text, span))),
                    _ => Err(CompileError::new(span, "background expects a web app or web context")),
                };
            }
            "value_html" => {
                if let Some(a0) = args.first() {
                    let t0 = self.check_expr(a0, None)?.ty;
                    match t0 {
                        Ty::WebCtx => return self.check_core_builtin("web_resp_html", args, span),
                        Ty::Chart => return self.check_core_builtin("viz_html", args, span),
                        Ty::Dash => return self.check_core_builtin("dash_html", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "html expects a web context, chart, or dashboard"));
            }
            "value_theme" => {
                self.one_name(args, 2, span, "theme")?;
                let first = self.check_expr(&args[0], None)?;
                let mode = self.arg_str(&args[1])?;
                return match first.ty {
                    Ty::Chart => Ok(Some(Self::builtin_call("viz_theme", vec![first, mode], Ty::Void, span))),
                    Ty::Dash => Ok(Some(Self::builtin_call("dash_theme", vec![first, mode], Ty::Void, span))),
                    _ => Err(CompileError::new(span, "theme expects a chart or dashboard")),
                };
            }
            "value_save_html" => {
                self.one_name(args, 2, span, "save_html")?;
                let first = self.check_expr(&args[0], None)?;
                let path = self.arg_str(&args[1])?;
                return match first.ty {
                    Ty::Chart => Ok(Some(Self::builtin_call("viz_save_html", vec![first, path], Ty::Bool, span))),
                    Ty::Dash => Ok(Some(Self::builtin_call("dash_save_html", vec![first, path], Ty::Bool, span))),
                    _ => Err(CompileError::new(span, "save_html expects a chart or dashboard")),
                };
            }
            "value_len" => {
                self.one_name(args, 1, span, "len")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::List => Ok(Some(Self::builtin_call("list_len", vec![first], Ty::I64, span))),
                    Ty::Map => Ok(Some(Self::builtin_call("dict_len", vec![first], Ty::I64, span))),
                    Ty::Array => Ok(Some(Self::builtin_call("nd_len", vec![first], Ty::I64, span))),
                    Ty::Tensor => Ok(Some(Self::builtin_call("tensor_len", vec![first], Ty::I64, span))),
                    Ty::VecIndex => Ok(Some(Self::builtin_call("vidx_len", vec![first], Ty::I64, span))),
                    _ => self.check_builtin("text_len", args, span).map(Some),
                };
            }
            "value_size" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Array => return self.check_core_builtin("nd_size", args, span),
                        Ty::Tensor => return self.check_core_builtin("tensor_size", args, span),
                        Ty::Vocab => return self.check_core_builtin("vocab_size", args, span),
                        _ => {}
                    }
                }
                return self.check_core_builtin("viz_size", args, span);
            }
            "value_rows" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Array {
                        return self.check_core_builtin("nd_rows", args, span);
                    }
                }
                return self.check_builtin("csv_rows", args, span).map(Some);
            }
            "value_cols" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Array {
                        return self.check_core_builtin("nd_cols", args, span);
                    }
                }
                return self.check_builtin("csv_cols", args, span).map(Some);
            }
            "value_sum" | "value_mean" | "value_min" | "value_max" | "value_var" | "value_stdev"
            | "value_prod" | "value_median" | "value_quantile" | "value_transpose" | "value_clip"
            | "value_cumsum" | "value_cumprod" => {
                let suffix = &name["value_".len()..];
                if let Some(a0) = args.first() {
                    let t0 = self.check_expr(a0, None)?.ty;
                    if t0 == Ty::Array {
                        let nd_name = if suffix == "stdev" { "nd_std".to_string() } else { format!("nd_{suffix}") };
                        return self.check_core_builtin(&nd_name, args, span);
                    }
                    if t0 == Ty::Tensor && matches!(suffix, "sum" | "mean" | "transpose") {
                        let t_name = format!("tensor_{suffix}");
                        return self.check_core_builtin(&t_name, args, span);
                    }
                }
                let csv_name = format!("csv_{suffix}");
                return self.check_builtin(&csv_name, args, span).map(Some);
            }
            "value_slice" => {
                if let Some(a0) = args.first() {
                    let t0 = self.check_expr(a0, None)?.ty;
                    if t0 == Ty::List {
                        return self.check_core_builtin("list_slice", args, span);
                    }
                    if t0 == Ty::Array {
                        return self.check_core_builtin("nd_slice", args, span);
                    }
                }
                return self.check_builtin("text_slice", args, span).map(Some);
            }
            "value_find" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::List {
                        return self.check_core_builtin("list_find", args, span);
                    }
                }
                return self.check_builtin("text_find", args, span).map(Some);
            }
            "value_json" => {
                if args.len() == 2 {
                    let first = self.check_expr(&args[0], None)?;
                    if first.ty == Ty::WebCtx {
                        let body = self.check_expr(&args[1], None)?;
                        return match body.ty {
                            Ty::Map => Ok(Some(Self::builtin_call("web_resp_json_map", vec![first, body], Ty::Void, span))),
                            Ty::List => Ok(Some(Self::builtin_call("web_resp_json_list", vec![first, body], Ty::Void, span))),
                            _ if body.ty == text => Ok(Some(Self::builtin_call("web_resp_json", vec![first, body], Ty::Void, span))),
                            _ => Err(CompileError::new(span, "c.json expects text, a map, or a list")),
                        };
                    }
                }
                self.one_name(args, 1, span, "json")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::List => Ok(Some(Self::builtin_call("list_json", vec![first], text, span))),
                    Ty::Map => Ok(Some(Self::builtin_call("map_json", vec![first], text, span))),
                    Ty::Array => Ok(Some(Self::builtin_call("nd_json", vec![first], text, span))),
                    _ => self.check_builtin("json_text", args, span).map(Some),
                };
            }
            "value_set" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_set", args, span),
                        Ty::Map => return self.check_core_builtin("map_set", args, span),
                        Ty::Array => return self.check_core_builtin("nd_set", args, span),
                        Ty::Tensor => return self.check_core_builtin("tensor_set", args, span),
                        Ty::WebApp => return self.check_core_builtin("web_set_config", args, span),
                        Ty::WebCtx => return self.check_core_builtin("web_local_set", args, span),
                        Ty::Dag => return self.check_core_builtin("dag_set", args, span),
                        _ => {}
                    }
                }
                return self.check_builtin("csv_set", args, span).map(Some);
            }
            "value_set_num" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_set_num", args, span),
                        Ty::Map => return self.check_core_builtin("map_set_num", args, span),
                        _ => {}
                    }
                }
                return self.check_builtin("csv_set_num", args, span).map(Some);
            }
            "value_num" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_num", args, span),
                        Ty::Map => return self.check_core_builtin("map_num", args, span),
                        _ => {}
                    }
                }
                return self.check_builtin("csv_num", args, span).map(Some);
            }
            "value_clear" => {
                self.one_name(args, 1, span, "clear")?;
                let first = self.check_expr(&args[0], None)?;
                return match first.ty {
                    Ty::List => Ok(Some(Self::builtin_call("list_clear", vec![first], Ty::Void, span))),
                    Ty::Map => Ok(Some(Self::builtin_call("map_clear", vec![first], Ty::Void, span))),
                    _ => self.check_builtin("csv_clear", args, span).map(Some),
                };
            }
            "value_sort" => {
                if let Some(a0) = args.first() {
                    let t0 = self.check_expr(a0, None)?.ty;
                    if t0 == Ty::List {
                        return self.check_core_builtin("list_sort", args, span);
                    }
                    if t0 == Ty::Array {
                        return self.check_core_builtin("nd_sort", args, span);
                    }
                }
                return self.check_builtin("csv_sort", args, span).map(Some);
            }
            "value_sort_num" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::List {
                        return self.check_core_builtin("list_sort_num", args, span);
                    }
                }
                return self.check_builtin("csv_sort_num", args, span).map(Some);
            }
            "value_join" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_join", args, span),
                        Ty::WsConn => return self.check_core_builtin("ws_join", args, span),
                        _ => {}
                    }
                }
                return self.check_builtin("csv_join", args, span).map(Some);
            }
            "value_get" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_get", args, span),
                        Ty::Map => return self.check_core_builtin("map_get", args, span),
                        Ty::Array => return self.check_core_builtin("nd_get", args, span),
                        Ty::Tensor => return self.check_core_builtin("tensor_get", args, span),
                        Ty::WebApp => return self.check_core_builtin("web_get", args, span),
                        Ty::WebCtx => return self.check_core_builtin("web_local_get", args, span),
                        Ty::Dag => return self.check_core_builtin("dag_get", args, span),
                        Ty::Cli => return self.check_core_builtin("cli_get", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "get expects a list, map, array, tensor, app, web context, dag, or cli"));
            }
            "value_has" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_has", args, span),
                        Ty::Map => return self.check_core_builtin("map_has", args, span),
                        Ty::Dag => return self.check_core_builtin("dag_has", args, span),
                        Ty::Cli => return self.check_core_builtin("cli_has", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "has expects a list, map, dag, or cli"));
            }
            "value_count" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Dom {
                        return self.check_core_builtin("dom_count", args, span);
                    }
                }
                return Ok(None);
            }
            "value_status" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Dag {
                        return self.check_core_builtin("dag_status", args, span);
                    }
                }
                return self.check_core_builtin("web_status", args, span);
            }
            "value_text" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Dom {
                        return self.check_core_builtin("dom_text", args, span);
                    }
                }
                return self.check_core_builtin("web_resp_text", args, span);
            }
            "value_report" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Dag => return self.check_core_builtin("dag_report", args, span),
                        Ty::Suite => return self.check_core_builtin("suite_report", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "report expects a dag or test suite"));
            }
            "value_del" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::List => return self.check_core_builtin("list_del", args, span),
                        Ty::Map => return self.check_core_builtin("map_del", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "del expects a list or map"));
            }
            "text_concat" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(
                    "text_concat",
                    vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?],
                    text,
                    span,
                )));
            }
            "text_eq" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(
                    "text_eq",
                    vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?],
                    Ty::Bool,
                    span,
                )));
            }
            "to_text" => {
                self.one_name(args, 1, span, name)?;
                let val = self.check_expr(&args[0], None)?;
                if val.ty == text {
                    return Ok(Some(Self::builtin_call("to_text_str", vec![val], text, span)));
                } else if val.ty.is_int() {
                    let val = if val.ty == Ty::I64 { val } else { ir::Expr { kind: ir::ExprKind::Cast { expr: Box::new(val) }, ty: Ty::I64, span } };
                    return Ok(Some(Self::builtin_call("to_text_i64", vec![val], text, span)));
                } else if val.ty.is_float() {
                    let val = if val.ty == Ty::F64 { val } else { ir::Expr { kind: ir::ExprKind::Cast { expr: Box::new(val) }, ty: Ty::F64, span } };
                    return Ok(Some(Self::builtin_call("to_text_f64", vec![val], text, span)));
                } else if val.ty == Ty::Bool {
                    return Ok(Some(Self::builtin_call("to_text_bool", vec![val], text, span)));
                } else if val.ty == Ty::List {
                    return Ok(Some(Self::builtin_call("list_json", vec![val], text, span)));
                } else if val.ty == Ty::Map {
                    return Ok(Some(Self::builtin_call("map_json", vec![val], text, span)));
                } else if val.ty == Ty::Table {
                    return Ok(Some(Self::builtin_call("csv_text", vec![val], text, span)));
                } else if val.ty == Ty::Array {
                    return Ok(Some(Self::builtin_call("nd_text", vec![val], text, span)));
                } else if val.ty == Ty::Model {
                    return Ok(Some(Self::builtin_call("ml_summary", vec![val], text, span)));
                } else if val.ty == Ty::Tensor {
                    return Ok(Some(Self::builtin_call("tensor_text", vec![val], text, span)));
                } else if val.ty == Ty::Layer {
                    return Ok(Some(Self::builtin_call("layer_summary", vec![val], text, span)));
                } else if val.ty == Ty::Image {
                    return Ok(Some(Self::builtin_call("img_summary", vec![val], text, span)));
                } else if val.ty == Ty::Dag {
                    return Ok(Some(Self::builtin_call("dag_summary", vec![val], text, span)));
                } else if val.ty == Ty::Suite {
                    return Ok(Some(Self::builtin_call("suite_report", vec![val], text, span)));
                }
                return Err(CompileError::new(span, "to_text expects text, a number, bool, list, map, table, array, model, tensor, layer, image, dag, or suite"));
            }
            "to_int" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("to_int", vec![self.arg_str(&args[0])?], Ty::I64, span)));
            }
            "to_float" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("to_float", vec![self.arg_str(&args[0])?], Ty::F64, span)));
            }
            "json_escape" | "json_quote" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], text, span)));
            }
            "list_new" => {
                self.one_name(args, 0, span, name)?;
                return Ok(Some(Self::builtin_call("list_new", Vec::new(), Ty::List, span)));
            }
            "list_parse_json" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("list_parse_json", vec![self.arg_str(&args[0])?], Ty::List, span)));
            }
            "list_push" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let (call, val) = self.typed_val_call("list_push", &args[1], span)?;
                return Ok(Some(Self::builtin_call(&call, vec![xs, val], Ty::Void, span)));
            }
            "list_push_num" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let n = self.arg_f64(&args[1])?;
                return Ok(Some(Self::builtin_call("list_push_f64", vec![xs, n], Ty::Void, span)));
            }
            "list_pop" => {
                self.one_name(args, 1, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call("list_pop", vec![xs], text, span)));
            }
            "list_get" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let i = self.arg_i64(&args[1])?;
                return Ok(Some(Self::builtin_call("list_get", vec![xs, i], text, span)));
            }
            "list_num" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let i = self.arg_i64(&args[1])?;
                return Ok(Some(Self::builtin_call("list_num", vec![xs, i], Ty::F64, span)));
            }
            "list_set" => {
                self.one_name(args, 3, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let i = self.arg_i64(&args[1])?;
                let (call, val) = self.typed_val_call("list_set", &args[2], span)?;
                return Ok(Some(Self::builtin_call(&call, vec![xs, i, val], Ty::Void, span)));
            }
            "list_set_num" => {
                self.one_name(args, 3, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let i = self.arg_i64(&args[1])?;
                let n = self.arg_f64(&args[2])?;
                return Ok(Some(Self::builtin_call("list_set_f64", vec![xs, i, n], Ty::Void, span)));
            }
            "list_del" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let i = self.arg_i64(&args[1])?;
                return Ok(Some(Self::builtin_call("list_del", vec![xs, i], Ty::Bool, span)));
            }
            "list_len" => {
                self.one_name(args, 1, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call("list_len", vec![xs], Ty::I64, span)));
            }
            "list_find" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let v = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("list_find", vec![xs, v], Ty::I64, span)));
            }
            "list_has" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let v = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("list_has", vec![xs, v], Ty::Bool, span)));
            }
            "list_join" => {
                self.one_name(args, 2, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let sep = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("list_join", vec![xs, sep], text, span)));
            }
            "list_sort" | "list_sort_num" | "list_reverse" | "list_clear" | "list_free" => {
                self.one_name(args, 1, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![xs], Ty::Void, span)));
            }
            "list_slice" => {
                self.one_name(args, 3, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                let a = self.arg_i64(&args[1])?;
                let b = self.arg_i64(&args[2])?;
                return Ok(Some(Self::builtin_call("list_slice", vec![xs, a, b], Ty::List, span)));
            }
            "list_json" => {
                self.one_name(args, 1, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call("list_json", vec![xs], text, span)));
            }
            "map_new" => {
                self.one_name(args, 0, span, name)?;
                return Ok(Some(Self::builtin_call("map_new", Vec::new(), Ty::Map, span)));
            }
            "map_parse_json" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("map_parse_json", vec![self.arg_str(&args[0])?], Ty::Map, span)));
            }
            "map_set" => {
                self.one_name(args, 3, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                let k = self.arg_str(&args[1])?;
                let (call, val) = self.typed_val_call("map_set", &args[2], span)?;
                return Ok(Some(Self::builtin_call(&call, vec![m, k, val], Ty::Void, span)));
            }
            "map_set_num" => {
                self.one_name(args, 3, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                let k = self.arg_str(&args[1])?;
                let n = self.arg_f64(&args[2])?;
                return Ok(Some(Self::builtin_call("map_set_f64", vec![m, k, n], Ty::Void, span)));
            }
            "map_get" => {
                self.one_name(args, 2, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                let k = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("map_get", vec![m, k], text, span)));
            }
            "map_get_or" => {
                self.one_name(args, 3, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                let k = self.arg_str(&args[1])?;
                let fb = self.arg_str(&args[2])?;
                return Ok(Some(Self::builtin_call("map_get_or", vec![m, k, fb], text, span)));
            }
            "map_num" => {
                self.one_name(args, 2, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                let k = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("map_num", vec![m, k], Ty::F64, span)));
            }
            "map_has" | "map_del" => {
                self.one_name(args, 2, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                let k = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call(name, vec![m, k], Ty::Bool, span)));
            }
            "dict_len" => {
                self.one_name(args, 1, span, "map.len")?;
                let m = self.arg_map(&args[0], span, "map.len")?;
                return Ok(Some(Self::builtin_call("dict_len", vec![m], Ty::I64, span)));
            }
            "map_keys" | "map_values" => {
                self.one_name(args, 1, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![m], Ty::List, span)));
            }
            "map_clear" | "map_free" => {
                self.one_name(args, 1, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![m], Ty::Void, span)));
            }
            "map_json" => {
                self.one_name(args, 1, span, name)?;
                let m = self.arg_map(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call("map_json", vec![m], text, span)));
            }
            "rand_seed" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("rand_seed", vec![self.arg_i64(&args[0])?], Ty::Void, span)));
            }
            "rand_float" => {
                self.one_name(args, 0, span, name)?;
                return Ok(Some(Self::builtin_call("rand_float", Vec::new(), Ty::F64, span)));
            }
            "rand_range" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call("rand_range", vec![self.arg_i64(&args[0])?, self.arg_i64(&args[1])?], Ty::I64, span)));
            }
            "rand_uniform" | "rand_normal" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_f64(&args[0])?, self.arg_f64(&args[1])?], Ty::F64, span)));
            }
            "rand_shuffle" => {
                self.one_name(args, 1, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call("rand_shuffle", vec![xs], Ty::Void, span)));
            }
            "rand_choice" => {
                self.one_name(args, 1, span, name)?;
                let xs = self.arg_list(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call("rand_choice", vec![xs], text, span)));
            }
            "crypto_sha256"
            | "crypto_b64_enc"
            | "crypto_b64_dec"
            | "crypto_b64url_enc"
            | "crypto_b64url_dec"
            | "crypto_url_enc"
            | "crypto_url_dec" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], text, span)));
            }
            "crypto_hmac_sha256" | "crypto_hmac_sha256_b64url" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], text, span)));
            }
            "crypto_pbkdf2" => {
                self.one_name(args, 3, span, name)?;
                return Ok(Some(Self::builtin_call(
                    "crypto_pbkdf2",
                    vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?, self.arg_i64(&args[2])?],
                    text,
                    span,
                )));
            }
            "crypto_eq" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call("crypto_eq", vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "crypto_random_hex" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("crypto_random_hex", vec![self.arg_i64(&args[0])?], text, span)));
            }
            "crypto_uuid" => {
                self.one_name(args, 0, span, name)?;
                return Ok(Some(Self::builtin_call("crypto_uuid", Vec::new(), text, span)));
            }
            "log_level" | "log_file" | "log_debug" | "log_info" | "log_warn" | "log_error" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], Ty::Void, span)));
            }
            "log_json" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call("log_json", vec![self.arg_bool(&args[0], span, name)?], Ty::Void, span)));
            }
            "db_open" => {
                self.one_name(args, 1, span, "db.open")?;
                return Ok(Some(Self::builtin_call("db_open", vec![self.arg_str(&args[0])?], Ty::Db, span)));
            }
            "db_close" => {
                self.one_name(args, 1, span, "db.close")?;
                let c = self.arg_db(&args[0], span, "db.close")?;
                return Ok(Some(Self::builtin_call("db_close", vec![c], Ty::Void, span)));
            }
            "db_last_error" | "db_dump_sql" => {
                self.one_name(args, 1, span, name)?;
                let c = self.arg_db(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c], text, span)));
            }
            "db_changes" | "db_last_id" => {
                self.one_name(args, 1, span, name)?;
                let c = self.arg_db(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c], Ty::I64, span)));
            }
            "db_begin" | "db_commit" | "db_rollback" => {
                self.one_name(args, 1, span, name)?;
                let c = self.arg_db(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c], Ty::Bool, span)));
            }
            "db_tables" => {
                self.one_name(args, 1, span, "db.tables")?;
                let c = self.arg_db(&args[0], span, "db.tables")?;
                return Ok(Some(Self::builtin_call("db_tables", vec![c], Ty::Table, span)));
            }
            "db_schema" => {
                self.one_name(args, 2, span, "db.schema")?;
                let c = self.arg_db(&args[0], span, "db.schema")?;
                let tname = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("db_schema", vec![c, tname], Ty::Table, span)));
            }
            "db_exec" => {
                self.one_name(args, 2, span, "db.exec")?;
                let c = self.arg_db(&args[0], span, "db.exec")?;
                let sql = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("db_exec", vec![c, sql], Ty::I64, span)));
            }
            "db_exec_params" => {
                self.one_name(args, 3, span, "db.exec_params")?;
                let c = self.arg_db(&args[0], span, "db.exec_params")?;
                let sql = self.arg_str(&args[1])?;
                let ps = self.arg_list(&args[2], span, "db.exec_params")?;
                return Ok(Some(Self::builtin_call("db_exec_params", vec![c, sql, ps], Ty::I64, span)));
            }
            "db_query" => {
                self.one_name(args, 2, span, "db.query")?;
                let c = self.arg_db(&args[0], span, "db.query")?;
                let sql = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("db_query", vec![c, sql], Ty::Table, span)));
            }
            "db_query_params" => {
                self.one_name(args, 3, span, "db.query_params")?;
                let c = self.arg_db(&args[0], span, "db.query_params")?;
                let sql = self.arg_str(&args[1])?;
                let ps = self.arg_list(&args[2], span, "db.query_params")?;
                return Ok(Some(Self::builtin_call("db_query_params", vec![c, sql, ps], Ty::Table, span)));
            }
            "db_query_one" => {
                self.one_name(args, 2, span, "db.query_one")?;
                let c = self.arg_db(&args[0], span, "db.query_one")?;
                let sql = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("db_query_one", vec![c, sql], Ty::Map, span)));
            }
            "db_query_one_params" => {
                self.one_name(args, 3, span, "db.query_one_params")?;
                let c = self.arg_db(&args[0], span, "db.query_one_params")?;
                let sql = self.arg_str(&args[1])?;
                let ps = self.arg_list(&args[2], span, "db.query_one_params")?;
                return Ok(Some(Self::builtin_call("db_query_one_params", vec![c, sql, ps], Ty::Map, span)));
            }
            "db_scalar" => {
                self.one_name(args, 2, span, "db.scalar")?;
                let c = self.arg_db(&args[0], span, "db.scalar")?;
                let sql = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("db_scalar", vec![c, sql], text, span)));
            }
            "db_scalar_params" => {
                self.one_name(args, 3, span, "db.scalar_params")?;
                let c = self.arg_db(&args[0], span, "db.scalar_params")?;
                let sql = self.arg_str(&args[1])?;
                let ps = self.arg_list(&args[2], span, "db.scalar_params")?;
                return Ok(Some(Self::builtin_call("db_scalar_params", vec![c, sql, ps], text, span)));
            }
            "db_load_table" => {
                self.one_name(args, 3, span, "db.load_table")?;
                let c = self.arg_db(&args[0], span, "db.load_table")?;
                let tname = self.arg_str(&args[1])?;
                let tbl = self.arg_table(&args[2], span, "db.load_table")?;
                return Ok(Some(Self::builtin_call("db_load_table", vec![c, tname, tbl], Ty::I64, span)));
            }
            "db_load_csv" => {
                self.one_name(args, 3, span, "db.load_csv")?;
                let c = self.arg_db(&args[0], span, "db.load_csv")?;
                let tname = self.arg_str(&args[1])?;
                let path = self.arg_str(&args[2])?;
                return Ok(Some(Self::builtin_call("db_load_csv", vec![c, tname, path], Ty::I64, span)));
            }
            "web_app" => {
                self.one_name(args, 0, span, "web.app")?;
                return Ok(Some(Self::builtin_call("web_app", Vec::new(), Ty::WebApp, span)));
            }
            "web_html_escape" => {
                self.one_name(args, 1, span, "web.html_escape")?;
                return Ok(Some(Self::builtin_call("web_html_escape", vec![self.arg_str(&args[0])?], text, span)));
            }
            "web_render_string" | "web_render_file" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_str(&args[0])?;
                let m = self.arg_map(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, m], text, span)));
            }
            "web_get" | "web_post" | "web_put" | "web_patch" | "web_delete" => {
                self.one_name(args, 3, span, name)?;
                let app = self.arg_web_app(&args[0], span, name)?;
                let pat = self.arg_str(&args[1])?;
                let handler = self.arg_web_handler(&args[2], span, name)?;
                let method = match name {
                    "web_get" => "GET",
                    "web_post" => "POST",
                    "web_put" => "PUT",
                    "web_patch" => "PATCH",
                    _ => "DELETE",
                };
                let mexpr = ir::Expr { kind: ir::ExprKind::Str(method.to_string()), ty: text, span };
                return Ok(Some(Self::builtin_call("web_route", vec![app, mexpr, pat, handler], Ty::Void, span)));
            }
            "web_route" => {
                self.one_name(args, 4, span, "route")?;
                let app = self.arg_web_app(&args[0], span, "route")?;
                let method = self.arg_str(&args[1])?;
                let pat = self.arg_str(&args[2])?;
                let handler = self.arg_web_handler(&args[3], span, "route")?;
                return Ok(Some(Self::builtin_call("web_route", vec![app, method, pat, handler], Ty::Void, span)));
            }
            "web_use" | "web_after" => {
                self.one_name(args, 2, span, name)?;
                let app = self.arg_web_app(&args[0], span, name)?;
                let handler = self.arg_web_handler(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![app, handler], Ty::Void, span)));
            }
            "web_on_error" => {
                self.one_name(args, 3, span, "on_error")?;
                let app = self.arg_web_app(&args[0], span, "on_error")?;
                let code = self.arg_i64(&args[1])?;
                let handler = self.arg_web_handler(&args[2], span, "on_error")?;
                return Ok(Some(Self::builtin_call("web_on_error", vec![app, code, handler], Ty::Void, span)));
            }
            "web_static" => {
                self.one_name(args, 3, span, "static_dir")?;
                let app = self.arg_web_app(&args[0], span, "static_dir")?;
                return Ok(Some(Self::builtin_call("web_static", vec![app, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "web_templates" | "web_secret" => {
                self.one_name(args, 2, span, name)?;
                let app = self.arg_web_app(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![app, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "web_set_config" => {
                self.one_name(args, 3, span, "set")?;
                let app = self.arg_web_app(&args[0], span, "set")?;
                return Ok(Some(Self::builtin_call("web_set_config", vec![app, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "web_get_config" => {
                self.one_name(args, 2, span, "config")?;
                let app = self.arg_web_app(&args[0], span, "config")?;
                return Ok(Some(Self::builtin_call("web_get_config", vec![app, self.arg_str(&args[1])?], text, span)));
            }
            "web_listen" | "web_start" => {
                self.one_name(args, 2, span, name)?;
                let app = self.arg_web_app(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![app, self.arg_i64(&args[1])?], Ty::I64, span)));
            }
            "web_listen_host" => {
                self.one_name(args, 3, span, "listen_host")?;
                let app = self.arg_web_app(&args[0], span, "listen_host")?;
                return Ok(Some(Self::builtin_call("web_listen_host", vec![app, self.arg_str(&args[1])?, self.arg_i64(&args[2])?], Ty::I64, span)));
            }
            "web_port" => {
                self.one_name(args, 1, span, "port")?;
                let app = self.arg_web_app(&args[0], span, "port")?;
                return Ok(Some(Self::builtin_call("web_port", vec![app], Ty::I64, span)));
            }
            "web_stop" | "web_free" => {
                self.one_name(args, 1, span, name)?;
                let app = self.arg_web_app(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![app], Ty::Void, span)));
            }
            "web_dispatch" => {
                self.one_name(args, 5, span, "dispatch")?;
                let app = self.arg_web_app(&args[0], span, "dispatch")?;
                return Ok(Some(Self::builtin_call(
                    "web_dispatch",
                    vec![app, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?, self.arg_str(&args[4])?],
                    Ty::Map,
                    span,
                )));
            }
            "web_method" | "web_path" | "web_raw_query" | "web_body" | "web_remote" => {
                self.one_name(args, 1, span, name)?;
                let c = self.arg_web_ctx(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c], text, span)));
            }
            "web_param" | "web_query" | "web_header" | "web_form" | "web_cookie"
            | "web_session_get" | "web_local_get" | "web_ctx_config" => {
                self.one_name(args, 2, span, name)?;
                let c = self.arg_web_ctx(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c, self.arg_str(&args[1])?], text, span)));
            }
            "web_query_or" => {
                self.one_name(args, 3, span, "query_or")?;
                let c = self.arg_web_ctx(&args[0], span, "query_or")?;
                return Ok(Some(Self::builtin_call("web_query_or", vec![c, self.arg_str(&args[1])?, self.arg_str(&args[2])?], text, span)));
            }
            "web_json_body" => {
                self.one_name(args, 1, span, "json_body")?;
                let c = self.arg_web_ctx(&args[0], span, "json_body")?;
                return Ok(Some(Self::builtin_call("web_json_body", vec![c], Ty::Map, span)));
            }
            "web_json_list" => {
                self.one_name(args, 1, span, "json_list")?;
                let c = self.arg_web_ctx(&args[0], span, "json_list")?;
                return Ok(Some(Self::builtin_call("web_json_list", vec![c], Ty::List, span)));
            }
            "web_session_set" | "web_local_set" | "web_set_header" | "web_set_cookie" => {
                self.one_name(args, 3, span, name)?;
                let c = self.arg_web_ctx(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "web_set_cookie_opts" => {
                self.one_name(args, 6, span, "set_cookie_opts")?;
                let c = self.arg_web_ctx(&args[0], span, "set_cookie_opts")?;
                return Ok(Some(Self::builtin_call(
                    "web_set_cookie_opts",
                    vec![c, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_i64(&args[3])?, self.arg_bool(&args[4], span, "set_cookie_opts")?, self.arg_str(&args[5])?],
                    Ty::Void,
                    span,
                )));
            }
            "web_session_del" | "web_clear_cookie" | "web_resp_text" | "web_resp_html"
            | "web_redirect" | "web_send_file" => {
                self.one_name(args, 2, span, name)?;
                let c = self.arg_web_ctx(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "web_session_clear" => {
                self.one_name(args, 1, span, "session_clear")?;
                let c = self.arg_web_ctx(&args[0], span, "session_clear")?;
                return Ok(Some(Self::builtin_call("web_session_clear", vec![c], Ty::Void, span)));
            }
            "web_status" => {
                self.one_name(args, 2, span, "status")?;
                let c = self.arg_web_ctx(&args[0], span, "status")?;
                return Ok(Some(Self::builtin_call("web_status", vec![c, self.arg_i64(&args[1])?], Ty::Void, span)));
            }
            "web_get_status" => {
                self.one_name(args, 1, span, "get_status")?;
                let c = self.arg_web_ctx(&args[0], span, "get_status")?;
                return Ok(Some(Self::builtin_call("web_get_status", vec![c], Ty::I64, span)));
            }
            "web_send" => {
                self.one_name(args, 4, span, "send")?;
                let c = self.arg_web_ctx(&args[0], span, "send")?;
                return Ok(Some(Self::builtin_call("web_send", vec![c, self.arg_i64(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?], Ty::Void, span)));
            }
            "web_render" => {
                self.one_name(args, 3, span, "render")?;
                let c = self.arg_web_ctx(&args[0], span, "render")?;
                let tmpl = self.arg_str(&args[1])?;
                let data = self.arg_map(&args[2], span, "render")?;
                return Ok(Some(Self::builtin_call("web_render", vec![c, tmpl, data], Ty::Void, span)));
            }
            "web_abort" => {
                self.one_name(args, 3, span, "abort")?;
                let c = self.arg_web_ctx(&args[0], span, "abort")?;
                return Ok(Some(Self::builtin_call("web_abort", vec![c, self.arg_i64(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "web_attach_db" => {
                self.one_name(args, 2, span, "attach_db")?;
                let app = self.arg_web_app(&args[0], span, "attach_db")?;
                let conn = self.arg_db(&args[1], span, "attach_db")?;
                return Ok(Some(Self::builtin_call("web_attach_db", vec![app, conn], Ty::Void, span)));
            }
            "web_api_info" => {
                self.one_name(args, 4, span, "api_info")?;
                let app = self.arg_web_app(&args[0], span, "api_info")?;
                return Ok(Some(Self::builtin_call("web_api_info", vec![app, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?], Ty::Void, span)));
            }
            "web_doc_route" => {
                if args.len() != 6 && args.len() != 7 {
                    return Err(CompileError::new(span, "doc_route expects 5 or 6 arguments: (method, pattern, summary, tag, auth_required[, rules_map])"));
                }
                let app = self.arg_web_app(&args[0], span, "doc_route")?;
                let m = self.arg_str(&args[1])?;
                let pat = self.arg_str(&args[2])?;
                let summary = self.arg_str(&args[3])?;
                let tag = self.arg_str(&args[4])?;
                let auth_req = self.arg_bool(&args[5], span, "doc_route")?;
                let schema = if args.len() == 7 {
                    self.arg_map(&args[6], span, "doc_route")?
                } else {
                    ir::Expr { kind: ir::ExprKind::Null, ty: Ty::Ptr(Box::new(Ty::Void)), span }
                };
                return Ok(Some(Self::builtin_call("web_doc_route", vec![app, m, pat, summary, tag, auth_req, schema], Ty::Void, span)));
            }
            "web_openapi_json" => {
                self.one_name(args, 1, span, "openapi_json")?;
                let app = self.arg_web_app(&args[0], span, "openapi_json")?;
                return Ok(Some(Self::builtin_call("web_openapi_json", vec![app], text, span)));
            }
            "web_enable_docs" => {
                self.one_name(args, 3, span, "enable_docs")?;
                let app = self.arg_web_app(&args[0], span, "enable_docs")?;
                return Ok(Some(Self::builtin_call("web_enable_docs", vec![app, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "web_ws_route" => {
                self.one_name(args, 3, span, "ws")?;
                let app = self.arg_web_app(&args[0], span, "ws")?;
                let pat = self.arg_str(&args[1])?;
                let h = self.arg_ws_handler(&args[2], span, "ws")?;
                return Ok(Some(Self::builtin_call("web_ws_route", vec![app, pat, h], Ty::Void, span)));
            }
            "web_task_status" | "web_task_result" => {
                self.one_name(args, 2, span, name)?;
                let app = self.arg_web_app(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![app, self.arg_str(&args[1])?], text, span)));
            }
            "web_wait_tasks" => {
                self.one_name(args, 1, span, "wait_tasks")?;
                let app = self.arg_web_app(&args[0], span, "wait_tasks")?;
                return Ok(Some(Self::builtin_call("web_wait_tasks", vec![app], Ty::Void, span)));
            }
            "web_validate" => {
                self.one_name(args, 2, span, "validate")?;
                let c = self.arg_web_ctx(&args[0], span, "validate")?;
                let rules = self.arg_map(&args[1], span, "validate")?;
                return Ok(Some(Self::builtin_call("web_validate", vec![c, rules], Ty::Map, span)));
            }
            "web_is_aborted" => {
                self.one_name(args, 1, span, "is_aborted")?;
                let c = self.arg_web_ctx(&args[0], span, "is_aborted")?;
                return Ok(Some(Self::builtin_call("web_is_aborted", vec![c], Ty::Bool, span)));
            }
            "web_bearer" => {
                self.one_name(args, 1, span, "bearer")?;
                let c = self.arg_web_ctx(&args[0], span, "bearer")?;
                return Ok(Some(Self::builtin_call("web_bearer", vec![c], text, span)));
            }
            "web_require_jwt" => {
                self.one_name(args, 2, span, "require_jwt")?;
                let c = self.arg_web_ctx(&args[0], span, "require_jwt")?;
                return Ok(Some(Self::builtin_call("web_require_jwt", vec![c, self.arg_str(&args[1])?], Ty::Map, span)));
            }
            "web_require_role" => {
                self.one_name(args, 2, span, "require_role")?;
                let c = self.arg_web_ctx(&args[0], span, "require_role")?;
                return Ok(Some(Self::builtin_call("web_require_role", vec![c, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "web_resp_json_table" => {
                self.one_name(args, 2, span, "json_table")?;
                let c = self.arg_web_ctx(&args[0], span, "json_table")?;
                let tbl = self.arg_table(&args[1], span, "json_table")?;
                return Ok(Some(Self::builtin_call("web_resp_json_table", vec![c, tbl], Ty::Void, span)));
            }
            "web_resp_json_row" => {
                self.one_name(args, 3, span, "json_row")?;
                let c = self.arg_web_ctx(&args[0], span, "json_row")?;
                let tbl = self.arg_table(&args[1], span, "json_row")?;
                let idx = self.arg_i64(&args[2])?;
                return Ok(Some(Self::builtin_call("web_resp_json_row", vec![c, tbl, idx], Ty::Void, span)));
            }
            "web_json_error" => {
                self.one_name(args, 3, span, "json_error")?;
                let c = self.arg_web_ctx(&args[0], span, "json_error")?;
                return Ok(Some(Self::builtin_call("web_json_error", vec![c, self.arg_i64(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            /* --- auth module --- */
            "auth_hash_password" | "auth_bearer" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], text, span)));
            }
            "auth_hash_password_iters" => {
                self.one_name(args, 2, span, "auth.hash_password_iters")?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?, self.arg_i64(&args[1])?], text, span)));
            }
            "auth_verify_password" | "auth_jwt_valid" | "auth_has_role" | "auth_has_any_role" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "auth_jwt_sign" => {
                self.one_name(args, 3, span, "auth.jwt_sign")?;
                let claims = self.arg_map(&args[0], span, "auth.jwt_sign")?;
                let sec = self.arg_str(&args[1])?;
                let ttl = self.arg_i64(&args[2])?;
                return Ok(Some(Self::builtin_call("auth_jwt_sign", vec![claims, sec, ttl], text, span)));
            }
            "auth_jwt_verify" => {
                self.one_name(args, 2, span, "auth.jwt_verify")?;
                return Ok(Some(Self::builtin_call("auth_jwt_verify", vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], Ty::Map, span)));
            }
            "auth_jwt_decode" => {
                self.one_name(args, 1, span, "auth.jwt_decode")?;
                return Ok(Some(Self::builtin_call("auth_jwt_decode", vec![self.arg_str(&args[0])?], Ty::Map, span)));
            }
            /* --- api module --- */
            "api_validate" => {
                self.one_name(args, 2, span, "api.validate")?;
                let data = self.arg_map(&args[0], span, "api.validate")?;
                let rules = self.arg_map(&args[1], span, "api.validate")?;
                return Ok(Some(Self::builtin_call("api_validate", vec![data, rules], Ty::List, span)));
            }
            "api_to_json" => {
                self.one_name(args, 2, span, "api.to_json")?;
                let data = self.arg_map(&args[0], span, "api.to_json")?;
                let rules = self.arg_map(&args[1], span, "api.to_json")?;
                return Ok(Some(Self::builtin_call("api_to_json", vec![data, rules], text, span)));
            }
            "api_schema_json" => {
                self.one_name(args, 1, span, "api.schema_json")?;
                let rules = self.arg_map(&args[0], span, "api.schema_json")?;
                return Ok(Some(Self::builtin_call("api_schema_json", vec![rules], text, span)));
            }
            "api_table_json" => {
                self.one_name(args, 1, span, "api.table_json")?;
                let tbl = self.arg_table(&args[0], span, "api.table_json")?;
                return Ok(Some(Self::builtin_call("api_table_json", vec![tbl], text, span)));
            }
            "api_row_json" => {
                self.one_name(args, 2, span, "api.row_json")?;
                let tbl = self.arg_table(&args[0], span, "api.row_json")?;
                let idx = self.arg_i64(&args[1])?;
                return Ok(Some(Self::builtin_call("api_row_json", vec![tbl, idx], text, span)));
            }
            /* --- task context --- */
            "task_id" | "task_name" | "task_payload" => {
                self.one_name(args, 1, span, name)?;
                let t = self.arg_web_task(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t], text, span)));
            }
            "task_set_result" => {
                self.one_name(args, 2, span, "set_result")?;
                let t = self.arg_web_task(&args[0], span, "set_result")?;
                return Ok(Some(Self::builtin_call("task_set_result", vec![t, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            /* --- ws module & handle --- */
            "ws_connect" => {
                self.one_name(args, 1, span, "ws.connect")?;
                return Ok(Some(Self::builtin_call("ws_connect", vec![self.arg_str(&args[0])?], Ty::WsConn, span)));
            }
            "ws_send" => {
                self.one_name(args, 2, span, "send")?;
                let s = self.arg_ws_conn(&args[0], span, "send")?;
                return Ok(Some(Self::builtin_call("ws_send", vec![s, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "ws_recv" => {
                self.one_name(args, 1, span, "recv")?;
                let s = self.arg_ws_conn(&args[0], span, "recv")?;
                return Ok(Some(Self::builtin_call("ws_recv", vec![s], text, span)));
            }
            "ws_is_open" => {
                self.one_name(args, 1, span, "is_open")?;
                let s = self.arg_ws_conn(&args[0], span, "is_open")?;
                return Ok(Some(Self::builtin_call("ws_is_open", vec![s], Ty::Bool, span)));
            }
            "ws_join" => {
                self.one_name(args, 2, span, "join")?;
                let s = self.arg_ws_conn(&args[0], span, "join")?;
                return Ok(Some(Self::builtin_call("ws_join", vec![s, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "ws_broadcast" => {
                self.one_name(args, 3, span, "broadcast")?;
                let s = self.arg_ws_conn(&args[0], span, "broadcast")?;
                return Ok(Some(Self::builtin_call("ws_broadcast", vec![s, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::I64, span)));
            }
            "ws_close" | "ws_free" => {
                self.one_name(args, 1, span, name)?;
                let s = self.arg_ws_conn(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![s], Ty::Void, span)));
            }
            /* --- viz / chart --- */
            "viz_chart" => {
                self.one_name(args, 2, span, "viz.chart")?;
                return Ok(Some(Self::builtin_call("viz_chart", vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], Ty::Chart, span)));
            }
            "viz_size" => {
                self.one_name(args, 3, span, "size")?;
                let ch = self.arg_chart(&args[0], span, "size")?;
                return Ok(Some(Self::builtin_call("viz_size", vec![ch, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?], Ty::Void, span)));
            }
            "viz_axis" | "viz_add_series" => {
                self.one_name(args, 3, span, name)?;
                let ch = self.arg_chart(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![ch, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "viz_add_xy" => {
                self.one_name(args, 4, span, "add_xy")?;
                let ch = self.arg_chart(&args[0], span, "add_xy")?;
                return Ok(Some(Self::builtin_call("viz_add_xy", vec![ch, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?], Ty::Void, span)));
            }
            "viz_add_ohlc" => {
                self.one_name(args, 6, span, "add_ohlc")?;
                let ch = self.arg_chart(&args[0], span, "add_ohlc")?;
                return Ok(Some(Self::builtin_call(
                    "viz_add_ohlc",
                    vec![ch, self.arg_str(&args[1])?, self.arg_f64(&args[2])?, self.arg_f64(&args[3])?, self.arg_f64(&args[4])?, self.arg_f64(&args[5])?],
                    Ty::Void,
                    span,
                )));
            }
            "viz_theme" | "viz_palette" | "viz_labels" => {
                self.one_name(args, 2, span, name)?;
                let ch = self.arg_chart(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![ch, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "viz_bins" => {
                self.one_name(args, 2, span, "bins")?;
                let ch = self.arg_chart(&args[0], span, "bins")?;
                return Ok(Some(Self::builtin_call("viz_bins", vec![ch, self.arg_i64(&args[1])?], Ty::Void, span)));
            }
            "viz_from_table" | "viz_from_table_groups" | "viz_from_table_matrix" => {
                self.one_name(args, 4, span, name)?;
                let ch = self.arg_chart(&args[0], span, name)?;
                let tbl = self.arg_table(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![ch, tbl, self.arg_str(&args[2])?, self.arg_str(&args[3])?], Ty::Void, span)));
            }
            "viz_from_table_ohlc" => {
                self.one_name(args, 7, span, "from_table_ohlc")?;
                let ch = self.arg_chart(&args[0], span, "from_table_ohlc")?;
                let tbl = self.arg_table(&args[1], span, "from_table_ohlc")?;
                return Ok(Some(Self::builtin_call(
                    "viz_from_table_ohlc",
                    vec![ch, tbl, self.arg_str(&args[2])?, self.arg_str(&args[3])?, self.arg_str(&args[4])?, self.arg_str(&args[5])?, self.arg_str(&args[6])?],
                    Ty::Void,
                    span,
                )));
            }
            "viz_svg" | "viz_embed_html" | "viz_html" => {
                self.one_name(args, 1, span, name)?;
                let ch = self.arg_chart(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![ch], text, span)));
            }
            "viz_save_svg" | "viz_save_html" | "viz_save_png" => {
                self.one_name(args, 2, span, name)?;
                let ch = self.arg_chart(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![ch, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "viz_free" => {
                self.one_name(args, 1, span, "free")?;
                let ch = self.arg_chart(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("viz_free", vec![ch], Ty::Void, span)));
            }
            "web_send_chart_png" => {
                self.one_name(args, 2, span, "send_chart_png")?;
                let c = self.arg_web_ctx(&args[0], span, "send_chart_png")?;
                let ch = self.arg_chart(&args[1], span, "send_chart_png")?;
                return Ok(Some(Self::builtin_call("web_send_chart_png", vec![c, ch], Ty::Void, span)));
            }
            /* --- dash / interactive dashboard --- */
            "dash_new" => {
                self.one_name(args, 1, span, "dash.new")?;
                return Ok(Some(Self::builtin_call("dash_new", vec![self.arg_str(&args[0])?], Ty::Dash, span)));
            }
            "dash_subtitle" | "dash_theme" | "dash_export_url" => {
                self.one_name(args, 2, span, name)?;
                let d = self.arg_dash(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![d, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "dash_kpi" | "dash_filter_select" => {
                self.one_name(args, 5, span, name)?;
                let d = self.arg_dash(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(
                    name,
                    vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?, self.arg_str(&args[4])?],
                    Ty::Void,
                    span,
                )));
            }
            "dash_filter_range" => {
                self.one_name(args, 6, span, "filter_range")?;
                let d = self.arg_dash(&args[0], span, "filter_range")?;
                return Ok(Some(Self::builtin_call(
                    "dash_filter_range",
                    vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_f64(&args[3])?, self.arg_f64(&args[4])?, self.arg_f64(&args[5])?],
                    Ty::Void,
                    span,
                )));
            }
            "dash_filter_search" => {
                self.one_name(args, 4, span, "filter_search")?;
                let d = self.arg_dash(&args[0], span, "filter_search")?;
                return Ok(Some(Self::builtin_call("dash_filter_search", vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?], Ty::Void, span)));
            }
            "dash_add_chart" => {
                self.one_name(args, 3, span, "add_chart")?;
                let d = self.arg_dash(&args[0], span, "add_chart")?;
                let ch = self.arg_chart(&args[1], span, "add_chart")?;
                return Ok(Some(Self::builtin_call("dash_add_chart", vec![d, ch, self.arg_i64(&args[2])?], Ty::Void, span)));
            }
            "dash_add_table" => {
                self.one_name(args, 4, span, "add_table")?;
                let d = self.arg_dash(&args[0], span, "add_table")?;
                let title = self.arg_str(&args[1])?;
                let tbl = self.arg_table(&args[2], span, "add_table")?;
                let url = self.arg_str(&args[3])?;
                return Ok(Some(Self::builtin_call("dash_add_table", vec![d, title, tbl, url], Ty::Void, span)));
            }
            "dash_add_note" => {
                self.one_name(args, 3, span, "add_note")?;
                let d = self.arg_dash(&args[0], span, "add_note")?;
                return Ok(Some(Self::builtin_call("dash_add_note", vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "dash_html" => {
                self.one_name(args, 1, span, "html")?;
                let d = self.arg_dash(&args[0], span, "html")?;
                return Ok(Some(Self::builtin_call("dash_html", vec![d], text, span)));
            }
            "dash_save_html" => {
                self.one_name(args, 2, span, "save_html")?;
                let d = self.arg_dash(&args[0], span, "save_html")?;
                return Ok(Some(Self::builtin_call("dash_save_html", vec![d, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "dash_free" => {
                self.one_name(args, 1, span, "free")?;
                let d = self.arg_dash(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("dash_free", vec![d], Ty::Void, span)));
            }
            /* --- array (Native N-D Arrays) --- */
            "np_seed" => {
                self.one_name(args, 1, span, "array.seed")?;
                return Ok(Some(Self::builtin_call("np_seed", vec![self.arg_i64(&args[0])?], Ty::Void, span)));
            }
            "np_zeros" | "np_ones" | "np_rand" | "np_randn" | "np_array" => {
                let label = if name == "np_array" { "array.new" } else { name };
                self.one_name(args, 1, span, label)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], Ty::Array, span)));
            }
            "np_full" => {
                self.one_name(args, 2, span, "array.full")?;
                return Ok(Some(Self::builtin_call("np_full", vec![self.arg_str(&args[0])?, self.arg_f64(&args[1])?], Ty::Array, span)));
            }
            "np_arange" => {
                self.one_name(args, 3, span, "array.range")?;
                return Ok(Some(Self::builtin_call("np_arange", vec![self.arg_f64(&args[0])?, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?], Ty::Array, span)));
            }
            "np_linspace" | "np_logspace" => {
                self.one_name(args, 3, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_f64(&args[0])?, self.arg_f64(&args[1])?, self.arg_i64(&args[2])?], Ty::Array, span)));
            }
            "np_eye" => {
                self.one_name(args, 1, span, "array.eye")?;
                return Ok(Some(Self::builtin_call("np_eye", vec![self.arg_i64(&args[0])?], Ty::Array, span)));
            }
            "np_diag" => {
                self.one_name(args, 1, span, "array.diag")?;
                let a = self.arg_array(&args[0], span, "array.diag")?;
                return Ok(Some(Self::builtin_call("np_diag", vec![a], Ty::Array, span)));
            }
            "np_uniform" => {
                self.one_name(args, 3, span, "array.uniform")?;
                return Ok(Some(Self::builtin_call("np_uniform", vec![self.arg_f64(&args[0])?, self.arg_f64(&args[1])?, self.arg_str(&args[2])?], Ty::Array, span)));
            }
            "np_from_table" => {
                self.one_name(args, 2, span, "array.from_table")?;
                let tbl = self.arg_table(&args[0], span, "array.from_table")?;
                return Ok(Some(Self::builtin_call("np_from_table", vec![tbl, self.arg_str(&args[1])?], Ty::Array, span)));
            }
            "np_concat" | "np_stack" => {
                self.one_name(args, 3, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b, self.arg_i64(&args[2])?], Ty::Array, span)));
            }
            "np_vstack" | "np_hstack" | "np_outer" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Array, span)));
            }
            "np_where" => {
                self.one_name(args, 3, span, "array.where")?;
                let c = self.arg_array(&args[0], span, "array.where")?;
                let x = self.arg_array(&args[1], span, "array.where")?;
                let y = self.arg_array(&args[2], span, "array.where")?;
                return Ok(Some(Self::builtin_call("np_where", vec![c, x, y], Ty::Array, span)));
            }
            "nd_free" => {
                self.one_name(args, 1, span, "free")?;
                let a = self.arg_array(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("nd_free", vec![a], Ty::Void, span)));
            }
            "nd_ndim" | "nd_size" | "nd_len" | "nd_rows" | "nd_cols" | "nd_argmin" | "nd_argmax" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], Ty::I64, span)));
            }
            "nd_dim" => {
                self.one_name(args, 2, span, "dim")?;
                let a = self.arg_array(&args[0], span, "dim")?;
                return Ok(Some(Self::builtin_call("nd_dim", vec![a, self.arg_i64(&args[1])?], Ty::I64, span)));
            }
            "nd_shape" | "nd_json" | "nd_text" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], text, span)));
            }
            "nd_get" => {
                self.one_name(args, 2, span, "get")?;
                let a = self.arg_array(&args[0], span, "get")?;
                return Ok(Some(Self::builtin_call("nd_get", vec![a, self.arg_i64(&args[1])?], Ty::F64, span)));
            }
            "nd_at2" => {
                self.one_name(args, 3, span, "at")?;
                let a = self.arg_array(&args[0], span, "at")?;
                return Ok(Some(Self::builtin_call("nd_at2", vec![a, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?], Ty::F64, span)));
            }
            "nd_at3" => {
                self.one_name(args, 4, span, "at3")?;
                let a = self.arg_array(&args[0], span, "at3")?;
                return Ok(Some(Self::builtin_call("nd_at3", vec![a, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_i64(&args[3])?], Ty::F64, span)));
            }
            "nd_at_nd" => {
                self.one_name(args, 2, span, "at_nd")?;
                let a = self.arg_array(&args[0], span, "at_nd")?;
                return Ok(Some(Self::builtin_call("nd_at_nd", vec![a, self.arg_str(&args[1])?], Ty::F64, span)));
            }
            "nd_set" => {
                self.one_name(args, 3, span, "set")?;
                let a = self.arg_array(&args[0], span, "set")?;
                return Ok(Some(Self::builtin_call("nd_set", vec![a, self.arg_i64(&args[1])?, self.arg_f64(&args[2])?], Ty::Void, span)));
            }
            "nd_set2" => {
                self.one_name(args, 4, span, "set2")?;
                let a = self.arg_array(&args[0], span, "set2")?;
                return Ok(Some(Self::builtin_call("nd_set2", vec![a, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_f64(&args[3])?], Ty::Void, span)));
            }
            "nd_set3" => {
                self.one_name(args, 5, span, "set3")?;
                let a = self.arg_array(&args[0], span, "set3")?;
                return Ok(Some(Self::builtin_call("nd_set3", vec![a, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_i64(&args[3])?, self.arg_f64(&args[4])?], Ty::Void, span)));
            }
            "nd_set_nd" => {
                self.one_name(args, 3, span, "set_nd")?;
                let a = self.arg_array(&args[0], span, "set_nd")?;
                return Ok(Some(Self::builtin_call("nd_set_nd", vec![a, self.arg_str(&args[1])?, self.arg_f64(&args[2])?], Ty::Void, span)));
            }
            "nd_to_list" => {
                self.one_name(args, 1, span, "to_list")?;
                let a = self.arg_array(&args[0], span, "to_list")?;
                return Ok(Some(Self::builtin_call("nd_to_list", vec![a], Ty::List, span)));
            }
            "nd_to_table" => {
                self.one_name(args, 2, span, "to_table")?;
                let a = self.arg_array(&args[0], span, "to_table")?;
                return Ok(Some(Self::builtin_call("nd_to_table", vec![a, self.arg_str(&args[1])?], Ty::Table, span)));
            }
            "nd_copy" | "nd_flatten" | "nd_squeeze" | "nd_transpose" | "nd_sort"
            | "nd_cumsum" | "nd_cumprod" | "nd_neg" | "nd_abs" | "nd_sqrt"
            | "nd_exp" | "nd_log" | "nd_log10" | "nd_sin" | "nd_cos" | "nd_tan"
            | "nd_floor" | "nd_ceil" | "nd_round" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], Ty::Array, span)));
            }
            "nd_reshape" | "nd_permute" | "nd_slice" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, self.arg_str(&args[1])?], Ty::Array, span)));
            }
            "nd_unsqueeze" | "nd_sum_axis" | "nd_mean_axis" | "nd_min_axis" | "nd_max_axis"
            | "nd_var_axis" | "nd_std_axis" | "nd_argmin_axis" | "nd_argmax_axis" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, self.arg_i64(&args[1])?], Ty::Array, span)));
            }
            "nd_clip" => {
                self.one_name(args, 3, span, "clip")?;
                let a = self.arg_array(&args[0], span, "clip")?;
                return Ok(Some(Self::builtin_call("nd_clip", vec![a, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?], Ty::Array, span)));
            }
            "nd_mask" | "nd_add" | "nd_sub" | "nd_mul" | "nd_div" | "nd_pow"
            | "nd_gt" | "nd_ge" | "nd_lt" | "nd_le" | "nd_eq" | "nd_maximum" | "nd_minimum"
            | "nd_matmul" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Array, span)));
            }
            "nd_add_s" | "nd_sub_s" | "nd_mul_s" | "nd_div_s" | "nd_pow_s" | "nd_gt_s" | "nd_lt_s" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, self.arg_f64(&args[1])?], Ty::Array, span)));
            }
            "nd_rsub_s" | "nd_rdiv_s" => {
                self.one_name(args, 2, span, name)?;
                let s = self.arg_f64(&args[0])?;
                let a = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![s, a], Ty::Array, span)));
            }
            "nd_sum" | "nd_prod" | "nd_mean" | "nd_min" | "nd_max" | "nd_var" | "nd_std" | "nd_median" | "nd_norm" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], Ty::F64, span)));
            }
            "nd_quantile" => {
                self.one_name(args, 2, span, "quantile")?;
                let a = self.arg_array(&args[0], span, "quantile")?;
                return Ok(Some(Self::builtin_call("nd_quantile", vec![a, self.arg_f64(&args[1])?], Ty::F64, span)));
            }
            "nd_any" | "nd_all" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], Ty::Bool, span)));
            }
            "nd_dot" => {
                self.one_name(args, 2, span, "dot")?;
                let a = self.arg_array(&args[0], span, "dot")?;
                let b = self.arg_array(&args[1], span, "dot")?;
                return Ok(Some(Self::builtin_call("nd_dot", vec![a, b], Ty::F64, span)));
            }
            /* --- linalg (Linear Algebra) --- */
            "linalg_det" | "linalg_cond" | "linalg_trace" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], Ty::F64, span)));
            }
            "linalg_rank" => {
                self.one_name(args, 1, span, "linalg.rank")?;
                let a = self.arg_array(&args[0], span, "linalg.rank")?;
                return Ok(Some(Self::builtin_call("linalg_rank", vec![a], Ty::I64, span)));
            }
            "linalg_norm" => {
                self.one_name(args, 2, span, "linalg.norm")?;
                let a = self.arg_array(&args[0], span, "linalg.norm")?;
                return Ok(Some(Self::builtin_call("linalg_norm", vec![a, self.arg_str(&args[1])?], Ty::F64, span)));
            }
            "linalg_inv" | "linalg_pinv" | "linalg_cholesky"
            | "linalg_lu_l" | "linalg_lu_u" | "linalg_lu_p"
            | "linalg_qr_q" | "linalg_qr_r"
            | "linalg_svd_u" | "linalg_svd_s" | "linalg_svd_vt"
            | "linalg_eigvals" | "linalg_eigvecs" | "linalg_eig_real" => {
                self.one_name(args, 1, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a], Ty::Array, span)));
            }
            "linalg_solve" | "linalg_lstsq" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Array, span)));
            }
            /* --- sci (FFT, Integration, ODEs, Interpolation, Optimization) --- */
            "sci_fft_real" | "sci_fft_imag" | "sci_rfft_mag" => {
                self.one_name(args, 1, span, name)?;
                let x = self.arg_array(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![x], Ty::Array, span)));
            }
            "sci_ifft_real" | "sci_ifft_imag" | "sci_convolve" | "sci_polyval" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Array, span)));
            }
            "sci_fftfreq" => {
                self.one_name(args, 2, span, "numerics.fftfreq")?;
                return Ok(Some(Self::builtin_call("sci_fftfreq", vec![self.arg_i64(&args[0])?, self.arg_f64(&args[1])?], Ty::Array, span)));
            }
            "sci_trapz" | "sci_simpson" => {
                self.one_name(args, 2, span, name)?;
                let y = self.arg_array(&args[0], span, name)?;
                let x = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![y, x], Ty::F64, span)));
            }
            "sci_quad" => {
                self.one_name(args, 3, span, "numerics.quad")?;
                let f = self.arg_fn_sig(&args[0], span, "numerics.quad", &[Ty::F64], &Ty::F64, "def f(x: float) -> float")?;
                return Ok(Some(Self::builtin_call("sci_quad", vec![f, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?], Ty::F64, span)));
            }
            "sci_ode_rk4" => {
                self.one_name(args, 5, span, "numerics.ode_rk4")?;
                let f = self.arg_fn_sig(&args[0], span, "numerics.ode_rk4", &[Ty::F64, Ty::F64], &Ty::F64, "def f(t: float, y: float) -> float")?;
                return Ok(Some(Self::builtin_call("sci_ode_rk4", vec![f, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?, self.arg_f64(&args[3])?, self.arg_i64(&args[4])?], Ty::Array, span)));
            }
            "sci_ode_rk45" => {
                self.one_name(args, 5, span, "numerics.ode_rk45")?;
                let f = self.arg_fn_sig(&args[0], span, "numerics.ode_rk45", &[Ty::F64, Ty::F64], &Ty::F64, "def f(t: float, y: float) -> float")?;
                return Ok(Some(Self::builtin_call("sci_ode_rk45", vec![f, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?, self.arg_f64(&args[3])?, self.arg_f64(&args[4])?], Ty::Array, span)));
            }
            "sci_ode_sys_rk4" => {
                self.one_name(args, 5, span, "numerics.ode_sys_rk4")?;
                let f = self.arg_fn_sig(&args[0], span, "numerics.ode_sys_rk4", &[Ty::F64, Ty::Array], &Ty::Array, "def f(t: float, y: array) -> array")?;
                let y0 = self.arg_array(&args[1], span, "numerics.ode_sys_rk4")?;
                return Ok(Some(Self::builtin_call("sci_ode_sys_rk4", vec![f, y0, self.arg_f64(&args[2])?, self.arg_f64(&args[3])?, self.arg_i64(&args[4])?], Ty::Array, span)));
            }
            "sci_interp_linear" | "sci_interp_cubic" => {
                self.one_name(args, 3, span, name)?;
                let x = self.arg_array(&args[0], span, name)?;
                let y = self.arg_array(&args[1], span, name)?;
                let xn = self.arg_array(&args[2], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![x, y, xn], Ty::Array, span)));
            }
            "sci_polyfit" => {
                self.one_name(args, 3, span, "numerics.polyfit")?;
                let x = self.arg_array(&args[0], span, "numerics.polyfit")?;
                let y = self.arg_array(&args[1], span, "numerics.polyfit")?;
                return Ok(Some(Self::builtin_call("sci_polyfit", vec![x, y, self.arg_i64(&args[2])?], Ty::Array, span)));
            }
            "sci_brentq" | "sci_minimize_1d" => {
                self.one_name(args, 4, span, name)?;
                let f = self.arg_fn_sig(&args[0], span, name, &[Ty::F64], &Ty::F64, "def f(x: float) -> float")?;
                return Ok(Some(Self::builtin_call(name, vec![f, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?, self.arg_f64(&args[3])?], Ty::F64, span)));
            }
            "sci_newton" => {
                self.one_name(args, 3, span, "numerics.newton")?;
                let f = self.arg_fn_sig(&args[0], span, "numerics.newton", &[Ty::F64], &Ty::F64, "def f(x: float) -> float")?;
                return Ok(Some(Self::builtin_call("sci_newton", vec![f, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?], Ty::F64, span)));
            }
            "sci_minimize_nm" | "sci_minimize_bfgs" => {
                self.one_name(args, 4, span, name)?;
                let f = self.arg_fn_sig(&args[0], span, name, &[Ty::Array], &Ty::F64, "def f(x: array) -> float")?;
                let x0 = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![f, x0, self.arg_f64(&args[2])?, self.arg_i64(&args[3])?], Ty::Array, span)));
            }
            /* --- stats (Distributions & Hypothesis Tests) --- */
            "stats_norm_pdf" | "stats_norm_cdf" | "stats_norm_ppf" | "stats_f_cdf" => {
                self.one_name(args, 3, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_f64(&args[0])?, self.arg_f64(&args[1])?, self.arg_f64(&args[2])?], Ty::F64, span)));
            }
            "stats_t_pdf" | "stats_t_cdf" | "stats_t_ppf" | "stats_chi2_pdf" | "stats_chi2_cdf" | "stats_chi2_ppf" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_f64(&args[0])?, self.arg_f64(&args[1])?], Ty::F64, span)));
            }
            "stats_binom_pmf" | "stats_binom_cdf" => {
                self.one_name(args, 3, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_i64(&args[0])?, self.arg_i64(&args[1])?, self.arg_f64(&args[2])?], Ty::F64, span)));
            }
            "stats_poisson_pmf" | "stats_poisson_cdf" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_i64(&args[0])?, self.arg_f64(&args[1])?], Ty::F64, span)));
            }
            "stats_ttest_1samp" => {
                self.one_name(args, 2, span, "stats.ttest_1samp")?;
                let a = self.arg_array(&args[0], span, "stats.ttest_1samp")?;
                return Ok(Some(Self::builtin_call("stats_ttest_1samp", vec![a, self.arg_f64(&args[1])?], Ty::Map, span)));
            }
            "stats_chi2_contingency" => {
                self.one_name(args, 1, span, "stats.chi2_contingency")?;
                let m = self.arg_array(&args[0], span, "stats.chi2_contingency")?;
                return Ok(Some(Self::builtin_call("stats_chi2_contingency", vec![m], Ty::Map, span)));
            }
            "stats_ttest_ind" | "stats_ttest_rel" | "stats_chisquare"
            | "stats_anova" | "stats_pearsonr" | "stats_spearmanr" | "stats_mannwhitneyu" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Map, span)));
            }
            "value_predict" => {
                if !args.is_empty() {
                    let first = self.check_expr(&args[0], None)?;
                    if first.ty == Ty::Model {
                        self.one_name(args, 2, span, "predict")?;
                        let x = self.arg_array(&args[1], span, "predict")?;
                        return Ok(Some(Self::builtin_call("ml_predict", vec![first, x], Ty::Array, span)));
                    }
                }
                return self.check_builtin("csv_predict", args, span).map(Some);
            }
            "value_labels" => {
                if !args.is_empty() {
                    let first = self.check_expr(&args[0], None)?;
                    if first.ty == Ty::Model {
                        self.one_name(args, 1, span, "labels")?;
                        return Ok(Some(Self::builtin_call("ml_labels", vec![first], Ty::Array, span)));
                    }
                }
                return self.check_core_builtin("viz_labels", args, span);
            }
            "ml_linear_reg" | "ml_naive_bayes" | "ml_standard_scaler" | "ml_minmax_scaler" => {
                self.one_name(args, 0, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![], Ty::Model, span)));
            }
            "ml_ridge" => {
                if args.len() > 1 {
                    return Err(CompileError::new(span, "ml.ridge expects 0 or 1 argument (alpha)"));
                }
                let alpha = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Float(1.0), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[0])?
                };
                return Ok(Some(Self::builtin_call("ml_ridge", vec![alpha], Ty::Model, span)));
            }
            "ml_lasso" => {
                if args.len() > 2 {
                    return Err(CompileError::new(span, "ml.lasso expects 0 to 2 arguments (alpha, max_iter)"));
                }
                let alpha = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Float(0.1), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[0])?
                };
                let iters = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Int(1000), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[1])?
                };
                return Ok(Some(Self::builtin_call("ml_lasso", vec![alpha, iters], Ty::Model, span)));
            }
            "ml_logistic_reg" => {
                if args.len() > 3 {
                    return Err(CompileError::new(span, "ml.logistic_reg expects 0 to 3 arguments (lr, max_iter, l2)"));
                }
                let lr = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Float(0.1), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[0])?
                };
                let iters = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Int(500), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[1])?
                };
                let l2 = if args.len() < 3 {
                    ir::Expr { kind: ir::ExprKind::Float(0.01), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[2])?
                };
                return Ok(Some(Self::builtin_call("ml_logistic_reg", vec![lr, iters, l2], Ty::Model, span)));
            }
            "ml_tree_clf" | "ml_tree_reg" => {
                if args.len() > 2 {
                    return Err(CompileError::new(span, format!("{name} expects 0 to 2 arguments (max_depth, min_split)")));
                }
                let md = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Int(6), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[0])?
                };
                let ms = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Int(2), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[1])?
                };
                return Ok(Some(Self::builtin_call(name, vec![md, ms], Ty::Model, span)));
            }
            "ml_rf_clf" | "ml_rf_reg" => {
                if args.len() > 3 {
                    return Err(CompileError::new(span, format!("{name} expects 0 to 3 arguments (n_trees, max_depth, seed)")));
                }
                let nt = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Int(25), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[0])?
                };
                let md = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Int(6), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[1])?
                };
                let sd = if args.len() < 3 {
                    ir::Expr { kind: ir::ExprKind::Int(42), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[2])?
                };
                return Ok(Some(Self::builtin_call(name, vec![nt, md, sd], Ty::Model, span)));
            }
            "ml_gbdt_reg" | "ml_gbdt_clf" => {
                if args.len() > 3 {
                    return Err(CompileError::new(span, format!("{name} expects 0 to 3 arguments (n_estimators, lr, max_depth)")));
                }
                let ne = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Int(50), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[0])?
                };
                let lr = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Float(0.1), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[1])?
                };
                let md = if args.len() < 3 {
                    ir::Expr { kind: ir::ExprKind::Int(3), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[2])?
                };
                return Ok(Some(Self::builtin_call(name, vec![ne, lr, md], Ty::Model, span)));
            }
            "ml_knn_clf" | "ml_knn_reg" => {
                if args.len() > 1 {
                    return Err(CompileError::new(span, format!("{name} expects 0 or 1 argument (k)")));
                }
                let k = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Int(5), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[0])?
                };
                return Ok(Some(Self::builtin_call(name, vec![k], Ty::Model, span)));
            }
            "ml_svm_clf" => {
                if args.len() > 3 {
                    return Err(CompileError::new(span, "ml.svm_clf expects 0 to 3 arguments (C, lr, max_iter)"));
                }
                let c = if args.is_empty() {
                    ir::Expr { kind: ir::ExprKind::Float(1.0), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[0])?
                };
                let lr = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Float(0.01), ty: Ty::F64, span }
                } else {
                    self.arg_f64(&args[1])?
                };
                let iters = if args.len() < 3 {
                    ir::Expr { kind: ir::ExprKind::Int(1000), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[2])?
                };
                return Ok(Some(Self::builtin_call("ml_svm_clf", vec![c, lr, iters], Ty::Model, span)));
            }
            "ml_kmeans" => {
                if args.is_empty() || args.len() > 3 {
                    return Err(CompileError::new(span, "ml.kmeans expects 1 to 3 arguments (k, max_iter, seed)"));
                }
                let k = self.arg_i64(&args[0])?;
                let iters = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Int(100), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[1])?
                };
                let sd = if args.len() < 3 {
                    ir::Expr { kind: ir::ExprKind::Int(42), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[2])?
                };
                return Ok(Some(Self::builtin_call("ml_kmeans", vec![k, iters, sd], Ty::Model, span)));
            }
            "ml_dbscan" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "ml.dbscan expects 1 or 2 arguments (eps, min_pts)"));
                }
                let eps = self.arg_f64(&args[0])?;
                let mp = if args.len() < 2 {
                    ir::Expr { kind: ir::ExprKind::Int(5), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[1])?
                };
                return Ok(Some(Self::builtin_call("ml_dbscan", vec![eps, mp], Ty::Model, span)));
            }
            "ml_pca" => {
                self.one_name(args, 1, span, "ml.pca")?;
                return Ok(Some(Self::builtin_call("ml_pca", vec![self.arg_i64(&args[0])?], Ty::Model, span)));
            }
            "ml_load" => {
                self.one_name(args, 1, span, "ml.load")?;
                return Ok(Some(Self::builtin_call("ml_load", vec![self.arg_str(&args[0])?], Ty::Model, span)));
            }
            "ml_fit_any" => {
                if args.len() == 2 {
                    let m = self.arg_model(&args[0], span, "fit")?;
                    let x = self.arg_array(&args[1], span, "fit")?;
                    return Ok(Some(Self::builtin_call("ml_fit_x", vec![m, x], Ty::Void, span)));
                } else if args.len() == 3 {
                    let m = self.arg_model(&args[0], span, "fit")?;
                    let x = self.arg_array(&args[1], span, "fit")?;
                    let y = self.arg_array(&args[2], span, "fit")?;
                    return Ok(Some(Self::builtin_call("ml_fit", vec![m, x, y], Ty::Void, span)));
                }
                return Err(CompileError::new(span, "fit expects (X) or (X, y)"));
            }
            "ml_fit_x" => {
                self.one_name(args, 2, span, "fit_x")?;
                let m = self.arg_model(&args[0], span, "fit_x")?;
                let x = self.arg_array(&args[1], span, "fit_x")?;
                return Ok(Some(Self::builtin_call("ml_fit_x", vec![m, x], Ty::Void, span)));
            }
            "ml_fit" => {
                self.one_name(args, 3, span, "fit")?;
                let m = self.arg_model(&args[0], span, "fit")?;
                let x = self.arg_array(&args[1], span, "fit")?;
                let y = self.arg_array(&args[2], span, "fit")?;
                return Ok(Some(Self::builtin_call("ml_fit", vec![m, x, y], Ty::Void, span)));
            }
            "ml_predict" | "ml_predict_proba" | "ml_fit_predict" | "ml_transform" | "ml_inverse_transform" => {
                self.one_name(args, 2, span, name)?;
                let m = self.arg_model(&args[0], span, name)?;
                let x = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![m, x], Ty::Array, span)));
            }
            "ml_score" => {
                self.one_name(args, 3, span, "score")?;
                let m = self.arg_model(&args[0], span, "score")?;
                let x = self.arg_array(&args[1], span, "score")?;
                let y = self.arg_array(&args[2], span, "score")?;
                return Ok(Some(Self::builtin_call("ml_score", vec![m, x, y], Ty::F64, span)));
            }
            "ml_weights" | "ml_feature_importances" | "ml_centers" | "ml_labels"
            | "ml_components" | "ml_explained_variance_ratio" => {
                self.one_name(args, 1, span, name)?;
                let m = self.arg_model(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![m], Ty::Array, span)));
            }
            "ml_intercept" | "ml_inertia" => {
                self.one_name(args, 1, span, name)?;
                let m = self.arg_model(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![m], Ty::F64, span)));
            }
            "ml_summary" => {
                self.one_name(args, 1, span, "summary")?;
                let m = self.arg_model(&args[0], span, "summary")?;
                return Ok(Some(Self::builtin_call("ml_summary", vec![m], text, span)));
            }
            "ml_save" => {
                self.one_name(args, 2, span, "save")?;
                let m = self.arg_model(&args[0], span, "save")?;
                return Ok(Some(Self::builtin_call("ml_save", vec![m, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "ml_free" => {
                self.one_name(args, 1, span, "free")?;
                let m = self.arg_model(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("ml_free", vec![m], Ty::Void, span)));
            }
            "ml_accuracy" | "ml_precision" | "ml_recall" | "ml_f1" | "ml_roc_auc"
            | "ml_mse" | "ml_rmse" | "ml_mae" | "ml_r2" | "ml_silhouette" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::F64, span)));
            }
            "ml_roc_curve" | "ml_confusion_matrix" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Array, span)));
            }
            "ml_classification_report" => {
                self.one_name(args, 2, span, "ml.classification_report")?;
                let a = self.arg_array(&args[0], span, "ml.classification_report")?;
                let b = self.arg_array(&args[1], span, "ml.classification_report")?;
                return Ok(Some(Self::builtin_call("ml_classification_report", vec![a, b], Ty::Map, span)));
            }
            "ml_split_mask" => {
                if args.len() < 2 || args.len() > 3 {
                    return Err(CompileError::new(span, "ml.split_mask expects 2 or 3 arguments (n, test_ratio, seed)"));
                }
                let n = self.arg_i64(&args[0])?;
                let tr = self.arg_f64(&args[1])?;
                let sd = if args.len() < 3 {
                    ir::Expr { kind: ir::ExprKind::Int(42), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[2])?
                };
                return Ok(Some(Self::builtin_call("ml_split_mask", vec![n, tr, sd], Ty::Array, span)));
            }
            "ml_take_rows" => {
                self.one_name(args, 3, span, "ml.take_rows")?;
                let a = self.arg_array(&args[0], span, "ml.take_rows")?;
                let mask = self.arg_array(&args[1], span, "ml.take_rows")?;
                let flag = self.arg_i64(&args[2])?;
                return Ok(Some(Self::builtin_call("ml_take_rows", vec![a, mask, flag], Ty::Array, span)));
            }
            "ml_cross_val_score" => {
                if args.len() < 4 || args.len() > 5 {
                    return Err(CompileError::new(span, "ml.cross_val_score expects 4 or 5 arguments (model, X, y, k_folds, seed)"));
                }
                let m = self.arg_model(&args[0], span, "ml.cross_val_score")?;
                let x = self.arg_array(&args[1], span, "ml.cross_val_score")?;
                let y = self.arg_array(&args[2], span, "ml.cross_val_score")?;
                let kf = self.arg_i64(&args[3])?;
                let sd = if args.len() < 5 {
                    ir::Expr { kind: ir::ExprKind::Int(42), ty: Ty::I64, span }
                } else {
                    self.arg_i64(&args[4])?
                };
                return Ok(Some(Self::builtin_call("ml_cross_val_score", vec![m, x, y, kf, sd], Ty::Array, span)));
            }
            /* --- Step 9 Polymorphic Dispatchers --- */
            "value_histogram" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Image {
                        return self.check_core_builtin("img_histogram", args, span);
                    }
                }
                return self.check_builtin("csv_histogram", args, span).map(Some);
            }
            "value_save_png" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Image {
                        return self.check_core_builtin("img_save_png", args, span);
                    }
                }
                return self.check_core_builtin("viz_save_png", args, span);
            }
            "value_ndim" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_ndim", args, span);
                    }
                }
                return self.check_core_builtin("nd_ndim", args, span);
            }
            "value_shape" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_shape", args, span);
                    }
                }
                return self.check_core_builtin("nd_shape", args, span);
            }
            "value_at2" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_get2", args, span);
                    }
                }
                return self.check_core_builtin("nd_at2", args, span);
            }
            "value_set2" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_set2", args, span);
                    }
                }
                return self.check_core_builtin("nd_set2", args, span);
            }
            "value_reshape" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_reshape", args, span);
                    }
                }
                return self.check_core_builtin("nd_reshape", args, span);
            }
            "value_add" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Tensor => return self.check_core_builtin("tensor_add", args, span),
                        Ty::Layer => return self.check_core_builtin("layer_add", args, span),
                        Ty::Optim => {
                            self.one_name(args, 2, span, "add")?;
                            let o = self.arg_optim(&args[0], span, "add")?;
                            let item = self.check_expr(&args[1], None)?;
                            return match item.ty {
                                Ty::Layer => Ok(Some(Self::builtin_call("optim_add_layer", vec![o, item], Ty::Void, span))),
                                Ty::Tensor => Ok(Some(Self::builtin_call("optim_add_tensor", vec![o, item], Ty::Void, span))),
                                _ => Err(CompileError::new(span, "optimizer.add expects a layer or tensor")),
                            };
                        }
                        Ty::VecIndex => return self.check_core_builtin("vidx_add", args, span),
                        _ => {}
                    }
                }
                return self.check_core_builtin("nd_add", args, span);
            }
            "value_sub" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_sub", args, span);
                    }
                }
                return self.check_core_builtin("nd_sub", args, span);
            }
            "value_mul" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_mul", args, span);
                    }
                }
                return self.check_core_builtin("nd_mul", args, span);
            }
            "value_div" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_div", args, span);
                    }
                }
                return self.check_core_builtin("nd_div", args, span);
            }
            "value_neg" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_neg", args, span);
                    }
                }
                return self.check_core_builtin("nd_neg", args, span);
            }
            "value_sum_axis" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_sum_axis", args, span);
                    }
                }
                return self.check_core_builtin("nd_sum_axis", args, span);
            }
            "value_mean_axis" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_mean_axis", args, span);
                    }
                }
                return self.check_core_builtin("nd_mean_axis", args, span);
            }
            "value_matmul" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Tensor {
                        return self.check_core_builtin("tensor_matmul", args, span);
                    }
                }
                return self.check_core_builtin("nd_matmul", args, span);
            }
            "value_fit" => {
                if let Some(a0) = args.first() {
                    if self.check_expr(a0, None)?.ty == Ty::Vocab {
                        return self.check_core_builtin("vocab_fit", args, span);
                    }
                }
                return self.check_core_builtin("ml_fit_any", args, span);
            }
            "value_summary" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Layer => return self.check_core_builtin("layer_summary", args, span),
                        Ty::Image => return self.check_core_builtin("img_summary", args, span),
                        Ty::Dag => return self.check_core_builtin("dag_summary", args, span),
                        _ => {}
                    }
                }
                return self.check_core_builtin("ml_summary", args, span);
            }
            "value_save" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Layer => return self.check_core_builtin("layer_save", args, span),
                        Ty::VecIndex => return self.check_core_builtin("vidx_save", args, span),
                        _ => {}
                    }
                }
                return self.check_core_builtin("ml_save", args, span);
            }
            "value_zero_grad" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Optim => return self.check_core_builtin("optim_zero_grad", args, span),
                        Ty::Tensor => return self.check_core_builtin("tensor_zero_grad", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "zero_grad expects an optimizer or tensor"));
            }
            "value_to_ndarray" => {
                if let Some(a0) = args.first() {
                    match self.check_expr(a0, None)?.ty {
                        Ty::Image => return self.check_core_builtin("img_to_ndarray", args, span),
                        Ty::Tensor => return self.check_core_builtin("tensor_to_ndarray", args, span),
                        _ => {}
                    }
                }
                return Err(CompileError::new(span, "to_array expects a tensor or image"));
            }
            /* --- Deep Learning & Autograd (`neural.*`, `tensor`, `layer`, `optimizer`) --- */
            "nn_seed" => {
                self.one_name(args, 1, span, "neural.seed")?;
                return Ok(Some(Self::builtin_call("nn_seed", vec![self.arg_i64(&args[0])?], Ty::Void, span)));
            }
            "nn_gpu_available" => {
                self.one_name(args, 0, span, "neural.gpu_available")?;
                return Ok(Some(Self::builtin_call("nn_gpu_available", vec![], Ty::Bool, span)));
            }
            "nn_use_gpu" => {
                self.one_name(args, 1, span, "neural.use_gpu")?;
                return Ok(Some(Self::builtin_call("nn_use_gpu", vec![self.arg_bool(&args[0], span, "neural.use_gpu")?], Ty::Bool, span)));
            }
            "nn_device" => {
                self.one_name(args, 0, span, "neural.device")?;
                return Ok(Some(Self::builtin_call("nn_device", vec![], text, span)));
            }
            "nn_set_grad" => {
                self.one_name(args, 1, span, "neural.set_grad")?;
                return Ok(Some(Self::builtin_call("nn_set_grad", vec![self.arg_bool(&args[0], span, "neural.set_grad")?], Ty::Void, span)));
            }
            "nn_clear_graph" => {
                self.one_name(args, 0, span, "neural.clear_graph")?;
                return Ok(Some(Self::builtin_call("nn_clear_graph", vec![], Ty::Void, span)));
            }
            "nn_tensor" | "nn_zeros" | "nn_ones" | "nn_rand" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, format!("{name} expects 1 or 2 arguments (spec, requires_grad)")));
                }
                let s = self.arg_str(&args[0])?;
                let rg = if args.len() == 2 {
                    self.arg_bool(&args[1], span, name)?
                } else {
                    ir::Expr { kind: ir::ExprKind::Bool(false), ty: Ty::Bool, span }
                };
                return Ok(Some(Self::builtin_call(name, vec![s, rg], Ty::Tensor, span)));
            }
            "nn_from_ndarray" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "neural.from_array expects 1 or 2 arguments (arr, requires_grad)"));
                }
                let a = self.arg_array(&args[0], span, "neural.from_array")?;
                let rg = if args.len() == 2 {
                    self.arg_bool(&args[1], span, "neural.from_array")?
                } else {
                    ir::Expr { kind: ir::ExprKind::Bool(false), ty: Ty::Bool, span }
                };
                return Ok(Some(Self::builtin_call("nn_from_ndarray", vec![a, rg], Ty::Tensor, span)));
            }
            "nn_randn" => {
                if args.is_empty() || args.len() > 3 {
                    return Err(CompileError::new(span, "neural.randn expects 1 to 3 arguments (shape[, scale, requires_grad])"));
                }
                let sh = self.arg_str(&args[0])?;
                let (sc, rg) = if args.len() == 1 {
                    (
                        ir::Expr { kind: ir::ExprKind::Float(1.0), ty: Ty::F64, span },
                        ir::Expr { kind: ir::ExprKind::Bool(false), ty: Ty::Bool, span },
                    )
                } else if args.len() == 2 {
                    let probe = self.check_expr(&args[1], None)?;
                    if probe.ty == Ty::Bool {
                        (ir::Expr { kind: ir::ExprKind::Float(1.0), ty: Ty::F64, span }, probe)
                    } else {
                        (self.arg_f64(&args[1])?, ir::Expr { kind: ir::ExprKind::Bool(false), ty: Ty::Bool, span })
                    }
                } else {
                    (self.arg_f64(&args[1])?, self.arg_bool(&args[2], span, "neural.randn")?)
                };
                return Ok(Some(Self::builtin_call("nn_randn", vec![sh, sc, rg], Ty::Tensor, span)));
            }
            "nn_mse_loss" | "nn_mae_loss" | "nn_bce_loss" | "nn_cross_entropy" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_tensor(&args[0], span, name)?;
                let b = self.arg_tensor(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Tensor, span)));
            }
            "tensor_backward" | "tensor_zero_grad" | "tensor_free" => {
                self.one_name(args, 1, span, name)?;
                let t = self.arg_tensor(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t], Ty::Void, span)));
            }
            "tensor_item" => {
                self.one_name(args, 1, span, "item")?;
                let t = self.arg_tensor(&args[0], span, "item")?;
                return Ok(Some(Self::builtin_call("tensor_item", vec![t], Ty::F64, span)));
            }
            "tensor_ndim" | "tensor_size" | "tensor_len" => {
                self.one_name(args, 1, span, name)?;
                let t = self.arg_tensor(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t], Ty::I64, span)));
            }
            "tensor_shape" | "tensor_text" => {
                self.one_name(args, 1, span, name)?;
                let t = self.arg_tensor(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t], text, span)));
            }
            "tensor_grad" | "tensor_to_ndarray" => {
                self.one_name(args, 1, span, name)?;
                let t = self.arg_tensor(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t], Ty::Array, span)));
            }
            "tensor_get" => {
                self.one_name(args, 2, span, "get")?;
                let t = self.arg_tensor(&args[0], span, "get")?;
                return Ok(Some(Self::builtin_call("tensor_get", vec![t, self.arg_i64(&args[1])?], Ty::F64, span)));
            }
            "tensor_get2" => {
                self.one_name(args, 3, span, "at")?;
                let t = self.arg_tensor(&args[0], span, "at")?;
                return Ok(Some(Self::builtin_call("tensor_get2", vec![t, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?], Ty::F64, span)));
            }
            "tensor_set" => {
                self.one_name(args, 3, span, "set")?;
                let t = self.arg_tensor(&args[0], span, "set")?;
                return Ok(Some(Self::builtin_call("tensor_set", vec![t, self.arg_i64(&args[1])?, self.arg_f64(&args[2])?], Ty::Void, span)));
            }
            "tensor_set2" => {
                self.one_name(args, 4, span, "set2")?;
                let t = self.arg_tensor(&args[0], span, "set2")?;
                return Ok(Some(Self::builtin_call("tensor_set2", vec![t, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_f64(&args[3])?], Ty::Void, span)));
            }
            "tensor_detach" | "tensor_neg" | "tensor_transpose" | "tensor_sum" | "tensor_mean"
            | "tensor_exp" | "tensor_log" | "tensor_sqrt" | "tensor_abs"
            | "tensor_relu" | "tensor_sigmoid" | "tensor_tanh" | "tensor_gelu" | "tensor_silu"
            | "tensor_softmax" | "tensor_log_softmax" => {
                self.one_name(args, 1, span, name)?;
                let t = self.arg_tensor(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t], Ty::Tensor, span)));
            }
            "tensor_leaky_relu" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "leaky_relu expects 0 or 1 argument (alpha)"));
                }
                let t = self.arg_tensor(&args[0], span, "leaky_relu")?;
                let alpha = if args.len() == 2 {
                    self.arg_f64(&args[1])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Float(0.01), ty: Ty::F64, span }
                };
                return Ok(Some(Self::builtin_call("tensor_leaky_relu", vec![t, alpha], Ty::Tensor, span)));
            }
            "tensor_add" | "tensor_sub" | "tensor_mul" | "tensor_div" | "tensor_matmul" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_tensor(&args[0], span, name)?;
                let b = self.arg_tensor(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::Tensor, span)));
            }
            "tensor_reshape" => {
                self.one_name(args, 2, span, "reshape")?;
                let t = self.arg_tensor(&args[0], span, "reshape")?;
                return Ok(Some(Self::builtin_call("tensor_reshape", vec![t, self.arg_str(&args[1])?], Ty::Tensor, span)));
            }
            "tensor_sum_axis" | "tensor_mean_axis" => {
                self.one_name(args, 2, span, name)?;
                let t = self.arg_tensor(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t, self.arg_i64(&args[1])?], Ty::Tensor, span)));
            }
            "tensor_pow" => {
                self.one_name(args, 2, span, "pow")?;
                let t = self.arg_tensor(&args[0], span, "pow")?;
                return Ok(Some(Self::builtin_call("tensor_pow", vec![t, self.arg_f64(&args[1])?], Ty::Tensor, span)));
            }
            "nn_linear" | "nn_rnn" | "nn_rnn_last" | "nn_embedding" => {
                self.one_name(args, 2, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_i64(&args[0])?, self.arg_i64(&args[1])?], Ty::Layer, span)));
            }
            "nn_conv2d" => {
                if args.len() < 3 || args.len() > 5 {
                    return Err(CompileError::new(span, "neural.conv2d expects 3 to 5 arguments (in_ch, out_ch, kernel[, stride, padding])"));
                }
                let ic = self.arg_i64(&args[0])?;
                let oc = self.arg_i64(&args[1])?;
                let ks = self.arg_i64(&args[2])?;
                let st = if args.len() >= 4 { self.arg_i64(&args[3])? } else { ir::Expr { kind: ir::ExprKind::Int(1), ty: Ty::I64, span } };
                let pd = if args.len() >= 5 { self.arg_i64(&args[4])? } else { ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("nn_conv2d", vec![ic, oc, ks, st, pd], Ty::Layer, span)));
            }
            "nn_maxpool2d" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "neural.maxpool2d expects 1 or 2 arguments (kernel[, stride])"));
                }
                let ks = self.arg_i64(&args[0])?;
                let st = if args.len() == 2 { self.arg_i64(&args[1])? } else { ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("nn_maxpool2d", vec![ks, st], Ty::Layer, span)));
            }
            "nn_attention" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "neural.attention expects 1 or 2 arguments (d_model[, n_heads])"));
                }
                let dm = self.arg_i64(&args[0])?;
                let nh = if args.len() == 2 { self.arg_i64(&args[1])? } else { ir::Expr { kind: ir::ExprKind::Int(1), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("nn_attention", vec![dm, nh], Ty::Layer, span)));
            }
            "nn_layernorm" => {
                self.one_name(args, 1, span, "neural.layernorm")?;
                return Ok(Some(Self::builtin_call("nn_layernorm", vec![self.arg_i64(&args[0])?], Ty::Layer, span)));
            }
            "nn_dropout" => {
                if args.len() > 1 {
                    return Err(CompileError::new(span, "neural.dropout expects 0 or 1 argument (p)"));
                }
                let p = if args.is_empty() { ir::Expr { kind: ir::ExprKind::Float(0.5), ty: Ty::F64, span } } else { self.arg_f64(&args[0])? };
                return Ok(Some(Self::builtin_call("nn_dropout", vec![p], Ty::Layer, span)));
            }
            "nn_flatten" | "nn_act_relu" | "nn_act_gelu" | "nn_act_tanh" | "nn_act_sigmoid" | "nn_sequential" => {
                self.one_name(args, 0, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![], Ty::Layer, span)));
            }
            "layer_add" => {
                self.one_name(args, 2, span, "add")?;
                let seq = self.arg_layer(&args[0], span, "add")?;
                let ch = self.arg_layer(&args[1], span, "add")?;
                return Ok(Some(Self::builtin_call("layer_add", vec![seq, ch], Ty::Void, span)));
            }
            "layer_train" => {
                self.one_name(args, 2, span, "train")?;
                let l = self.arg_layer(&args[0], span, "train")?;
                return Ok(Some(Self::builtin_call("layer_train", vec![l, self.arg_bool(&args[1], span, "train")?], Ty::Void, span)));
            }
            "layer_forward" => {
                self.one_name(args, 2, span, "forward")?;
                let l = self.arg_layer(&args[0], span, "forward")?;
                let x = self.arg_tensor(&args[1], span, "forward")?;
                return Ok(Some(Self::builtin_call("layer_forward", vec![l, x], Ty::Tensor, span)));
            }
            "layer_weight" | "layer_bias" => {
                self.one_name(args, 1, span, name)?;
                let l = self.arg_layer(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![l], Ty::Tensor, span)));
            }
            "layer_param_count" => {
                self.one_name(args, 1, span, "param_count")?;
                let l = self.arg_layer(&args[0], span, "param_count")?;
                return Ok(Some(Self::builtin_call("layer_param_count", vec![l], Ty::I64, span)));
            }
            "layer_summary" => {
                self.one_name(args, 1, span, "summary")?;
                let l = self.arg_layer(&args[0], span, "summary")?;
                return Ok(Some(Self::builtin_call("layer_summary", vec![l], text, span)));
            }
            "layer_save" | "layer_load" => {
                self.one_name(args, 2, span, name)?;
                let l = self.arg_layer(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![l, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "layer_free" => {
                self.one_name(args, 1, span, "free")?;
                let l = self.arg_layer(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("layer_free", vec![l], Ty::Void, span)));
            }
            "nn_sgd" => {
                if args.len() > 3 {
                    return Err(CompileError::new(span, "neural.sgd expects 0 to 3 arguments (lr[, momentum, weight_decay])"));
                }
                let lr = if args.is_empty() { ir::Expr { kind: ir::ExprKind::Float(0.01), ty: Ty::F64, span } } else { self.arg_f64(&args[0])? };
                let mom = if args.len() < 2 { ir::Expr { kind: ir::ExprKind::Float(0.0), ty: Ty::F64, span } } else { self.arg_f64(&args[1])? };
                let wd = if args.len() < 3 { ir::Expr { kind: ir::ExprKind::Float(0.0), ty: Ty::F64, span } } else { self.arg_f64(&args[2])? };
                return Ok(Some(Self::builtin_call("nn_sgd", vec![lr, mom, wd], Ty::Optim, span)));
            }
            "nn_adam" => {
                if args.len() > 4 {
                    return Err(CompileError::new(span, "neural.adam expects 0 to 4 arguments (lr[, beta1, beta2, weight_decay])"));
                }
                let lr = if args.is_empty() { ir::Expr { kind: ir::ExprKind::Float(0.001), ty: Ty::F64, span } } else { self.arg_f64(&args[0])? };
                let b1 = if args.len() < 2 { ir::Expr { kind: ir::ExprKind::Float(0.9), ty: Ty::F64, span } } else { self.arg_f64(&args[1])? };
                let b2 = if args.len() < 3 { ir::Expr { kind: ir::ExprKind::Float(0.999), ty: Ty::F64, span } } else { self.arg_f64(&args[2])? };
                let wd = if args.len() < 4 { ir::Expr { kind: ir::ExprKind::Float(0.0), ty: Ty::F64, span } } else { self.arg_f64(&args[3])? };
                return Ok(Some(Self::builtin_call("nn_adam", vec![lr, b1, b2, wd], Ty::Optim, span)));
            }
            "optim_add_tensor" => {
                self.one_name(args, 2, span, "add_tensor")?;
                let o = self.arg_optim(&args[0], span, "add_tensor")?;
                let t = self.arg_tensor(&args[1], span, "add_tensor")?;
                return Ok(Some(Self::builtin_call("optim_add_tensor", vec![o, t], Ty::Void, span)));
            }
            "optim_zero_grad" | "optim_step" | "optim_free" => {
                self.one_name(args, 1, span, name)?;
                let o = self.arg_optim(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![o], Ty::Void, span)));
            }
            "optim_clip_grad" | "optim_set_lr" => {
                self.one_name(args, 2, span, name)?;
                let o = self.arg_optim(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![o, self.arg_f64(&args[1])?], Ty::Void, span)));
            }
            /* --- NLP, Vocabulary, TF-IDF, BM25 & Vector Index (`nlp.*`) --- */
            "nlp_tokenize" => {
                self.one_name(args, 1, span, "nlp.tokenize")?;
                return Ok(Some(Self::builtin_call("nlp_tokenize", vec![self.arg_str(&args[0])?], Ty::List, span)));
            }
            "nlp_ngrams" => {
                self.one_name(args, 2, span, "nlp.ngrams")?;
                let lst = self.arg_list(&args[0], span, "nlp.ngrams")?;
                return Ok(Some(Self::builtin_call("nlp_ngrams", vec![lst, self.arg_i64(&args[1])?], Ty::List, span)));
            }
            "nlp_word_freq" => {
                self.one_name(args, 1, span, "nlp.word_freq")?;
                return Ok(Some(Self::builtin_call("nlp_word_freq", vec![self.arg_str(&args[0])?], Ty::Map, span)));
            }
            "nlp_dot_sim" | "nlp_cosine_sim" | "nlp_l2_dist" => {
                self.one_name(args, 2, span, name)?;
                let a = self.arg_array(&args[0], span, name)?;
                let b = self.arg_array(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![a, b], Ty::F64, span)));
            }
            "nlp_bm25_search" => {
                if args.len() < 2 || args.len() > 3 {
                    return Err(CompileError::new(span, "nlp.bm25_search expects 2 or 3 arguments (docs, query[, top_k])"));
                }
                let docs = self.arg_list(&args[0], span, "nlp.bm25_search")?;
                let q = self.arg_str(&args[1])?;
                let k = if args.len() == 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(5), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("nlp_bm25_search", vec![docs, q, k], Ty::Table, span)));
            }
            "nlp_vocab_new" => {
                self.one_name(args, 0, span, "nlp.vocab")?;
                return Ok(Some(Self::builtin_call("nlp_vocab_new", vec![], Ty::Vocab, span)));
            }
            "vocab_fit" => {
                if args.len() < 2 || args.len() > 3 {
                    return Err(CompileError::new(span, "vocab.fit expects 1 or 2 arguments (docs[, max_vocab])"));
                }
                let v = self.arg_vocab(&args[0], span, "fit")?;
                let docs = self.arg_list(&args[1], span, "fit")?;
                let mv = if args.len() == 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("vocab_fit", vec![v, docs, mv], Ty::Void, span)));
            }
            "vocab_size" => {
                self.one_name(args, 1, span, "size")?;
                let v = self.arg_vocab(&args[0], span, "size")?;
                return Ok(Some(Self::builtin_call("vocab_size", vec![v], Ty::I64, span)));
            }
            "vocab_encode" | "vocab_tfidf_query" => {
                self.one_name(args, 2, span, name)?;
                let v = self.arg_vocab(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![v, self.arg_str(&args[1])?], Ty::Array, span)));
            }
            "vocab_decode" => {
                self.one_name(args, 2, span, "decode")?;
                let v = self.arg_vocab(&args[0], span, "decode")?;
                let ids = self.arg_array(&args[1], span, "decode")?;
                return Ok(Some(Self::builtin_call("vocab_decode", vec![v, ids], text, span)));
            }
            "vocab_tfidf" => {
                self.one_name(args, 2, span, "tfidf")?;
                let v = self.arg_vocab(&args[0], span, "tfidf")?;
                let docs = self.arg_list(&args[1], span, "tfidf")?;
                return Ok(Some(Self::builtin_call("vocab_tfidf", vec![v, docs], Ty::Array, span)));
            }
            "vocab_embed" => {
                if args.len() < 2 || args.len() > 3 {
                    return Err(CompileError::new(span, "vocab.embed expects 1 or 2 arguments (text[, dim])"));
                }
                let v = self.arg_vocab(&args[0], span, "embed")?;
                let s = self.arg_str(&args[1])?;
                let d = if args.len() == 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(64), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("vocab_embed", vec![v, s, d], Ty::Array, span)));
            }
            "vocab_free" => {
                self.one_name(args, 1, span, "free")?;
                let v = self.arg_vocab(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("vocab_free", vec![v], Ty::Void, span)));
            }
            "nlp_index_new" => {
                self.one_name(args, 1, span, "nlp.index")?;
                return Ok(Some(Self::builtin_call("nlp_index_new", vec![self.arg_i64(&args[0])?], Ty::VecIndex, span)));
            }
            "nlp_load_index" => {
                self.one_name(args, 1, span, "nlp.load_index")?;
                return Ok(Some(Self::builtin_call("nlp_load_index", vec![self.arg_str(&args[0])?], Ty::VecIndex, span)));
            }
            "vidx_add" => {
                self.one_name(args, 3, span, "add")?;
                let idx = self.arg_vidx(&args[0], span, "add")?;
                let lb = self.arg_str(&args[1])?;
                let vec = self.arg_array(&args[2], span, "add")?;
                return Ok(Some(Self::builtin_call("vidx_add", vec![idx, lb, vec], Ty::Void, span)));
            }
            "vidx_len" => {
                self.one_name(args, 1, span, "len")?;
                let idx = self.arg_vidx(&args[0], span, "len")?;
                return Ok(Some(Self::builtin_call("vidx_len", vec![idx], Ty::I64, span)));
            }
            "vidx_search" | "vidx_search_l2" => {
                if args.len() < 2 || args.len() > 3 {
                    return Err(CompileError::new(span, format!("{name} expects 1 or 2 arguments (query[, top_k])")));
                }
                let idx = self.arg_vidx(&args[0], span, name)?;
                let q = self.arg_array(&args[1], span, name)?;
                let k = if args.len() == 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(5), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call(name, vec![idx, q, k], Ty::Table, span)));
            }
            "vidx_save" => {
                self.one_name(args, 2, span, "save")?;
                let idx = self.arg_vidx(&args[0], span, "save")?;
                return Ok(Some(Self::builtin_call("vidx_save", vec![idx, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "vidx_free" => {
                self.one_name(args, 1, span, "free")?;
                let idx = self.arg_vidx(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("vidx_free", vec![idx], Ty::Void, span)));
            }
            /* --- Image Processing (`img.*`, `image`) --- */
            "img_new" => {
                if args.len() < 2 || args.len() > 6 {
                    return Err(CompileError::new(span, "img.new expects 2 to 6 arguments (w, h[, r, g, b, a])"));
                }
                let w = self.arg_i64(&args[0])?;
                let h = self.arg_i64(&args[1])?;
                let r = if args.len() >= 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span } };
                let g = if args.len() >= 4 { self.arg_i64(&args[3])? } else { ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span } };
                let b = if args.len() >= 5 { self.arg_i64(&args[4])? } else { ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span } };
                let a = if args.len() >= 6 { self.arg_i64(&args[5])? } else { ir::Expr { kind: ir::ExprKind::Int(255), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("img_new", vec![w, h, r, g, b, a], Ty::Image, span)));
            }
            "img_load" => {
                self.one_name(args, 1, span, "img.load")?;
                return Ok(Some(Self::builtin_call("img_load", vec![self.arg_str(&args[0])?], Ty::Image, span)));
            }
            "img_from_ndarray" => {
                self.one_name(args, 1, span, "img.from_array")?;
                let a = self.arg_array(&args[0], span, "img.from_array")?;
                return Ok(Some(Self::builtin_call("img_from_ndarray", vec![a], Ty::Image, span)));
            }
            "img_save_png" | "img_save_ppm" => {
                self.one_name(args, 2, span, name)?;
                let im = self.arg_img(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![im, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "img_width" | "img_height" => {
                self.one_name(args, 1, span, name)?;
                let im = self.arg_img(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![im], Ty::I64, span)));
            }
            "img_get_pixel" => {
                self.one_name(args, 3, span, "get_pixel")?;
                let im = self.arg_img(&args[0], span, "get_pixel")?;
                return Ok(Some(Self::builtin_call("img_get_pixel", vec![im, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?], Ty::List, span)));
            }
            "img_set_pixel" => {
                if args.len() < 6 || args.len() > 7 {
                    return Err(CompileError::new(span, "set_pixel expects (x, y, r, g, b[, a])"));
                }
                let im = self.arg_img(&args[0], span, "set_pixel")?;
                let a = if args.len() == 7 { self.arg_i64(&args[6])? } else { ir::Expr { kind: ir::ExprKind::Int(255), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("img_set_pixel", vec![im, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_i64(&args[3])?, self.arg_i64(&args[4])?, self.arg_i64(&args[5])?, a], Ty::Void, span)));
            }
            "img_fill_rect" => {
                if args.len() < 8 || args.len() > 9 {
                    return Err(CompileError::new(span, "fill_rect expects (x, y, w, h, r, g, b[, a])"));
                }
                let im = self.arg_img(&args[0], span, "fill_rect")?;
                let a = if args.len() == 9 { self.arg_i64(&args[8])? } else { ir::Expr { kind: ir::ExprKind::Int(255), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("img_fill_rect", vec![im, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_i64(&args[3])?, self.arg_i64(&args[4])?, self.arg_i64(&args[5])?, self.arg_i64(&args[6])?, self.arg_i64(&args[7])?, a], Ty::Void, span)));
            }
            "img_draw_circle" => {
                if args.len() < 7 || args.len() > 8 {
                    return Err(CompileError::new(span, "draw_circle expects (cx, cy, rad, r, g, b[, a])"));
                }
                let im = self.arg_img(&args[0], span, "draw_circle")?;
                let a = if args.len() == 8 { self.arg_i64(&args[7])? } else { ir::Expr { kind: ir::ExprKind::Int(255), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("img_draw_circle", vec![im, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_i64(&args[3])?, self.arg_i64(&args[4])?, self.arg_i64(&args[5])?, self.arg_i64(&args[6])?, a], Ty::Void, span)));
            }
            "img_to_ndarray" | "img_histogram" => {
                self.one_name(args, 1, span, name)?;
                let im = self.arg_img(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![im], Ty::Array, span)));
            }
            "img_to_tensor" | "img_to_gray_tensor" => {
                self.one_name(args, 1, span, name)?;
                let im = self.arg_img(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![im], Ty::Tensor, span)));
            }
            "img_resize" => {
                self.one_name(args, 3, span, "resize")?;
                let im = self.arg_img(&args[0], span, "resize")?;
                return Ok(Some(Self::builtin_call("img_resize", vec![im, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?], Ty::Image, span)));
            }
            "img_crop" => {
                self.one_name(args, 5, span, "crop")?;
                let im = self.arg_img(&args[0], span, "crop")?;
                return Ok(Some(Self::builtin_call("img_crop", vec![im, self.arg_i64(&args[1])?, self.arg_i64(&args[2])?, self.arg_i64(&args[3])?, self.arg_i64(&args[4])?], Ty::Image, span)));
            }
            "img_flip_h" | "img_flip_v" | "img_rotate90" | "img_grayscale" | "img_invert" | "img_sharpen" | "img_edges" => {
                self.one_name(args, 1, span, name)?;
                let im = self.arg_img(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![im], Ty::Image, span)));
            }
            "img_brightness" | "img_contrast" => {
                self.one_name(args, 2, span, name)?;
                let im = self.arg_img(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![im, self.arg_f64(&args[1])?], Ty::Image, span)));
            }
            "img_threshold" => {
                self.one_name(args, 2, span, "threshold")?;
                let im = self.arg_img(&args[0], span, "threshold")?;
                return Ok(Some(Self::builtin_call("img_threshold", vec![im, self.arg_i64(&args[1])?], Ty::Image, span)));
            }
            "img_blur" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "blur expects 0 or 1 argument (radius)"));
                }
                let im = self.arg_img(&args[0], span, "blur")?;
                let rad = if args.len() == 2 { self.arg_i64(&args[1])? } else { ir::Expr { kind: ir::ExprKind::Int(1), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("img_blur", vec![im, rad], Ty::Image, span)));
            }
            "img_convolve" => {
                self.one_name(args, 2, span, "convolve")?;
                let im = self.arg_img(&args[0], span, "convolve")?;
                let ker = self.arg_array(&args[1], span, "convolve")?;
                return Ok(Some(Self::builtin_call("img_convolve", vec![im, ker], Ty::Image, span)));
            }
            "img_summary" => {
                self.one_name(args, 1, span, "summary")?;
                let im = self.arg_img(&args[0], span, "summary")?;
                return Ok(Some(Self::builtin_call("img_summary", vec![im], text, span)));
            }
            "img_free" => {
                self.one_name(args, 1, span, "free")?;
                let im = self.arg_img(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("img_free", vec![im], Ty::Void, span)));
            }
            /* Step 10: ETL, Schema Validation, Dedup, CDC & Native Parquet */
            "etl_validate" | "etl_valid_rows" | "etl_invalid_rows" => {
                self.one_name(args, 2, span, name)?;
                let t = self.arg_table(&args[0], span, name)?;
                let m = self.arg_map(&args[1], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![t, m], Ty::Table, span)));
            }
            "etl_is_valid" => {
                self.one_name(args, 2, span, "is_valid")?;
                let t = self.arg_table(&args[0], span, "is_valid")?;
                let m = self.arg_map(&args[1], span, "is_valid")?;
                return Ok(Some(Self::builtin_call("etl_is_valid", vec![t, m], Ty::Bool, span)));
            }
            "etl_profile" => {
                self.one_name(args, 1, span, "profile")?;
                let t = self.arg_table(&args[0], span, "profile")?;
                return Ok(Some(Self::builtin_call("etl_profile", vec![t], Ty::Table, span)));
            }
            "etl_dedup" | "etl_duplicates" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, format!("{name} expects (table[, key_cols])")));
                }
                let t = self.arg_table(&args[0], span, name)?;
                let keys = if args.len() == 2 {
                    self.arg_str(&args[1])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Str(String::new()), ty: text.clone(), span }
                };
                return Ok(Some(Self::builtin_call(name, vec![t, keys], Ty::Table, span)));
            }
            "etl_dedup_keep" => {
                self.one_name(args, 3, span, "dedup_keep")?;
                let t = self.arg_table(&args[0], span, "dedup_keep")?;
                let keys = self.arg_str(&args[1])?;
                let keep = self.arg_str(&args[2])?;
                return Ok(Some(Self::builtin_call("etl_dedup_keep", vec![t, keys, keep], Ty::Table, span)));
            }
            "etl_cdc" | "etl_apply_cdc" => {
                self.one_name(args, 3, span, name)?;
                let a = self.arg_table(&args[0], span, name)?;
                let b = self.arg_table(&args[1], span, name)?;
                let keys = self.arg_str(&args[2])?;
                return Ok(Some(Self::builtin_call(name, vec![a, b, keys], Ty::Table, span)));
            }
            "etl_watermark_get" => {
                self.one_name(args, 2, span, "watermark_get")?;
                return Ok(Some(Self::builtin_call("etl_watermark_get", vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], text, span)));
            }
            "etl_watermark_set" => {
                self.one_name(args, 3, span, "watermark_set")?;
                return Ok(Some(Self::builtin_call("etl_watermark_set", vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Bool, span)));
            }
            "etl_filter_since" => {
                self.one_name(args, 3, span, "filter_since")?;
                let t = self.arg_table(&args[0], span, "filter_since")?;
                let col = self.arg_str(&args[1])?;
                let wm = self.arg_str(&args[2])?;
                return Ok(Some(Self::builtin_call("etl_filter_since", vec![t, col, wm], Ty::Table, span)));
            }
            "parquet_write" => {
                self.one_name(args, 2, span, "write")?;
                let t = self.arg_table(&args[0], span, "write")?;
                let p = self.arg_str(&args[1])?;
                return Ok(Some(Self::builtin_call("parquet_write", vec![t, p], Ty::Bool, span)));
            }
            "parquet_read" | "parquet_schema" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], Ty::Table, span)));
            }
            "parquet_info" => {
                self.one_name(args, 1, span, "info")?;
                return Ok(Some(Self::builtin_call("parquet_info", vec![self.arg_str(&args[0])?], Ty::Map, span)));
            }
            /* Step 10: Native XML / HTML DOM & CSS Selectors */
            "xml_parse" | "xml_open" | "html_parse" | "html_open" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], Ty::Dom, span)));
            }
            "dom_select" | "dom_select_html" => {
                self.one_name(args, 2, span, name)?;
                let d = self.arg_dom(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![d, self.arg_str(&args[1])?], Ty::List, span)));
            }
            "dom_select_one" => {
                self.one_name(args, 2, span, "select_one")?;
                let d = self.arg_dom(&args[0], span, "select_one")?;
                return Ok(Some(Self::builtin_call("dom_select_one", vec![d, self.arg_str(&args[1])?], text, span)));
            }
            "dom_select_attr" => {
                self.one_name(args, 3, span, "select_attr")?;
                let d = self.arg_dom(&args[0], span, "select_attr")?;
                return Ok(Some(Self::builtin_call("dom_select_attr", vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::List, span)));
            }
            "dom_select_one_attr" => {
                self.one_name(args, 3, span, "select_one_attr")?;
                let d = self.arg_dom(&args[0], span, "select_one_attr")?;
                return Ok(Some(Self::builtin_call("dom_select_one_attr", vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?], text, span)));
            }
            "dom_count" => {
                self.one_name(args, 2, span, "count")?;
                let d = self.arg_dom(&args[0], span, "count")?;
                return Ok(Some(Self::builtin_call("dom_count", vec![d, self.arg_str(&args[1])?], Ty::I64, span)));
            }
            "dom_table" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "table expects 0 or 1 argument (css selector)"));
                }
                let d = self.arg_dom(&args[0], span, "table")?;
                let sel = if args.len() == 2 {
                    self.arg_str(&args[1])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Str("table".into()), ty: text.clone(), span }
                };
                return Ok(Some(Self::builtin_call("dom_table", vec![d, sel], Ty::Table, span)));
            }
            "dom_extract" => {
                self.one_name(args, 3, span, "extract")?;
                let d = self.arg_dom(&args[0], span, "extract")?;
                let row_sel = self.arg_str(&args[1])?;
                let fmap = self.arg_map(&args[2], span, "extract")?;
                return Ok(Some(Self::builtin_call("dom_extract", vec![d, row_sel, fmap], Ty::Table, span)));
            }
            "dom_text" | "dom_to_xml" => {
                self.one_name(args, 1, span, name)?;
                let d = self.arg_dom(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![d], text, span)));
            }
            "dom_free" => {
                self.one_name(args, 1, span, "free")?;
                let d = self.arg_dom(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("dom_free", vec![d], Ty::Void, span)));
            }
            /* Step 10: Native DAG Pipeline Orchestrator */
            "dag_new" => {
                if args.len() > 1 {
                    return Err(CompileError::new(span, "dag.new expects 0 or 1 argument (name)"));
                }
                let nm = if args.len() == 1 {
                    self.arg_str(&args[0])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Str("pipeline".into()), ty: text.clone(), span }
                };
                return Ok(Some(Self::builtin_call("dag_new", vec![nm], Ty::Dag, span)));
            }
            "dag_task" => {
                if args.len() < 3 || args.len() > 5 {
                    return Err(CompileError::new(span, "dag.task expects (id, fn_handler[, deps_csv[, retries]])"));
                }
                let d = self.arg_dag(&args[0], span, "task")?;
                let id = self.arg_str(&args[1])?;
                let cb = self.arg_fn_sig(&args[2], span, "task", &[Ty::Dag], &Ty::Bool, "fn name(d: dag) -> bool")?;
                let deps = if args.len() >= 4 {
                    self.arg_str(&args[3])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Str(String::new()), ty: text.clone(), span }
                };
                let retries = if args.len() >= 5 {
                    self.arg_i64(&args[4])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Int(0), ty: Ty::I64, span }
                };
                return Ok(Some(Self::builtin_call("dag_task", vec![d, id, cb, deps, retries], Ty::Void, span)));
            }
            "dag_retry_delay" => {
                self.one_name(args, 2, span, "retry_delay")?;
                let d = self.arg_dag(&args[0], span, "retry_delay")?;
                return Ok(Some(Self::builtin_call("dag_retry_delay", vec![d, self.arg_i64(&args[1])?], Ty::Void, span)));
            }
            "dag_set" => {
                self.one_name(args, 3, span, "set")?;
                let d = self.arg_dag(&args[0], span, "set")?;
                return Ok(Some(Self::builtin_call("dag_set", vec![d, self.arg_str(&args[1])?, self.arg_str(&args[2])?], Ty::Void, span)));
            }
            "dag_get" => {
                self.one_name(args, 2, span, "get")?;
                let d = self.arg_dag(&args[0], span, "get")?;
                return Ok(Some(Self::builtin_call("dag_get", vec![d, self.arg_str(&args[1])?], text, span)));
            }
            "dag_has" => {
                self.one_name(args, 2, span, "has")?;
                let d = self.arg_dag(&args[0], span, "has")?;
                return Ok(Some(Self::builtin_call("dag_has", vec![d, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "dag_attempts" => {
                self.one_name(args, 2, span, "attempts")?;
                let d = self.arg_dag(&args[0], span, "attempts")?;
                return Ok(Some(Self::builtin_call("dag_attempts", vec![d, self.arg_str(&args[1])?], Ty::I64, span)));
            }
            "dag_log" => {
                self.one_name(args, 2, span, "log")?;
                let d = self.arg_dag(&args[0], span, "log")?;
                return Ok(Some(Self::builtin_call("dag_log", vec![d, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "dag_has_cycle" => {
                self.one_name(args, 1, span, "has_cycle")?;
                let d = self.arg_dag(&args[0], span, "has_cycle")?;
                return Ok(Some(Self::builtin_call("dag_has_cycle", vec![d], Ty::Bool, span)));
            }
            "dag_order" | "dag_logs" => {
                self.one_name(args, 1, span, name)?;
                let d = self.arg_dag(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![d], Ty::List, span)));
            }
            "dag_run" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "dag.run expects 0 or 1 argument (max_workers)"));
                }
                let d = self.arg_dag(&args[0], span, "run")?;
                let w = if args.len() == 2 {
                    self.arg_i64(&args[1])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Int(4), ty: Ty::I64, span }
                };
                return Ok(Some(Self::builtin_call("dag_run", vec![d, w], Ty::Bool, span)));
            }
            "dag_report" => {
                self.one_name(args, 1, span, "report")?;
                let d = self.arg_dag(&args[0], span, "report")?;
                return Ok(Some(Self::builtin_call("dag_report", vec![d], Ty::Table, span)));
            }
            "dag_status" => {
                self.one_name(args, 2, span, "status")?;
                let d = self.arg_dag(&args[0], span, "status")?;
                return Ok(Some(Self::builtin_call("dag_status", vec![d, self.arg_str(&args[1])?], text, span)));
            }
            "dag_summary" => {
                self.one_name(args, 1, span, "summary")?;
                let d = self.arg_dag(&args[0], span, "summary")?;
                return Ok(Some(Self::builtin_call("dag_summary", vec![d], text, span)));
            }
            "dag_free" => {
                self.one_name(args, 1, span, "free")?;
                let d = self.arg_dag(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("dag_free", vec![d], Ty::Void, span)));
            }
            /* Step 10: CLI Flag Parser */
            "cli_new" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "cli.new expects (name[, description])"));
                }
                let nm = self.arg_str(&args[0])?;
                let desc = if args.len() == 2 {
                    self.arg_str(&args[1])?
                } else {
                    ir::Expr { kind: ir::ExprKind::Str(String::new()), ty: text.clone(), span }
                };
                return Ok(Some(Self::builtin_call("cli_new", vec![nm, desc], Ty::Cli, span)));
            }
            "cli_flag" | "cli_required" => {
                self.one_name(args, 4, span, name)?;
                let c = self.arg_cli(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?], Ty::Void, span)));
            }
            "cli_option" => {
                self.one_name(args, 5, span, "option")?;
                let c = self.arg_cli(&args[0], span, "option")?;
                return Ok(Some(Self::builtin_call("cli_option", vec![c, self.arg_str(&args[1])?, self.arg_str(&args[2])?, self.arg_str(&args[3])?, self.arg_str(&args[4])?], Ty::Void, span)));
            }
            "cli_parse_argv" => {
                self.one_name(args, 1, span, "parse_argv")?;
                let c = self.arg_cli(&args[0], span, "parse_argv")?;
                return Ok(Some(Self::builtin_call("cli_parse_argv", vec![c], Ty::Bool, span)));
            }
            "cli_parse" => {
                self.one_name(args, 2, span, "parse")?;
                let c = self.arg_cli(&args[0], span, "parse")?;
                let l = self.arg_list(&args[1], span, "parse")?;
                return Ok(Some(Self::builtin_call("cli_parse", vec![c, l], Ty::Bool, span)));
            }
            "cli_parse_str" => {
                self.one_name(args, 2, span, "parse_str")?;
                let c = self.arg_cli(&args[0], span, "parse_str")?;
                return Ok(Some(Self::builtin_call("cli_parse_str", vec![c, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "cli_has" => {
                self.one_name(args, 2, span, "has")?;
                let c = self.arg_cli(&args[0], span, "has")?;
                return Ok(Some(Self::builtin_call("cli_has", vec![c, self.arg_str(&args[1])?], Ty::Bool, span)));
            }
            "cli_get" => {
                self.one_name(args, 2, span, "get")?;
                let c = self.arg_cli(&args[0], span, "get")?;
                return Ok(Some(Self::builtin_call("cli_get", vec![c, self.arg_str(&args[1])?], text, span)));
            }
            "cli_get_int" => {
                self.one_name(args, 2, span, "get_int")?;
                let c = self.arg_cli(&args[0], span, "get_int")?;
                return Ok(Some(Self::builtin_call("cli_get_int", vec![c, self.arg_str(&args[1])?], Ty::I64, span)));
            }
            "cli_get_float" => {
                self.one_name(args, 2, span, "get_float")?;
                let c = self.arg_cli(&args[0], span, "get_float")?;
                return Ok(Some(Self::builtin_call("cli_get_float", vec![c, self.arg_str(&args[1])?], Ty::F64, span)));
            }
            "cli_positionals" => {
                self.one_name(args, 1, span, "positionals")?;
                let c = self.arg_cli(&args[0], span, "positionals")?;
                return Ok(Some(Self::builtin_call("cli_positionals", vec![c], Ty::List, span)));
            }
            "cli_error" | "cli_help" => {
                self.one_name(args, 1, span, name)?;
                let c = self.arg_cli(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![c], text, span)));
            }
            "cli_free" => {
                self.one_name(args, 1, span, "free")?;
                let c = self.arg_cli(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("cli_free", vec![c], Ty::Void, span)));
            }
            /* Step 10: Terminal UI Formatting */
            "term_set_color" => {
                self.one_name(args, 1, span, "set_color")?;
                return Ok(Some(Self::builtin_call("term_set_color", vec![self.arg_bool(&args[0], span, "set_color")?], Ty::Void, span)));
            }
            "term_bold" | "term_dim" | "term_underline" | "term_red" | "term_green"
            | "term_yellow" | "term_blue" | "term_magenta" | "term_cyan" | "term_gray" | "term_strip" => {
                self.one_name(args, 1, span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![self.arg_str(&args[0])?], text, span)));
            }
            "term_badge" => {
                self.one_name(args, 2, span, "badge")?;
                return Ok(Some(Self::builtin_call("term_badge", vec![self.arg_str(&args[0])?, self.arg_str(&args[1])?], text, span)));
            }
            "term_rule" => {
                if args.is_empty() || args.len() > 2 {
                    return Err(CompileError::new(span, "term.rule expects (title[, width])"));
                }
                let title = self.arg_str(&args[0])?;
                let w = if args.len() == 2 { self.arg_i64(&args[1])? } else { ir::Expr { kind: ir::ExprKind::Int(60), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("term_rule", vec![title, w], text, span)));
            }
            "term_box" => {
                if args.len() < 2 || args.len() > 3 {
                    return Err(CompileError::new(span, "term.box expects (title, body[, width])"));
                }
                let title = self.arg_str(&args[0])?;
                let body = self.arg_str(&args[1])?;
                let w = if args.len() == 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(60), ty: Ty::I64, span } };
                return Ok(Some(Self::builtin_call("term_box", vec![title, body, w], text, span)));
            }
            "term_table" => {
                self.one_name(args, 1, span, "table")?;
                let t = self.arg_table(&args[0], span, "table")?;
                return Ok(Some(Self::builtin_call("term_table", vec![t], text, span)));
            }
            "term_progress" => {
                if args.len() < 2 || args.len() > 4 {
                    return Err(CompileError::new(span, "term.progress expects (current, total[, width[, label]])"));
                }
                let cur = self.arg_i64(&args[0])?;
                let tot = self.arg_i64(&args[1])?;
                let w = if args.len() >= 3 { self.arg_i64(&args[2])? } else { ir::Expr { kind: ir::ExprKind::Int(30), ty: Ty::I64, span } };
                let lbl = if args.len() >= 4 { self.arg_str(&args[3])? } else { ir::Expr { kind: ir::ExprKind::Str(String::new()), ty: text.clone(), span } };
                return Ok(Some(Self::builtin_call("term_progress", vec![cur, tot, w, lbl], text, span)));
            }
            "term_kv" => {
                self.one_name(args, 1, span, "kv")?;
                let m = self.arg_map(&args[0], span, "kv")?;
                return Ok(Some(Self::builtin_call("term_kv", vec![m], text, span)));
            }
            /* Step 10: Native Test Runner */
            "suite_new" => {
                if args.len() > 1 {
                    return Err(CompileError::new(span, "testing.new expects 0 or 1 argument (name)"));
                }
                let nm = if args.len() == 1 { self.arg_str(&args[0])? } else { ir::Expr { kind: ir::ExprKind::Str("test suite".into()), ty: text.clone(), span } };
                return Ok(Some(Self::builtin_call("suite_new", vec![nm], Ty::Suite, span)));
            }
            "suite_case" => {
                self.one_name(args, 2, span, "case")?;
                let s = self.arg_suite(&args[0], span, "case")?;
                return Ok(Some(Self::builtin_call("suite_case", vec![s, self.arg_str(&args[1])?], Ty::Void, span)));
            }
            "suite_assert_true" | "suite_assert_false" => {
                self.one_name(args, 3, span, name)?;
                let s = self.arg_suite(&args[0], span, name)?;
                let cond = self.arg_bool(&args[1], span, name)?;
                let msg = self.arg_str(&args[2])?;
                return Ok(Some(Self::builtin_call(name, vec![s, cond, msg], Ty::Bool, span)));
            }
            "suite_assert_eq" => {
                self.one_name(args, 4, span, "assert_eq")?;
                let s = self.arg_suite(&args[0], span, "assert_eq")?;
                let actual = self.check_expr(&args[1], None)?;
                let msg = self.arg_str(&args[3])?;
                if actual.ty == text {
                    let expected = self.arg_str(&args[2])?;
                    return Ok(Some(Self::builtin_call("suite_assert_eq_str", vec![s, actual, expected, msg], Ty::Bool, span)));
                } else if actual.ty == Ty::Bool {
                    let expected = self.arg_bool(&args[2], span, "assert_eq")?;
                    return Ok(Some(Self::builtin_call("suite_assert_eq_bool", vec![s, actual, expected, msg], Ty::Bool, span)));
                } else if actual.ty.is_float() {
                    let expected = self.arg_f64(&args[2])?;
                    let a_f64 = self.arg_f64(&args[1])?;
                    let tol = ir::Expr { kind: ir::ExprKind::Float(1e-9), ty: Ty::F64, span };
                    return Ok(Some(Self::builtin_call("suite_assert_near", vec![s, a_f64, expected, tol, msg], Ty::Bool, span)));
                } else if actual.ty.is_int() {
                    let a_i64 = self.arg_i64(&args[1])?;
                    let expected = self.arg_i64(&args[2])?;
                    return Ok(Some(Self::builtin_call("suite_assert_eq_i64", vec![s, a_i64, expected, msg], Ty::Bool, span)));
                }
                return Err(CompileError::new(span, "assert_eq expects int, float, bool, or text values"));
            }
            "suite_assert_near" => {
                self.one_name(args, 5, span, "assert_near")?;
                let s = self.arg_suite(&args[0], span, "assert_near")?;
                let a = self.arg_f64(&args[1])?;
                let e = self.arg_f64(&args[2])?;
                let tol = self.arg_f64(&args[3])?;
                let msg = self.arg_str(&args[4])?;
                return Ok(Some(Self::builtin_call("suite_assert_near", vec![s, a, e, tol, msg], Ty::Bool, span)));
            }
            "suite_assert_contains" => {
                self.one_name(args, 4, span, "assert_contains")?;
                let s = self.arg_suite(&args[0], span, "assert_contains")?;
                let h = self.arg_str(&args[1])?;
                let n = self.arg_str(&args[2])?;
                let msg = self.arg_str(&args[3])?;
                return Ok(Some(Self::builtin_call("suite_assert_contains", vec![s, h, n, msg], Ty::Bool, span)));
            }
            "suite_assert_gt" | "suite_assert_lt" => {
                self.one_name(args, 4, span, name)?;
                let s = self.arg_suite(&args[0], span, name)?;
                let a = self.arg_f64(&args[1])?;
                let th = self.arg_f64(&args[2])?;
                let msg = self.arg_str(&args[3])?;
                return Ok(Some(Self::builtin_call(name, vec![s, a, th, msg], Ty::Bool, span)));
            }
            "suite_passed" | "suite_failed" | "suite_total" => {
                self.one_name(args, 1, span, name)?;
                let s = self.arg_suite(&args[0], span, name)?;
                return Ok(Some(Self::builtin_call(name, vec![s], Ty::I64, span)));
            }
            "suite_ok" => {
                self.one_name(args, 1, span, "ok")?;
                let s = self.arg_suite(&args[0], span, "ok")?;
                return Ok(Some(Self::builtin_call("suite_ok", vec![s], Ty::Bool, span)));
            }
            "suite_results" => {
                self.one_name(args, 1, span, "results")?;
                let s = self.arg_suite(&args[0], span, "results")?;
                return Ok(Some(Self::builtin_call("suite_results", vec![s], Ty::Table, span)));
            }
            "suite_report" => {
                self.one_name(args, 1, span, "report")?;
                let s = self.arg_suite(&args[0], span, "report")?;
                return Ok(Some(Self::builtin_call("suite_report", vec![s], text, span)));
            }
            "suite_free" => {
                self.one_name(args, 1, span, "free")?;
                let s = self.arg_suite(&args[0], span, "free")?;
                return Ok(Some(Self::builtin_call("suite_free", vec![s], Ty::Void, span)));
            }
            _ => Ok(None),
        }
    }

    fn check_builtin(&mut self, name: &str, args: &[ast::Expr], span: Span) -> Result<ir::Expr> {
        if self.gpu {
            return Err(CompileError::new(
                span,
                format!("a gpu function cannot call '{name}'"),
            ));
        }
        if let Some(expr) = self.check_core_builtin(name, args, span)? {
            return Ok(expr);
        }
        if let Some(expr) = self.check_preset(name, args, span)? {
            return Ok(expr);
        }
        let (checked, ty) = match name {
            "alloc" => {
                let args = self.builtin_args(&[Ty::I64], args, span)?;
                (args, Ty::Ptr(Box::new(Ty::Void)))
            }
            "free" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "free expects 1 argument"));
                }
                let arg = self.check_expr(&args[0], None)?;
                if !arg.ty.is_ptr() {
                    return Err(CompileError::new(span, "free expects a pointer"));
                }
                let arg = self.finish(arg, Some(&Ty::Ptr(Box::new(Ty::Void))))?;
                (vec![arg], Ty::Void)
            }
            "open" => {
                if args.len() != 2 {
                    return Err(CompileError::new(span, "open expects a path and a mode"));
                }
                let path = self.check_expr(&args[0], Some(&Ty::Ptr(Box::new(Ty::I8))))?;
                let mode = self.check_expr(&args[1], None)?;
                if mode.ty.is_int() {
                    let mode = self.finish(mode, Some(&Ty::I64))?;
                    (vec![path, mode], Ty::I64)
                } else if mode.ty == Ty::Ptr(Box::new(Ty::I8)) {
                    (vec![path, mode], Ty::I64)
                } else {
                    return Err(CompileError::new(
                        args[1].span,
                        "mode is \"r\", \"w\", \"a\", or the integer 0, 1, or 2",
                    ));
                }
            }
            "read" | "write" => {
                if args.len() != 3 {
                    return Err(CompileError::new(span, format!("{name} expects 3 arguments")));
                }
                let fd = self.check_expr(&args[0], Some(&Ty::I64))?;
                let buf = self.check_expr(&args[1], None)?;
                if !buf.ty.is_ptr() {
                    return Err(CompileError::new(args[1].span, format!("{name} expects a pointer buffer")));
                }
                let buf = self.finish(buf, Some(&Ty::Ptr(Box::new(Ty::Void))))?;
                let n = self.check_expr(&args[2], Some(&Ty::I64))?;
                (vec![fd, buf, n], Ty::I64)
            }
            "close" | "join" => {
                let args = self.builtin_args(&[Ty::I64], args, span)?;
                (args, Ty::Void)
            }
            "clock_ns" => {
                if !args.is_empty() {
                    return Err(CompileError::new(span, "clock_ns takes no arguments"));
                }
                (Vec::new(), Ty::I64)
            }
            "print" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "print expects 1 argument"));
                }
                let arg = self.check_expr(&args[0], None)?;
                if !(arg.ty.is_numeric() || arg.ty == Ty::Bool || arg.ty.is_ptr() || arg.ty.is_handle()) {
                    return Err(CompileError::new(
                        span,
                        format!("cannot print a {}", arg.ty.display()),
                    ));
                }
                (vec![arg], Ty::Void)
            }
            "atomic_load" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "atomic_load expects 1 argument"));
                }
                let arg = self.check_expr(&args[0], None)?;
                let ty = atomic_pointee(&arg.ty, span)?;
                (vec![arg], ty)
            }
            "atomic_store" => {
                if args.len() != 2 {
                    return Err(CompileError::new(span, "atomic_store expects 2 arguments"));
                }
                let ptr = self.check_expr(&args[0], None)?;
                let ty = atomic_pointee(&ptr.ty, span)?;
                let value = self.check_expr(&args[1], Some(&ty))?;
                (vec![ptr, value], Ty::Void)
            }
            "atomic_add" => {
                if args.len() != 2 {
                    return Err(CompileError::new(span, "atomic_add expects 2 arguments"));
                }
                let ptr = self.check_expr(&args[0], None)?;
                let ty = atomic_pointee(&ptr.ty, span)?;
                let value = self.check_expr(&args[1], Some(&ty))?;
                (vec![ptr, value], ty)
            }
            "data_i64" => {
                let args = self.builtin_args(&[Ty::I64], args, span)?;
                (args, Ty::Ptr(Box::new(Ty::I64)))
            }
            "data_f64" => {
                let args = self.builtin_args(&[Ty::I64], args, span)?;
                (args, Ty::Ptr(Box::new(Ty::F64)))
            }
            "data_f32" => {
                let args = self.builtin_args(&[Ty::I64], args, span)?;
                (args, Ty::Ptr(Box::new(Ty::F32)))
            }
            "data_bytes" => {
                let args = self.builtin_args(&[Ty::I64], args, span)?;
                (args, Ty::Ptr(Box::new(Ty::I8)))
            }
            "data_len" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "data.len expects 1 argument"));
                }
                let arg = self.check_expr(&args[0], None)?;
                if !arg.ty.is_ptr() {
                    return Err(CompileError::new(span, "data.len expects a data array"));
                }
                (vec![arg], Ty::I64)
            }
            "data_free" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "data.free expects 1 argument"));
                }
                let arg = self.check_expr(&args[0], None)?;
                if !arg.ty.is_ptr() {
                    return Err(CompileError::new(span, "data.free expects a data array"));
                }
                (vec![arg], Ty::Void)
            }
            "data_sum" => {
                if args.len() != 1 {
                    return Err(CompileError::new(span, "data.sum expects 1 argument"));
                }
                let arg = self.check_expr(&args[0], None)?;
                let ty = match &arg.ty {
                    Ty::Ptr(inner) if **inner == Ty::I64 => Ty::I64,
                    Ty::Ptr(inner) if **inner == Ty::F64 => Ty::F64,
                    Ty::Ptr(inner) if **inner == Ty::F32 => Ty::F32,
                    _ => {
                        return Err(CompileError::new(
                            span,
                            "data.sum supports *i64, *f64, and *f32",
                        ));
                    }
                };
                (vec![arg], ty)
            }
            "open_text" | "open_html" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, format!("{name} expects a path")));
                }
                let mut checked = vec![self.check_expr(&args[0], Some(&str_ty()))?];
                if args.len() == 2 {
                    checked.push(self.check_expr(&args[1], Some(&str_ty()))?);
                }
                (checked, str_ty())
            }
            "write_text" | "write_html" => {
                if args.len() != 2 && args.len() != 3 {
                    return Err(CompileError::new(span, format!("{name} expects a path and text")));
                }
                let mut checked = vec![
                    self.check_expr(&args[0], Some(&str_ty()))?,
                    self.check_expr(&args[1], Some(&str_ty()))?,
                ];
                if args.len() == 3 {
                    checked.push(self.check_expr(&args[2], Some(&str_ty()))?);
                }
                (checked, Ty::I64)
            }
            "open_csv" => {
                if args.len() != 1 && args.len() != 2 {
                    return Err(CompileError::new(span, "open_csv expects a path"));
                }
                let mut checked = vec![self.check_expr(&args[0], Some(&str_ty()))?];
                if args.len() == 2 {
                    checked.push(self.check_expr(&args[1], Some(&str_ty()))?);
                }
                (checked, Ty::Table)
            }
            "csv_rows" | "csv_cols" => {
                let arg = self.expect_csv(args, span, name)?;
                (vec![arg], Ty::I64)
            }
            "csv_sum" => {
                if args.len() == 1 {
                    let arg = self.expect_csv(args, span, name)?;
                    (vec![arg], Ty::F64)
                } else if args.len() == 2 {
                    let sheet = self.arg_table(&args[0], span, name)?;
                    let col = self.arg_col(&args[1], span, name)?;
                    (vec![sheet, col], Ty::F64)
                } else {
                    return Err(CompileError::new(span, "sum expects a table"));
                }
            }
            "csv_free" => {
                let arg = self.expect_csv(args, span, name)?;
                (vec![arg], Ty::Void)
            }
            "csv_at" => {
                let args = self.expect_csv_cell(args, span, name)?;
                (args, Ty::Ptr(Box::new(Ty::I8)))
            }
            "csv_num" => {
                let args = self.expect_csv_cell(args, span, name)?;
                (args, Ty::F64)
            }
            _ => {
                return Err(CompileError::new(span, format!("unknown prelude function '{name}'")));
            }
        };
        let call = if name == "open"
            && checked.len() == 2
            && checked[1].ty == Ty::Ptr(Box::new(Ty::I8))
        {
            "open_mode"
        } else {
            name
        };
        Ok(ir::Expr {
            kind: ir::ExprKind::Call {
                name: call.to_string(),
                args: checked,
                kind: CallKind::Builtin,
            },
            ty,
            span,
        })
    }

    fn builtin_args(&mut self, types: &[Ty], args: &[ast::Expr], span: Span) -> Result<Vec<ir::Expr>> {
        if types.len() != args.len() {
            return Err(CompileError::new(
                span,
                format!("expected {} arguments, found {}", types.len(), args.len()),
            ));
        }
        let mut out = Vec::new();
        for (ty, arg) in types.iter().zip(args) {
            out.push(self.check_expr(arg, Some(ty))?);
        }
        Ok(out)
    }

    fn expect_csv(&mut self, args: &[ast::Expr], span: Span, name: &str) -> Result<ir::Expr> {
        if args.len() != 1 {
            return Err(CompileError::new(span, format!("{name} expects a csv")));
        }
        let arg = self.check_expr(&args[0], None)?;
        if arg.ty != Ty::Table {
            return Err(CompileError::new(span, format!("{name} expects a csv")));
        }
        Ok(arg)
    }

    fn expect_csv_cell(&mut self, args: &[ast::Expr], span: Span, name: &str) -> Result<Vec<ir::Expr>> {
        if args.len() != 3 {
            return Err(CompileError::new(span, format!("{name} expects a csv, a row, and a column")));
        }
        let sheet = self.check_expr(&args[0], None)?;
        if sheet.ty != Ty::Table {
            return Err(CompileError::new(span, format!("{name} expects a csv")));
        }
        let row = self.check_expr(&args[1], Some(&Ty::I64))?;
        let col = self.check_expr(&args[2], Some(&Ty::I64))?;
        Ok(vec![sheet, row, col])
    }

    fn check_spawn(&mut self, name: &str, args: &[ast::Expr], span: Span) -> Result<ir::Expr> {
        if self.gpu {
            return Err(CompileError::new(span, "spawn is not allowed inside a gpu function"));
        }
        let params = {
            let sig = self.sigs.get(name).ok_or_else(|| {
                CompileError::new(span, format!("'{name}' is not defined"))
            })?;
            if sig.gpu || sig.is_extern {
                return Err(CompileError::new(span, "spawn needs an ordinary Strand function"));
            }
            sig.params.clone()
        };
        let checked = self.check_args(&params, args, span)?;
        Ok(ir::Expr {
            kind: ir::ExprKind::Spawn {
                name: name.to_string(),
                args: checked,
            },
            ty: Ty::I64,
            span,
        })
    }

    fn as_lvalue(&mut self, expr: &ast::Expr) -> Result<LValue> {
        match &expr.kind {
            ast::ExprKind::Var(name) => {
                let ty = self.lookup(name).ok_or_else(|| {
                    CompileError::new(expr.span, format!("'{name}' is not defined"))
                })?;
                if ty == Ty::Void {
                    return Err(CompileError::new(expr.span, "cannot assign void"));
                }
                Ok(LValue::Var {
                    name: name.clone(),
                    ty,
                })
            }
            ast::ExprKind::Index {
                index2: Some(_), ..
            } => {
                return Err(CompileError::new(expr.span, "a csv cell cannot be assigned"));
            }
            ast::ExprKind::Index { base, index, .. } => {
                let base = self.check_expr(base, None)?;
                let elem = match &base.ty {
                    Ty::Ptr(inner) if **inner != Ty::Void => (**inner).clone(),
                    _ => {
                        return Err(CompileError::new(
                            expr.span,
                            format!("cannot index a {}", base.ty.display()),
                        ));
                    }
                };
                let index = self.expect_int(index)?;
                Ok(LValue::Index { base, index, elem })
            }
            ast::ExprKind::Unary {
                op: UnaryOp::Deref,
                expr,
            } => {
                let ptr = self.check_expr(expr, None)?;
                let elem = match &ptr.ty {
                    Ty::Ptr(inner) if **inner != Ty::Void => (**inner).clone(),
                    _ => {
                        return Err(CompileError::new(
                            expr.span,
                            format!("cannot dereference a {}", ptr.ty.display()),
                        ));
                    }
                };
                Ok(LValue::Deref { ptr, elem })
            }
            _ => Err(CompileError::new(expr.span, "not an assignable place")),
        }
    }
}

fn pair_hint(ty: &Ty) -> Option<Ty> {
    if ty.is_numeric() {
        Some(ty.clone())
    } else if ty.is_ptr() {
        Some(Ty::I64)
    } else {
        None
    }
}

fn str_ty() -> Ty {
    Ty::Ptr(Box::new(Ty::I8))
}

fn is_builtin(name: &str) -> bool {
    RESERVED.contains(&name)
        || crate::math::lookup(name).is_some()
        || is_open_kind(name)
        || is_run_kind(name)
        || is_query_kind(name)
        || is_cloud_kind(name)
}

fn math_const(name: &str, span: Span, expect: Option<&Ty>) -> ir::Expr {
    let ty = if expect == Some(&Ty::F32) { Ty::F32 } else { Ty::F64 };
    let value = match name {
        "pi" => std::f64::consts::PI,
        "e" => std::f64::consts::E,
        "inf" => f64::INFINITY,
        _ => f64::NAN,
    };
    ir::Expr {
        kind: ir::ExprKind::Float(value),
        ty,
        span,
    }
}

fn numeric_cast(expr: ir::Expr, ty: &Ty) -> ir::Expr {
    if expr.ty == *ty {
        return expr;
    }
    let span = expr.span;
    ir::Expr {
        kind: ir::ExprKind::Cast { expr: Box::new(expr) },
        ty: ty.clone(),
        span,
    }
}

fn is_run_kind(name: &str) -> bool {
    if RESERVED.contains(&name) {
        return false;
    }
    let Some(rest) = name.strip_prefix("run_") else {
        return false;
    };
    !rest.is_empty() && rest.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_')
}

fn is_query_kind(name: &str) -> bool {
    if RESERVED.contains(&name) {
        return false;
    }
    let Some(rest) = name.strip_prefix("query_") else {
        return false;
    };
    !rest.is_empty() && rest.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_')
}

fn is_cloud_kind(name: &str) -> bool {
    matches!(name, "cloud_s3" | "cloud_gcs" | "cloud_azure")
}

fn is_open_kind(name: &str) -> bool {
    if RESERVED.contains(&name) {
        return false;
    }
    let Some(rest) = name.strip_prefix("open_") else {
        return false;
    };
    !rest.is_empty() && rest.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_')
}

fn canon_open_kind(kind: &str) -> String {
    match kind.to_ascii_lowercase().as_str() {
        "txt" | "text" => "text".into(),
        "htm" | "xhtml" => "html".into(),
        "yml" => "yaml".into(),
        "tab" => "tsv".into(),
        "xlsm" => "xlsx".into(),
        "jpg" => "jpeg".into(),
        "markdown" => "md".into(),
        other => other.to_string(),
    }
}

fn bare_path(path: &str) -> &str {
    let path = path.trim();
    let bytes = path.as_bytes();
    if bytes.len() >= 2 {
        let quote = bytes[0];
        if (quote == b'"' || quote == b'\'') && bytes[bytes.len() - 1] == quote {
            return &path[1..path.len() - 1];
        }
    }
    path
}

fn path_extension(path: &str) -> &str {
    let base = path.rsplit(['/', '\\']).next().unwrap_or(path);
    match base.rsplit_once('.') {
        Some((name, ext)) if !name.is_empty() && !ext.is_empty() => ext,
        _ => "",
    }
}

fn open_is_table(kind: &str) -> bool {
    matches!(
        kind,
        "csv" | "tsv" | "ini" | "json" | "xlsx" | "zip" | "jar" | "war" | "ear" | "apk" | "cbz"
    )
}

fn is_module(name: &str) -> bool {
    matches!(
        name,
        "file" | "thread" | "data" | "csv" | "table" | "math" | "list" | "map" | "random" | "crypto" | "logger" | "db" | "web"
    )
}

fn atomic_place_ty(ty: &Ty) -> Option<Ty> {
    match ty {
        Ty::I32 | Ty::I64 => Some(ty.clone()),
        Ty::Ptr(inner) if matches!(inner.as_ref(), Ty::I32 | Ty::I64) => Some((**inner).clone()),
        _ => None,
    }
}

fn atomic_pointee(ty: &Ty, span: Span) -> Result<Ty> {
    match ty {
        Ty::Ptr(inner) if matches!(inner.as_ref(), Ty::I32 | Ty::I64) => Ok((**inner).clone()),
        _ => Err(CompileError::new(
            span,
            "atomics support *i32 and *i64 only",
        )),
    }
}

fn can_coerce(from: &Ty, to: &Ty) -> bool {
    if from == to {
        return true;
    }
    match (from, to) {
        (Ty::Ptr(_), Ty::Ptr(inner)) if **inner == Ty::Void => true,
        (Ty::Ptr(inner), Ty::Ptr(_)) if **inner == Ty::Void => true,
        _ => false,
    }
}

fn cast_allowed(from: &Ty, to: &Ty) -> bool {
    if from == to || can_coerce(from, to) {
        return true;
    }
    match (from, to) {
        _ if from.is_numeric() && to.is_numeric() => true,
        (Ty::Bool, ty) if ty.is_int() => true,
        (ty, Ty::Bool) if ty.is_int() => true,
        (Ty::Ptr(_), Ty::Ptr(_)) => true,
        (Ty::Ptr(_), Ty::I64) | (Ty::I64, Ty::Ptr(_)) => true,
        _ => false,
    }
}

fn int_fits(value: u128, ty: &Ty) -> bool {
    match ty {
        Ty::I8 => value <= i8::MAX as u128,
        Ty::I32 => value <= i32::MAX as u128,
        Ty::I64 => value <= i64::MAX as u128,
        _ => false,
    }
}

fn int_to_f64(value: u128) -> std::result::Result<f64, ()> {
    if value > (1u128 << 53) {
        return Err(());
    }
    Ok(value as f64)
}

fn parse_int_token(text: &str) -> std::result::Result<u128, ()> {
    let (radix, digits) = if let Some(rest) = text.strip_prefix("0x").or_else(|| text.strip_prefix("0X")) {
        (16, rest)
    } else if let Some(rest) = text.strip_prefix("0b").or_else(|| text.strip_prefix("0B")) {
        (2, rest)
    } else {
        (10, text)
    };
    if digits.is_empty() {
        return Err(());
    }
    u128::from_str_radix(digits, radix).map_err(|_| ())
}

fn is_num_lit(expr: &ast::Expr) -> bool {
    match &expr.kind {
        ast::ExprKind::Int(_) | ast::ExprKind::Float(_) => true,
        ast::ExprKind::Unary {
            op: UnaryOp::Neg,
            expr,
        } => is_num_lit(expr),
        _ => false,
    }
}

fn is_float_lit(expr: &ast::Expr) -> bool {
    match &expr.kind {
        ast::ExprKind::Float(_) => true,
        ast::ExprKind::Unary {
            op: UnaryOp::Neg,
            expr,
        } => is_float_lit(expr),
        _ => false,
    }
}

fn always_returns(stmts: &[ir::Stmt]) -> bool {
    for stmt in stmts {
        match &stmt.kind {
            ir::StmtKind::Return(_) => return true,
            ir::StmtKind::If {
                then_body,
                else_body,
                ..
            } => {
                if !else_body.is_empty() && always_returns(then_body) && always_returns(else_body) {
                    return true;
                }
            }
            ir::StmtKind::Match { arms, default, .. } => {
                let arms_return = arms.iter().all(|arm| always_returns(&arm.body));
                let default_returns = default.is_empty() || always_returns(default);
                if arms_return && default_returns {
                    return true;
                }
            }
            _ => {}
        }
    }
    false
}

fn infer_reduce(body: &[ir::Stmt], var: &str, ty: Ty, span: Span) -> Result<ir::Reduce> {
    let mut class: Option<ReduceOp> = None;
    fn walk(stmts: &[ir::Stmt], var: &str, class: &mut Option<ReduceOp>, span: Span) -> Result<()> {
        for stmt in stmts {
            match &stmt.kind {
                ir::StmtKind::Set { lhs, op, .. } => {
                    if let LValue::Var { name, .. } = lhs {
                        if name == var {
                            let next = match op {
                                AssignOp::Add | AssignOp::Sub => ReduceOp::Add,
                                AssignOp::Mul => ReduceOp::Mul,
                                AssignOp::Eq => {
                                    return Err(CompileError::new(
                                        stmt.span,
                                        format!("write the reduction '{var}' with +=, -=, or *="),
                                    ));
                                }
                                AssignOp::Div => {
                                    return Err(CompileError::new(
                                        stmt.span,
                                        "/= is not a parallel reduction",
                                    ));
                                }
                            };
                            if let Some(prev) = *class {
                                if prev != next {
                                    return Err(CompileError::new(
                                        stmt.span,
                                        format!("reduction '{var}' mixes different operators"),
                                    ));
                                }
                            } else {
                                *class = Some(next);
                            }
                        }
                    }
                }
                ir::StmtKind::If {
                    then_body,
                    else_body,
                    ..
                } => {
                    walk(then_body, var, class, span)?;
                    walk(else_body, var, class, span)?;
                }
                ir::StmtKind::While { body, .. } | ir::StmtKind::For { body, .. } => {
                    walk(body, var, class, span)?;
                }
                _ => {}
            }
        }
        Ok(())
    }
    walk(body, var, &mut class, span)?;
    Ok(ir::Reduce {
        var: var.to_string(),
        op: class.unwrap_or(ReduceOp::Add),
        ty,
    })
}

struct DirectEffect {
    ok: bool,
    callees: Vec<String>,
    pointer_param: bool,
}

fn parallel_safe_set(functions: &[ir::Function]) -> HashSet<String> {
    let mut direct = HashMap::new();
    for function in functions {
        direct.insert(function.name.clone(), direct_effect(function));
    }
    let mut safe: HashSet<String> = direct
        .iter()
        .filter(|(_, effect)| effect.ok && !effect.pointer_param)
        .map(|(name, _)| name.clone())
        .collect();
    loop {
        let mut next = HashSet::new();
        for (name, effect) in &direct {
            if effect.ok
                && !effect.pointer_param
                && effect.callees.iter().all(|callee| safe.contains(callee))
            {
                next.insert(name.clone());
            }
        }
        if next == safe {
            break;
        }
        safe = next;
    }
    safe
}

fn direct_effect(function: &ir::Function) -> DirectEffect {
    let mut effect = DirectEffect {
        ok: true,
        callees: Vec::new(),
        pointer_param: function.params.iter().any(|(_, ty)| ty.is_ptr()),
    };
    walk_effect(&function.body, &mut effect);
    effect
}

fn walk_effect(stmts: &[ir::Stmt], effect: &mut DirectEffect) {
    for stmt in stmts {
        match &stmt.kind {
            ir::StmtKind::Let { init, .. } => {
                if let Some(expr) = init {
                    walk_effect_expr(expr, effect);
                }
            }
            ir::StmtKind::Set { lhs, rhs, .. } => {
                if matches!(lhs, LValue::Index { .. } | LValue::Deref { .. }) {
                    effect.ok = false;
                }
                walk_effect_lvalue(lhs, effect);
                walk_effect_expr(rhs, effect);
            }
            ir::StmtKind::Expr(expr) => walk_effect_expr(expr, effect),
            ir::StmtKind::If {
                cond,
                then_body,
                else_body,
            } => {
                walk_effect_expr(cond, effect);
                walk_effect(then_body, effect);
                walk_effect(else_body, effect);
            }
            ir::StmtKind::While { cond, body } => {
                walk_effect_expr(cond, effect);
                walk_effect(body, effect);
            }
            ir::StmtKind::For {
                start, end, body, ..
            } => {
                walk_effect_expr(start, effect);
                walk_effect_expr(end, effect);
                walk_effect(body, effect);
            }
            ir::StmtKind::Parallel { .. } | ir::StmtKind::Overlap { .. } | ir::StmtKind::AtomicAdd { .. } => {
                effect.ok = false;
            }
            ir::StmtKind::Return(value) => {
                if let Some(expr) = value {
                    walk_effect_expr(expr, effect);
                }
            }
            ir::StmtKind::Break | ir::StmtKind::Continue => {}
            ir::StmtKind::Switch { expr, cases, default } => {
                walk_effect_expr(expr, effect);
                for (_, body) in cases {
                    walk_effect(body, effect);
                }
                walk_effect(default, effect);
            }
            ir::StmtKind::Match { expr, arms, default } => {
                walk_effect_expr(expr, effect);
                for arm in arms {
                    walk_effect(&arm.body, effect);
                }
                walk_effect(default, effect);
            }
        }
    }
}

fn walk_effect_lvalue(lvalue: &LValue, effect: &mut DirectEffect) {
    match lvalue {
        LValue::Var { .. } => {}
        LValue::Index { base, index, .. } => {
            walk_effect_expr(base, effect);
            walk_effect_expr(index, effect);
        }
        LValue::Deref { ptr, .. } => walk_effect_expr(ptr, effect),
        LValue::Field { base, .. } => walk_effect_expr(base, effect),
    }
}

fn walk_effect_expr(expr: &ir::Expr, effect: &mut DirectEffect) {
    match &expr.kind {
        ir::ExprKind::Unary { expr, .. } | ir::ExprKind::Cast { expr } => walk_effect_expr(expr, effect),
        ir::ExprKind::Binary { left, right, .. } => {
            walk_effect_expr(left, effect);
            walk_effect_expr(right, effect);
        }
        ir::ExprKind::Index { base, index } => {
            walk_effect_expr(base, effect);
            walk_effect_expr(index, effect);
        }
        ir::ExprKind::Call { name, args, kind } => {
            for arg in args {
                walk_effect_expr(arg, effect);
            }
            match kind {
                CallKind::User => effect.callees.push(name.clone()),
                _ => effect.ok = false,
            }
        }
        ir::ExprKind::Addr(lvalue) => walk_effect_lvalue(lvalue, effect),
        ir::ExprKind::Spawn { .. } => effect.ok = false,
        ir::ExprKind::Make { args, .. } => {
            for arg in args {
                walk_effect_expr(arg, effect);
            }
        }
        ir::ExprKind::TypeName { base, .. } | ir::ExprKind::VariantName { base, .. } => {
            walk_effect_expr(base, effect);
        }
        ir::ExprKind::IsCase { base, name, .. } => {
            walk_effect_expr(base, effect);
            walk_effect_expr(name, effect);
        }
        ir::ExprKind::Fields { base, .. } => walk_effect_expr(base, effect),
        _ => {}
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum ParMode {
    Normal,
    AtomicArg,
}

pub(crate) struct Affine {
    pub scale: i64,
    pub add: i64,
}

impl PartialEq for Affine {
    fn eq(&self, other: &Self) -> bool {
        self.scale == other.scale && self.add == other.add
    }
}

struct ParWalk<'a> {
    index: String,
    reduce: Option<String>,
    safe: &'a HashSet<String>,
    locals: Vec<HashSet<String>>,
    accesses: HashMap<String, Affine>,
}

fn validate_parallel(function: &ir::Function, safe: &HashSet<String>) -> Result<()> {
    fn walk(stmts: &[ir::Stmt], safe: &HashSet<String>) -> Result<()> {
        for stmt in stmts {
            match &stmt.kind {
                ir::StmtKind::Parallel {
                    index,
                    reduce,
                    body,
                    ..
                } => {
                    let mut par = ParWalk {
                        index: index.clone(),
                        reduce: reduce.as_ref().map(|r| r.var.clone()),
                        safe,
                        locals: vec![HashSet::new()],
                        accesses: HashMap::new(),
                    };
                    par.stmts(body)?;
                    walk(body, safe)?;
                }
                ir::StmtKind::If {
                    then_body,
                    else_body,
                    ..
                } => {
                    walk(then_body, safe)?;
                    walk(else_body, safe)?;
                }
                ir::StmtKind::While { body, .. }
                | ir::StmtKind::For { body, .. }
                | ir::StmtKind::Overlap { cpu: body, .. } => walk(body, safe)?,
                _ => {}
            }
        }
        Ok(())
    }
    walk(&function.body, safe)
}

impl<'a> ParWalk<'a> {
    fn is_local(&self, name: &str) -> bool {
        self.locals.iter().any(|scope| scope.contains(name))
    }

    fn stmts(&mut self, stmts: &[ir::Stmt]) -> Result<()> {
        for stmt in stmts {
            self.stmt(stmt)?;
        }
        Ok(())
    }

    fn stmt(&mut self, stmt: &ir::Stmt) -> Result<()> {
        match &stmt.kind {
            ir::StmtKind::Let { name, init, .. } => {
                if let Some(expr) = init {
                    self.expr(expr, ParMode::Normal)?;
                }
                if name == &self.index {
                    return Err(CompileError::new(
                        stmt.span,
                        format!("'{name}' hides the parallel index"),
                    ));
                }
                self.locals.last_mut().unwrap().insert(name.clone());
            }
            ir::StmtKind::Set { lhs, op, rhs } => {
                self.set(lhs, *op, rhs, stmt.span)?;
            }
            ir::StmtKind::Expr(expr) => self.expr(expr, ParMode::Normal)?,
            ir::StmtKind::If {
                cond,
                then_body,
                else_body,
            } => {
                self.expr(cond, ParMode::Normal)?;
                self.locals.push(HashSet::new());
                self.stmts(then_body)?;
                self.locals.pop();
                self.locals.push(HashSet::new());
                self.stmts(else_body)?;
                self.locals.pop();
            }
            ir::StmtKind::While { cond, body } => {
                self.expr(cond, ParMode::Normal)?;
                self.locals.push(HashSet::new());
                self.stmts(body)?;
                self.locals.pop();
            }
            ir::StmtKind::For {
                index,
                start,
                end,
                body,
            } => {
                self.expr(start, ParMode::Normal)?;
                self.expr(end, ParMode::Normal)?;
                if index == &self.index {
                    return Err(CompileError::new(
                        stmt.span,
                        format!("'{index}' hides the parallel index"),
                    ));
                }
                self.locals.push(HashSet::new());
                self.locals.last_mut().unwrap().insert(index.clone());
                self.stmts(body)?;
                self.locals.pop();
            }
            ir::StmtKind::Parallel { .. } => {
                return Err(CompileError::new(stmt.span, "nested parallel for is not allowed"));
            }
            ir::StmtKind::Return(_) => {
                return Err(CompileError::new(stmt.span, "return is not allowed inside parallel for"));
            }
            ir::StmtKind::Overlap { .. } => {
                return Err(CompileError::new(stmt.span, "overlap is not allowed inside parallel for"));
            }
            ir::StmtKind::AtomicAdd { lhs, rhs } => {
                self.lvalue_atomic(lhs)?;
                self.expr(rhs, ParMode::Normal)?;
            }
            ir::StmtKind::Break | ir::StmtKind::Continue => {
                return Err(CompileError::new(
                    stmt.span,
                    "break and continue are not allowed inside parallel for",
                ));
            }
            ir::StmtKind::Switch { expr, cases, default } => {
                self.expr(expr, ParMode::Normal)?;
                for (_, body) in cases {
                    self.locals.push(HashSet::new());
                    self.stmts(body)?;
                    self.locals.pop();
                }
                self.locals.push(HashSet::new());
                self.stmts(default)?;
                self.locals.pop();
            }
            ir::StmtKind::Match { expr, arms, default } => {
                self.expr(expr, ParMode::Normal)?;
                for arm in arms {
                    self.locals.push(HashSet::new());
                    self.stmts(&arm.body)?;
                    self.locals.pop();
                }
                self.locals.push(HashSet::new());
                self.stmts(default)?;
                self.locals.pop();
            }
        }
        Ok(())
    }

    fn set(&mut self, lhs: &LValue, op: AssignOp, rhs: &ir::Expr, span: Span) -> Result<()> {
        match lhs {
            LValue::Var { name, .. } => {
                if self.is_local(name) {
                    self.expr(rhs, ParMode::Normal)?;
                    return Ok(());
                }
                if self.reduce.as_deref() == Some(name) {
                    if !matches!(op, AssignOp::Add | AssignOp::Sub | AssignOp::Mul) {
                        return Err(CompileError::new(
                            span,
                            format!("write the reduction '{name}' with +=, -=, or *="),
                        ));
                    }
                    self.expr_without(rhs, name, span)?;
                    return Ok(());
                }
                Err(CompileError::new(
                    span,
                    format!("assignment to '{name}' races; list it in reduce or use atomic"),
                ))
            }
            LValue::Index { base, index, .. } => {
                self.note_index(base, index, true, span)?;
                self.expr(rhs, ParMode::Normal)?;
                Ok(())
            }
            LValue::Deref { .. } => Err(CompileError::new(
                span,
                "a parallel loop cannot write through an unindexed pointer",
            )),
            LValue::Field { .. } => Err(CompileError::new(
                span,
                "a parallel loop cannot write a struct field",
            )),
        }
    }

    fn expr_without(&mut self, expr: &ir::Expr, banned: &str, span: Span) -> Result<()> {
        if uses_var(expr, banned) {
            return Err(CompileError::new(
                span,
                format!("the reduction '{banned}' cannot be read on the right-hand side"),
            ));
        }
        self.expr(expr, ParMode::Normal)
    }

    fn expr(&mut self, expr: &ir::Expr, mode: ParMode) -> Result<()> {
        match &expr.kind {
            ir::ExprKind::Var(name) => {
                if self.reduce.as_deref() == Some(name) && !self.is_local(name) {
                    return Err(CompileError::new(
                        expr.span,
                        format!("the reduction '{name}' can only be updated, not read"),
                    ));
                }
                Ok(())
            }
            ir::ExprKind::Index { base, index } => self.note_index(base, index, false, expr.span),
            ir::ExprKind::Unary {
                op: UnaryOp::Deref,
                ..
            } => Err(CompileError::new(
                expr.span,
                "a parallel loop cannot read through an unindexed pointer",
            )),
            ir::ExprKind::Unary { expr, .. } | ir::ExprKind::Cast { expr } => self.expr(expr, mode),
            ir::ExprKind::Binary { left, right, .. } => {
                self.expr(left, mode)?;
                self.expr(right, mode)
            }
            ir::ExprKind::Call { name, args, kind } => {
                match kind {
                    CallKind::Builtin if is_atomic_builtin(name) => {
                        for arg in args {
                            self.expr(arg, ParMode::AtomicArg)?;
                        }
                        Ok(())
                    }
                    CallKind::Builtin if crate::math::lookup(name).is_some() => {
                        for arg in args {
                            self.expr(arg, mode)?;
                        }
                        Ok(())
                    }
                    CallKind::Builtin => Err(CompileError::new(
                        expr.span,
                        format!("'{name}' is not allowed inside parallel for"),
                    )),
                    CallKind::User if self.safe.contains(name) => {
                        for arg in args {
                            self.expr(arg, mode)?;
                        }
                        Ok(())
                    }
                    CallKind::User => Err(CompileError::new(
                        expr.span,
                        format!("call to '{name}' may race inside parallel for"),
                    )),
                    CallKind::Extern | CallKind::GpuLaunch | CallKind::GpuDevice => Err(CompileError::new(
                        expr.span,
                        format!("call to '{name}' is not allowed inside parallel for"),
                    )),
                }
            }
            ir::ExprKind::Addr(lvalue) => {
                if mode == ParMode::AtomicArg {
                    return self.lvalue_atomic(lvalue);
                }
                match lvalue.as_ref() {
                    LValue::Var { name, .. } if self.is_local(name) => Ok(()),
                    _ => Err(CompileError::new(
                        expr.span,
                        "cannot take that address inside parallel for",
                    )),
                }
            }
            ir::ExprKind::Spawn { .. } => Err(CompileError::new(
                expr.span,
                "spawn is not allowed inside parallel for",
            )),
            ir::ExprKind::Sizeof(_)
            | ir::ExprKind::Int(_)
            | ir::ExprKind::Float(_)
            | ir::ExprKind::Bool(_)
            | ir::ExprKind::Str(_)
            | ir::ExprKind::Null
            | ir::ExprKind::FnRef(_) => Ok(()),
            ir::ExprKind::Field { base, .. } => self.expr(base, mode),
            ir::ExprKind::Make { args, .. } => {
                for arg in args {
                    self.expr(arg, mode)?;
                }
                Ok(())
            }
            ir::ExprKind::TypeName { base, .. } | ir::ExprKind::VariantName { base, .. } => self.expr(base, mode),
            ir::ExprKind::IsCase { base, name, .. } => {
                self.expr(base, mode)?;
                self.expr(name, mode)
            }
            ir::ExprKind::Fields { base, .. } => self.expr(base, mode),
        }
    }

    fn lvalue_atomic(&mut self, lvalue: &LValue) -> Result<()> {
        match lvalue {
            LValue::Var { .. } => Ok(()),
            LValue::Index { base, index, .. } => {
                self.expr(base, ParMode::Normal)?;
                self.expr(index, ParMode::Normal)
            }
            LValue::Deref { ptr, .. } => self.expr(ptr, ParMode::Normal),
            LValue::Field { base, .. } => self.expr(base, ParMode::Normal),
        }
    }

    fn note_index(&mut self, base: &ir::Expr, index: &ir::Expr, write: bool, span: Span) -> Result<()> {
        self.expr(index, ParMode::Normal)?;
        let name = match &base.kind {
            ir::ExprKind::Var(name) => name.clone(),
            _ => {
                return Err(CompileError::new(
                    span,
                    "a parallel index must start from a pointer variable",
                ));
            }
        };
        if self.is_local(&name) {
            return Err(CompileError::new(
                span,
                format!("'{name}' is created inside the parallel loop, so its memory cannot be proved independent"),
            ));
        }
        let aff = affine(index, &self.index).ok_or_else(|| {
            CompileError::new(
                span,
                format!("index is not a linear function of '{}'", self.index),
            )
        })?;
        if write && aff.scale == 0 {
            return Err(CompileError::new(
                span,
                format!("every iteration writes the same element of '{name}'"),
            ));
        }
        if let Some(prev) = self.accesses.get(&name) {
            if prev.scale != aff.scale || prev.add != aff.add {
                return Err(CompileError::new(
                    span,
                    format!("accesses to '{name}' do not all use the same index"),
                ));
            }
        } else {
            self.accesses.insert(name, aff);
        }
        let _ = base;
        Ok(())
    }
}

fn is_atomic_builtin(name: &str) -> bool {
    matches!(name, "atomic_load" | "atomic_store" | "atomic_add")
}

fn uses_var(expr: &ir::Expr, name: &str) -> bool {
    match &expr.kind {
        ir::ExprKind::Var(found) => found == name,
        ir::ExprKind::Unary { expr, .. } | ir::ExprKind::Cast { expr } => uses_var(expr, name),
        ir::ExprKind::Binary { left, right, .. } => uses_var(left, name) || uses_var(right, name),
        ir::ExprKind::Index { base, index } => uses_var(base, name) || uses_var(index, name),
        ir::ExprKind::Call { args, .. } | ir::ExprKind::Spawn { args, .. } => {
            args.iter().any(|arg| uses_var(arg, name))
        }
        ir::ExprKind::Addr(lvalue) => match lvalue.as_ref() {
            LValue::Var { name: found, .. } => found == name,
            LValue::Index { base, index, .. } => uses_var(base, name) || uses_var(index, name),
            LValue::Deref { ptr, .. } => uses_var(ptr, name),
            LValue::Field { base, .. } => uses_var(base, name),
        },
        ir::ExprKind::Field { base, .. } => uses_var(base, name),
        ir::ExprKind::Make { args, .. } => args.iter().any(|arg| uses_var(arg, name)),
        ir::ExprKind::TypeName { base, .. } | ir::ExprKind::VariantName { base, .. } | ir::ExprKind::Fields { base, .. } => {
            uses_var(base, name)
        }
        ir::ExprKind::IsCase { base, name: case, .. } => uses_var(base, name) || uses_var(case, name),
        _ => false,
    }
}

pub(crate) fn affine(expr: &ir::Expr, index: &str) -> Option<Affine> {
    match &expr.kind {
        ir::ExprKind::Var(name) if name == index => Some(Affine { scale: 1, add: 0 }),
        ir::ExprKind::Int(value) => Some(Affine {
            scale: 0,
            add: *value,
        }),
        ir::ExprKind::Cast { expr } if expr.ty.is_int() => affine(expr, index),
        ir::ExprKind::Unary {
            op: UnaryOp::Neg,
            expr,
        } => {
            let inner = affine(expr, index)?;
            Some(Affine {
                scale: inner.scale.wrapping_neg(),
                add: inner.add.wrapping_neg(),
            })
        }
        ir::ExprKind::Binary { op, left, right } => {
            let l = affine(left, index)?;
            let r = affine(right, index)?;
            match op {
                BinOp::Add => Some(Affine {
                    scale: l.scale.wrapping_add(r.scale),
                    add: l.add.wrapping_add(r.add),
                }),
                BinOp::Sub => Some(Affine {
                    scale: l.scale.wrapping_sub(r.scale),
                    add: l.add.wrapping_sub(r.add),
                }),
                BinOp::Mul => {
                    if l.scale != 0 && r.scale != 0 {
                        return None;
                    }
                    if l.scale == 0 {
                        Some(Affine {
                            scale: l.add.wrapping_mul(r.scale),
                            add: l.add.wrapping_mul(r.add),
                        })
                    } else {
                        Some(Affine {
                            scale: r.add.wrapping_mul(l.scale),
                            add: r.add.wrapping_mul(l.add),
                        })
                    }
                }
                _ => None,
            }
        }
        _ => None,
    }
}

pub(crate) fn device_parallel(
    body: &[ir::Stmt],
    index: &str,
    reduce: Option<&ir::Reduce>,
) -> Option<Vec<(String, i64, i64)>> {
    if let Some(red) = reduce {
        if red.op != ReduceOp::Add {
            return None;
        }
        if !matches!(red.ty, Ty::I32 | Ty::I64 | Ty::F32 | Ty::F64) {
            return None;
        }
    }
    let mut ptrs = HashMap::new();
    if !device_stmts(body, index, &mut ptrs) {
        return None;
    }
    Some(
        ptrs.into_iter()
            .map(|(name, aff)| (name, aff.scale, aff.add))
            .collect(),
    )
}

fn device_stmts(stmts: &[ir::Stmt], index: &str, ptrs: &mut HashMap<String, Affine>) -> bool {
    stmts.iter().all(|stmt| device_stmt(stmt, index, ptrs))
}

fn device_stmt(stmt: &ir::Stmt, index: &str, ptrs: &mut HashMap<String, Affine>) -> bool {
    match &stmt.kind {
        ir::StmtKind::Let { init, .. } => init.as_ref().map(|expr| device_expr(expr, index, ptrs)).unwrap_or(true),
        ir::StmtKind::Set { lhs, rhs, .. } => device_lvalue(lhs, index, ptrs) && device_expr(rhs, index, ptrs),
        ir::StmtKind::Expr(expr) => device_expr(expr, index, ptrs),
        ir::StmtKind::If {
            cond,
            then_body,
            else_body,
        } => device_expr(cond, index, ptrs) && device_stmts(then_body, index, ptrs) && device_stmts(else_body, index, ptrs),
        ir::StmtKind::While { cond, body } => device_expr(cond, index, ptrs) && device_stmts(body, index, ptrs),
        ir::StmtKind::For {
            start, end, body, ..
        } => device_expr(start, index, ptrs) && device_expr(end, index, ptrs) && device_stmts(body, index, ptrs),
        ir::StmtKind::Parallel { .. }
        | ir::StmtKind::Return(_)
        | ir::StmtKind::Overlap { .. }
        | ir::StmtKind::AtomicAdd { .. } => false,
        ir::StmtKind::Break | ir::StmtKind::Continue => true,
        ir::StmtKind::Switch { expr, cases, default } => {
            device_expr(expr, index, ptrs)
                && cases.iter().all(|(_, body)| device_stmts(body, index, ptrs))
                && device_stmts(default, index, ptrs)
        }
        ir::StmtKind::Match { expr, arms, default } => {
            device_expr(expr, index, ptrs)
                && arms.iter().all(|arm| device_stmts(&arm.body, index, ptrs))
                && device_stmts(default, index, ptrs)
        }
    }
}

fn device_lvalue(lvalue: &LValue, index: &str, ptrs: &mut HashMap<String, Affine>) -> bool {
    match lvalue {
        LValue::Var { .. } => true,
        LValue::Index { base, index: at, .. } => device_index(base, at, index, ptrs),
        LValue::Deref { .. } | LValue::Field { .. } => false,
    }
}

fn device_index(base: &ir::Expr, at: &ir::Expr, index: &str, ptrs: &mut HashMap<String, Affine>) -> bool {
    let ir::ExprKind::Var(name) = &base.kind else {
        return false;
    };
    let Some(aff) = affine(at, index) else {
        return false;
    };
    if aff.scale <= 0 {
        return false;
    }
    if let Some(prev) = ptrs.get(name) {
        if prev.scale != aff.scale || prev.add != aff.add {
            return false;
        }
    } else {
        ptrs.insert(name.clone(), aff);
    }
    device_expr(at, index, ptrs)
}

fn device_expr(expr: &ir::Expr, index: &str, ptrs: &mut HashMap<String, Affine>) -> bool {
    match &expr.kind {
        ir::ExprKind::Index { base, index: at } => device_index(base, at, index, ptrs),
        ir::ExprKind::Var(_) => !expr.ty.is_ptr(),
        ir::ExprKind::Call { name, args, kind: CallKind::Builtin }
            if crate::math::lookup(name).is_some() =>
        {
            args.iter().all(|arg| device_expr(arg, index, ptrs))
        }
        ir::ExprKind::Call { .. }
        | ir::ExprKind::Spawn { .. }
        | ir::ExprKind::FnRef(_)
        | ir::ExprKind::Addr(_)
        | ir::ExprKind::TypeName { .. }
        | ir::ExprKind::VariantName { .. }
        | ir::ExprKind::IsCase { .. }
        | ir::ExprKind::Fields { .. } => false,
        ir::ExprKind::Make { args, .. } => args.iter().all(|arg| device_expr(arg, index, ptrs)),
        ir::ExprKind::Unary {
            op: UnaryOp::Deref, ..
        } => false,
        ir::ExprKind::Unary { expr, .. } | ir::ExprKind::Cast { expr } => device_expr(expr, index, ptrs),
        ir::ExprKind::Binary { left, right, .. } => {
            device_expr(left, index, ptrs) && device_expr(right, index, ptrs)
        }
        _ => true,
    }
}

fn validate_gpu(function: &ir::Function) -> Result<()> {
    fn walk(stmts: &[ir::Stmt]) -> Result<()> {
        for stmt in stmts {
            match &stmt.kind {
                ir::StmtKind::Parallel { .. } => {
                    return Err(CompileError::new(
                        stmt.span,
                        "parallel for is not allowed inside a gpu function",
                    ));
                }
                ir::StmtKind::Overlap { .. } => {
                    return Err(CompileError::new(
                        stmt.span,
                        "overlap is not allowed inside a gpu function",
                    ));
                }
                ir::StmtKind::AtomicAdd { .. } => {
                    return Err(CompileError::new(
                        stmt.span,
                        "atomics are not allowed inside a gpu function",
                    ));
                }
                ir::StmtKind::If {
                    then_body,
                    else_body,
                    ..
                } => {
                    walk(then_body)?;
                    walk(else_body)?;
                }
                ir::StmtKind::While { body, .. } | ir::StmtKind::For { body, .. } => walk(body)?,
                ir::StmtKind::Switch { cases, default, .. } => {
                    for (_, body) in cases {
                        walk(body)?;
                    }
                    walk(default)?;
                }
                ir::StmtKind::Match { arms, default, .. } => {
                    for arm in arms {
                        walk(&arm.body)?;
                    }
                    walk(default)?;
                }
                _ => {}
            }
        }
        Ok(())
    }
    walk(&function.body)
}
