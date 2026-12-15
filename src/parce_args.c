#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>

#include "defs.h"
#include "img_io.h"
#include "parce_toml.h"
#include "vision.h"

#define TAG "parce_args "

#define VCONF_PATH_DEFAULT "vconf.toml"

#define OPT_OUTPUT_VIDEO 1001
#define OPT_DBG_LVL      1002

static const struct option longopts[] = {
	{"help", no_argument, NULL, 'h'},
	{"config", required_argument, NULL, 'c'},
	{"threads", required_argument, NULL, 'j'},
	{"input", required_argument, NULL, 'i'},
	{"output_dir", required_argument, NULL, 'o'},
	{"dim_coef", required_argument, NULL, 'd'},
	{"output_video", required_argument, NULL, OPT_OUTPUT_VIDEO},
	{"dbg_lvl", required_argument, NULL, OPT_DBG_LVL},
	{NULL, 0, NULL, 0}
};

static inline void print_help(void) {
	printf("\
version %s\n\
-h --help\n\
-c --config        path to toml vision config file (default: %s)\n\
-j --threads       worker thread count\n\
-i --input         path to image file, directory, or video file (frames extracted to %s)\n\
-o --output_dir    path to folder for frames output\n\
-d --dim_coef      0 - %d, 0 is black img output, points only, default %d\n\
   --output_video  path to video saving location, default %s\n\
   --dbg_lvl       0 | 1 | 2\n\n\
examples:\n\
   $ ./bin -c vconf.toml -i expl.jpg\n\
   $ ./bin -c vconf.toml -i input.mp4\n\
   $ ./bin -c vconf.toml assets/mavic_in_bush.jpg\n\
   $ ./bin expl.png\n",
		VERSION, VCONF_PATH_DEFAULT, VIDEO_IMAGES_DIR_DEFAULT, MAX_DIM_COEF, DIM_COEF_DEFAULT, OUTPUT_VIDEO_PATH_DEFAULT
	);
}

static errno_t copy_path(char *dst, size_t dst_sz, const char *src, const char *what) {
	if (!src || !src[0]) {
		ddloge(TAG, "empty %s path", what);
		return EINVAL;
	}
	int written = snprintf(dst, dst_sz, "%s", src);
	if (written < 0 || (size_t)written >= dst_sz) {
		ddloge(TAG, "%s path is too long: \"%s\"", what, src);
		return ENAMETOOLONG;
	}
	return OK;
}

static enum IO_MODES file_or_dir_exists(const char *path) {
	if (!path || !path[0])
		return not_selected;

	struct stat stats;
	if (stat(path, &stats) != 0)
		return not_selected;

	if (S_ISREG(stats.st_mode))
		return single_img_file;

	if (S_ISDIR(stats.st_mode))
		return input_img_dir;

	return not_selected;
}

static bool has_ext_ci(const char *path, const char *ext) {
	size_t path_len = strlen(path);
	size_t ext_len = strlen(ext);
	if (path_len < ext_len)
		return false;
	const char *p = path + path_len - ext_len;
	for (size_t i = 0; i < ext_len; i++) {
		if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i]))
			return false;
	}
	return true;
}

static bool is_video_file(const char *path) {
	if (!path)
		return false;
	return has_ext_ci(path, ".mp4") ||
	       has_ext_ci(path, ".mov") ||
	       has_ext_ci(path, ".mkv") ||
	       has_ext_ci(path, ".avi") ||
	       has_ext_ci(path, ".webm");
}

static errno_t organize_input(const char *input_path, img_io_conf_t *iio_conf) {
	if (iio_conf->io_mode != not_selected) {
		ddloge(TAG, "input specified multiple times (\"%s\")", input_path);
		return EINVAL;
	}

	switch (file_or_dir_exists(input_path)) {
	case single_img_file: {
		if (is_video_file(input_path)) {
			errno_t err = copy_path(iio_conf->input_filepath, sizeof(iio_conf->input_filepath), input_path, "input video");
			if (err != OK)
				return err;
			err = copy_path(iio_conf->input_img_dir, sizeof(iio_conf->input_img_dir), VIDEO_IMAGES_DIR_DEFAULT, "video images dir");
			if (err != OK)
				return err;
			iio_conf->io_mode = input_video_file;
			return OK;
		}
		errno_t err = copy_path(iio_conf->input_filepath, sizeof(iio_conf->input_filepath), input_path, "input file");
		if (err != OK)
			return err;
		iio_conf->io_mode = single_img_file;
		return OK;
	}
	case input_img_dir: {
		errno_t err = copy_path(iio_conf->input_img_dir, sizeof(iio_conf->input_img_dir), input_path, "input dir");
		if (err != OK)
			return err;
		iio_conf->io_mode = input_img_dir;
		return OK;
	}
	case not_selected:
	default:
		ddloge(TAG, "input file/dir \"%s\" does not exist", input_path ? input_path : "");
		return EINVAL;
	}
}

static errno_t ensure_dir(const char *path) {
	switch (file_or_dir_exists(path)) {
	case input_img_dir:
		return OK;
	case single_img_file:
		ddloge(TAG, "file \"%s\" exists instead of directory, can't create", path);
		return EINVAL;
	case not_selected:
		if (mkdir(path, 0777) == -1) {
			ddloge(TAG, "failed to create directory \"%s\": %s", path, strerror(errno));
			return errno ? errno : EINVAL;
		}
		ddlogw(TAG, "directory \"%s\" does not exist, created", path);
		return OK;
	default:
		return EINVAL;
	}
}

static errno_t ensure_parent_dir(const char *filepath) {
	const char *slash = strrchr(filepath, '/');
	if (!slash || slash == filepath)
		return OK;

	size_t dir_len = (size_t)(slash - filepath);
	char parent[STR_MAX_LEN + 1];
	if (dir_len >= sizeof(parent))
		return ENAMETOOLONG;

	memcpy(parent, filepath, dir_len);
	parent[dir_len] = '\0';
	return ensure_dir(parent);
}

static errno_t clear_dir(const char *path) {
    DIR *d = opendir(path);
    if (!d)
    	return EINVAL;

    struct dirent *e;
    char buf[STR_MAX_LEN * 2 + 2];

    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
        	continue;
        
        snprintf(buf, sizeof(buf), "%s/%s", path, e->d_name);
        
        if (remove(buf) != 0) { // Fails if buf is a non-empty directory
            clear_dir(buf);
            rmdir(buf);
        }
    }
    return closedir(d);
}

static errno_t organize_img_output(const char *output_dir) {
	errno_t err = ensure_dir(output_dir);
	if (err != OK)
		return err;

	char intermediate[STR_MAX_LEN + sizeof(INTERMEDIATE_IMAGES_SUBDIR) + 2];
	int written = snprintf(intermediate, sizeof(intermediate), "%s/%s",
		output_dir, INTERMEDIATE_IMAGES_SUBDIR);
	if (written < 0 || (size_t)written >= sizeof(intermediate)) {
		ddloge(TAG, "intermediate path overflowed for \"%s\"", output_dir);
		return ENAMETOOLONG;
	}
	
	if (ensure_dir(intermediate) != OK)
		return UNLUCKY;

	return clear_dir(intermediate);
}

static errno_t prepare_video_images(const char *input_video_path, const char *video_images_dir) {
	errno_t err = ensure_dir(TMP_DIR_DEFAULT);
	if (err != OK)
		return err;

	err = ensure_dir(video_images_dir);
	if (err != OK)
		return err;

	err = clear_dir(video_images_dir);
	if (err != OK)
		return err;

	return video_to_images(input_video_path, video_images_dir);
}

static errno_t init_default_conf(main_conf_t *conf) {
	img_io_conf_t *iio_conf = calloc(1, sizeof(img_io_conf_t));
	vision_conf_t *vconf = calloc(1, sizeof(vision_conf_t));
	if (!iio_conf || !vconf) {
		free(iio_conf);
		free(vconf);
		conf->img_io_conf = NULL;
		conf->vision_conf = NULL;
		ddloge(TAG, "out of memory allocating configuration");
		return ENOMEM;
	}

	conf->img_io_conf = iio_conf;
	conf->vision_conf = vconf;

	iio_conf->dim_coef = DIM_COEF_DEFAULT;
	iio_conf->io_mode = not_selected;
	snprintf(iio_conf->output_dir, sizeof(iio_conf->output_dir), "%s", OUTPUT_IMG_DIR_DEFAULT);
	snprintf(iio_conf->output_video_path, sizeof(iio_conf->output_video_path), "%s", OUTPUT_VIDEO_PATH_DEFAULT);

	*vconf = (vision_conf_t){
		.frame_size = {.x = 0, .y = 0},
		.fast9_threshold = FAST9_DEFAULT_THRESHOLD,
		.dbscan_conf = {
			.max_distance = 1,
			.min_cluster_size = DBSCAN_MIN_CLUSTER_SIZE_DEFAULT,
			.min_clusters_count_merge = DBSCAN_MIN_CLUSTERS_COUNT_MERGE_DEFAULT,
			.enable_geometric_filtering = DBSCAN_ENABLE_GEOMETRIC_FILTERING_DEFAULT,
		},
		.track_conf = {
			.max_distance = 1,
			.max_missed = TRACK_MAX_MISSED_DEFAULT,
			.deviation_squared_threshold = TRACK_DEVIATION_THRESHOLD_SQUARED_DEFAULT,
			.prediction_steps = TRACK_PREDICTION_STEPS_DEFAULT,
			.confidence_hardness = TRACK_CONFIDENCE_HARDNESS_DEFAULT,
			.reactivity_threshold = TRACK_REACTIVITY_THRESHOLD_DEFAULT,
			.relative_to_keypoints = TRACK_RELATIVE_TO_KEYPOINTS_DEFAULT,
		},
	};

	conf->dbg_lvl = 0;
	long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
	conf->nprocs = (ncpu > 1) ? (uint16_t)(ncpu - 1) : 1;

	return OK;
}

static int32_t parce_int(
	const char *optarg,
	int32_t bound0,
	int32_t bound1,
	int32_t default_val
) {
	if (!optarg || !optarg[0]) {
		ddloge(TAG, "empty integer argument, using default %d", default_val);
		return default_val;
	}
	errno = 0;
	char *endptr = NULL;
	long val = strtol(optarg, &endptr, 10);
	if (errno == ERANGE || endptr == optarg || *endptr != '\0' || val < bound0 || val > bound1) {
		ddloge(TAG, "invalid integer \"%s\" (expected %d..%d), using default %d",
			optarg, bound0, bound1, default_val);
		return default_val;
	}
	return (int32_t)val;
}

static inline void print_vconf(const vision_conf_t *vconf) {
	ddlogi(TAG, "vision config:\n\
fast9_threshold %u\n\
dbscan_max_distance %u\n\
dbscan_min_cluster_size %u\n\
dbscan_min_clusters_count_merge %u\n\
dbscan_enable_geometric_filtering %s\n\
track_max_distance %u\n\
track_max_missed %u\n\
track_deviation_squared_threshold %u\n\
track_prediction_steps %u\n\
track_confidence_hardness %.2f\n\
track_reactivity_threshold %u\n\
track_relative_to_keypoints %s",
		vconf->fast9_threshold,
		vconf->dbscan_conf.max_distance,
		vconf->dbscan_conf.min_cluster_size,
		vconf->dbscan_conf.min_clusters_count_merge,
		vconf->dbscan_conf.enable_geometric_filtering ? "on" : "off",
		vconf->track_conf.max_distance,
		vconf->track_conf.max_missed,
		vconf->track_conf.deviation_squared_threshold,
		vconf->track_conf.prediction_steps,
		vconf->track_conf.confidence_hardness,
		vconf->track_conf.reactivity_threshold,
		vconf->track_conf.relative_to_keypoints ? "on" : "off"
	);
}

static inline toml_datum_t cfg_lookup(toml_datum_t tab, const char *k1, const char *k2) {
	toml_datum_t d = toml_seek(tab, k1);
	if (d.type == TOML_UNKNOWN && k2)
		d = toml_get(tab, k2);
	return d;
}

static void cfg_get_u16_clamped(
	toml_datum_t tab,
	const char *k1,
	const char *k2,
	uint16_t min_v,
	uint16_t max_v,
	uint16_t *dst
) {
	toml_datum_t d = cfg_lookup(tab, k1, k2);
	if (d.type != TOML_INT64)
		return;

	int64_t v = d.u.int64;
	if (v < (int64_t)min_v) {
		ddlogw(TAG, "%s = %lld clamped to %u", k1, (long long)v, min_v);
		v = min_v;
	} else if (v > (int64_t)max_v) {
		ddlogw(TAG, "%s = %lld clamped to %u", k1, (long long)v, max_v);
		v = max_v;
	}
	*dst = (uint16_t)v;
}

static void cfg_get_u8_clamped(
	toml_datum_t tab,
	const char *k1,
	const char *k2,
	uint8_t min_v,
	uint8_t max_v,
	uint8_t *dst
) {
	uint16_t cur = *dst;
	cfg_get_u16_clamped(tab, k1, k2, min_v, max_v, &cur);
	*dst = (uint8_t)cur;
}

static errno_t cfg_get_f32_range(
	toml_datum_t tab,
	const char *k1,
	const char *k2,
	float *dst,
	float bound0,
	float bound1,
	bool inclusive_bounds,
	float default_val
) {
	toml_datum_t d = cfg_lookup(tab, k1, k2);
	double val = 0.0;
	if (d.type == TOML_FP64)
		val = d.u.fp64;
	else if (d.type == TOML_INT64)
		val = (double)d.u.int64;
	else
		return UNLUCKY;

	if (!isfinite(val)) {
		ddlogw(TAG, "ignoring non-finite value for %s", k1);
		*dst = default_val;
		return UNLUCKY;
	}
	bool out_of_range = inclusive_bounds
		? (val < bound0 || val > bound1)
		: (val <= bound0 || val >= bound1);
	if (out_of_range) {
		ddloge(TAG, "ignoring out of boundry (%f - %f) value for %s", bound0, bound1, k1);
		*dst = default_val;
		return UNLUCKY;
	}
	*dst = (float)val;
	return OK;
}

static errno_t cfg_get_f32(
	toml_datum_t tab,
	const char *k1,
	const char *k2,
	float *dst,
	float bound0,
	float bound1,
	float default_val
) {
	return cfg_get_f32_range(tab, k1, k2, dst, bound0, bound1, false, default_val);
}

static inline uint16_t diag_pct_to_px(uint16_t img_diagonal, float pct) {
	if (img_diagonal == 0 || pct <= 0.0f)
		return 1;
	double px = round((double)img_diagonal * (double)pct / 100.0);
	if (px < 1.0)
		return 1;
	if (px > (double)UINT16_MAX)
		return UINT16_MAX;
	return (uint16_t)px;
}

static errno_t load_vconf(
	const char *explicit_vconf_path,
	vision_conf_t *vconf,
	uint16_t img_diagonal
) {
	float dbscan_diag_pct = DBSCAN_MAX_DISTANCE_DIAGONAL_PERCENT_DEFAULT;
	float track_diag_pct = TRACK_MAX_DISTANCE_DIAGONAL_PERCENT_DEFAULT;

	const char *filepath = NULL;
	if (explicit_vconf_path) {
		if (access(explicit_vconf_path, F_OK) != 0) {
			ddloge(TAG, "specified vision config file \"%s\" not found", explicit_vconf_path);
			return EINVAL;
		}
		filepath = explicit_vconf_path;
	} else if (access(VCONF_PATH_DEFAULT, F_OK) == 0) {
		filepath = VCONF_PATH_DEFAULT;
	}

	if (filepath) {
		toml_result_t result = toml_parse_file_ex(filepath);
		if (!result.ok) {
			ddloge(TAG, "failed to parse TOML vision config \"%s\": %s", filepath, result.errmsg);
			toml_free(result);
			return EINVAL;
		}

		toml_datum_t t = result.toptab;

		cfg_get_u8_clamped(t, "fast9_threshold", "fast9.threshold", 0, UINT8_MAX, &vconf->fast9_threshold);

		cfg_get_f32(t, "dbscan.max_distance", "dbscan_max_distance", &dbscan_diag_pct, 0.0f, 100.0f, DBSCAN_MAX_DISTANCE_DIAGONAL_PERCENT_DEFAULT);
		cfg_get_u8_clamped(t, "dbscan.min_cluster_size", "dbscan_min_cluster_size", 1, UINT8_MAX, &vconf->dbscan_conf.min_cluster_size);
		cfg_get_u16_clamped(t, "dbscan.min_clusters_count_merge", "dbscan_min_clusters_count_merge", 0, UINT16_MAX, &vconf->dbscan_conf.min_clusters_count_merge);
		toml_datum_t d = cfg_lookup(t, "dbscan.enable_geometric_filtering", "dbscan_enable_geometric_filtering");
		if (d.type == TOML_BOOLEAN)
			vconf->dbscan_conf.enable_geometric_filtering = d.u.boolean;

		cfg_get_f32(t, "track.max_distance", "track_max_distance", &track_diag_pct, 0.0f, 100.0f, TRACK_MAX_DISTANCE_DIAGONAL_PERCENT_DEFAULT);
		cfg_get_u16_clamped(t, "track.max_missed", "track_max_missed", 0, UINT16_MAX, &vconf->track_conf.max_missed);
		cfg_get_u16_clamped(t, "track.deviation_squared_threshold", "track_deviation_squared_threshold", 0, UINT16_MAX, &vconf->track_conf.deviation_squared_threshold);
		cfg_get_u8_clamped(t, "track.prediction_steps", "track_prediction_steps", 0, TRACK_PREDICTION_STEPS_MAX, &vconf->track_conf.prediction_steps);
		cfg_get_f32_range(t, "track.confidence_hardness", "track_confidence_hardness", &vconf->track_conf.confidence_hardness, 0.0f, 100.0f, true, TRACK_CONFIDENCE_HARDNESS_DEFAULT);
		cfg_get_u8_clamped(t, "track.reactivity_threshold", "track_reactivity_threshold", 0, UINT8_MAX, &vconf->track_conf.reactivity_threshold);
		d = cfg_lookup(t, "track.relative_to_keypoints", "track_relative_to_keypoints");
		if (d.type == TOML_BOOLEAN)
			vconf->track_conf.relative_to_keypoints = d.u.boolean;

		toml_free(result);
		ddlogi(TAG, "loaded vision config from \"%s\"", filepath);
	}

	vconf->dbscan_conf.max_distance = diag_pct_to_px(img_diagonal, dbscan_diag_pct);
	vconf->track_conf.max_distance = diag_pct_to_px(img_diagonal, track_diag_pct);
	return OK;
}

static errno_t apply_opts(
	main_conf_t *conf,
	int argc, char **argv,
	const char **vconf_path_out
) {
	assert(conf && argc > 0 && argv && vconf_path_out);
	const char shortopts[] = ":c:j:i:o:d:h";
	img_io_conf_t *iio_conf = conf->img_io_conf;

	long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
	int32_t max_threads = (ncpu > 0 && ncpu <= UINT16_MAX) ? (int32_t)ncpu : 1;

	opterr = 0;
	optind = 1;
	int opt;
	while ((opt = getopt_long(argc, argv, shortopts, longopts, NULL)) != -1) {
		switch (opt) {
		case 'c':
			if (!optarg || !optarg[0]) {
				ddloge(TAG, "empty vision config path");
				return EINVAL;
			}
			*vconf_path_out = optarg;
			break;
		case 'j':
			conf->nprocs = (uint16_t)parce_int(optarg, 1, max_threads, conf->nprocs);
			break;
		case 'i':
			if (organize_input(optarg, iio_conf) != OK)
				return EINVAL;
			break;
		case 'o':
			if (copy_path(iio_conf->output_dir, sizeof(iio_conf->output_dir), optarg, "output_dir") != OK)
				return EINVAL;
			break;
		case 'd':
			iio_conf->dim_coef = (uint8_t)parce_int(optarg, 0, MAX_DIM_COEF, DIM_COEF_DEFAULT);
			break;
		case 'h':
			print_help();
			free_conf(conf);
			exit(0);
		case OPT_OUTPUT_VIDEO:
			if (copy_path(iio_conf->output_video_path, sizeof(iio_conf->output_video_path), optarg, "output_video") != OK)
				return EINVAL;
			break;
		case OPT_DBG_LVL:
			conf->dbg_lvl = (uint8_t)parce_int(optarg, 0, UINT8_MAX, 0);
			break;
		case ':':
			if (optopt)
				ddloge(TAG, "option -%c requires a value", optopt);
			else
				ddloge(TAG, "option \"%s\" requires a value", argv[optind - 1]);
			return EINVAL;
		case '?':
			if (optopt)
				ddloge(TAG, "unknown option -%c", optopt);
			else
				ddloge(TAG, "unknown option \"%s\"", argv[optind - 1]);
			return EINVAL;
		default:
			ddlogw(TAG, "unexpected getopt code %d", opt);
			return EINVAL;
		}
	}
	return OK;
}

void free_conf(main_conf_t *conf) {
	if (!conf)
		return;
	free(conf->img_io_conf);
	conf->img_io_conf = NULL;
	free(conf->vision_conf);
	conf->vision_conf = NULL;
}

static inline void print_info(const main_conf_t *conf) {
	printf("pretending on %u threads, but found no use for them yet"
#ifdef USE_SIMD
		", available instructions:"
	#if defined(__ARM_NEON) || defined(__ARM_NEON__)
		"\n\t__ARM_NEON__ (using)"
	#endif
	#ifdef __AARCH64_SIMD__
		"\n\t__AARCH64_SIMD__ (no use)"
	#endif
	#ifdef __AVX2__
		"\n\t__AVX2__ (not supported)"
	#elif defined(__SSE4_1__) || defined(__SSE2__)
		"\n\tSSE (not supported)"
	#endif
	#if !defined(__ARM_NEON) && !defined(__ARM_NEON__) && !defined(__AARCH64_SIMD__) && !defined(__AVX2__) && !defined(__SSE4_1__) && !defined(__SSE2__)
		" none"
	#endif
#endif
		"\n", conf->nprocs);

	if (conf->dbg_lvl >= 2)
		print_vconf(conf->vision_conf);
}

errno_t parse_conf(int argc, char **argv, main_conf_t *conf) {
	if (!conf || argc < 2 || !argv) {
		print_help();
		return EINVAL;
	}

	errno_t err = init_default_conf(conf);
	if (err != OK)
		return err;

	img_io_conf_t *iio_conf = conf->img_io_conf;
	vision_conf_t *vconf = conf->vision_conf;

	const char *vconf_path = NULL;
	if (apply_opts(conf, argc, argv, &vconf_path) != OK)
		return EINVAL;

	int leftovers = argc - optind;
	if (leftovers > 1 || (leftovers == 1 && iio_conf->io_mode != not_selected)) {
		ddloge(TAG, "too many positional arguments");
		print_help();
		return EINVAL;
	}
	if (leftovers == 1 && organize_input(argv[optind], iio_conf) != OK)
		return EINVAL;

	if (iio_conf->io_mode == not_selected) {
		ddloge(TAG, "couldn't choose input");
		return EINVAL;
	}

	if (iio_conf->io_mode == single_img_file)
		conf->dbg_lvl = 2;

	if (iio_conf->io_mode == input_video_file) {
		if (prepare_video_images(iio_conf->input_filepath, iio_conf->input_img_dir) != OK) {
			ddloge(TAG, "failed to prepare frames from video \"%s\"", iio_conf->input_filepath);
			return EINVAL;
		}
	}

	if (calculate_img_diagonal(iio_conf, &vconf->frame_size) != OK) {
		ddloge(TAG, "failed to read image dimensions from input");
		return EINVAL;
	}

	if (load_vconf(vconf_path, vconf, iio_conf->img_diagonal) != OK)
		return EINVAL;

	print_info(conf);

	if (organize_img_output(iio_conf->output_dir) != OK) {
		ddloge(TAG, "failed to prepare output directory \"%s\"", iio_conf->output_dir);
		return EINVAL;
	}
	if ((iio_conf->io_mode == input_img_dir || iio_conf->io_mode == input_video_file) &&
	    ensure_parent_dir(iio_conf->output_video_path) != OK) {
		ddloge(TAG, "failed to prepare parent directory for \"%s\"", iio_conf->output_video_path);
		return EINVAL;
	}

	return OK;
}
