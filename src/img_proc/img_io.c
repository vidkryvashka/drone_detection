#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <dirent.h>
#include <math.h>
#include <assert.h>
#include "defs.h"

#define STB_IMAGE_IMPLEMENTATION
#include "foreign/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "foreign/stb_image_write.h"

#include "defs.h"
#include "my_vector.h"
#include "img_io.h"
#include "vision.h"
#if defined(USE_SIMD) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
	#include <arm_neon.h>
#endif

#define TAG "img_io "


image_t* image_load(
	const char *input_filepath,
	const enum CHANNELS channel
) {
	image_t* img = malloc(sizeof(image_t));
	if (!img) {
		ddloge(TAG, "malloc image_t failed");
		return NULL;
	}

	int w = 0, h = 0, ch = 0;
	img->pixels = stbi_load(input_filepath, &w, &h, &ch, channel);
	img->width = (uint16_t)w;
	img->height = (uint16_t)h;
	img->channel = channel;

	if (!img->pixels) {
		ddloge(TAG, "stbi_load %s failed", input_filepath);
		free(img);
		return NULL;
	}
	return img;
}


errno_t calculate_img_diagonal(
	img_io_conf_t *iio_conf,
	pixel_coord_t *frame_size
) {
	assert(iio_conf);
	if (iio_conf->img_diagonal > 0)
		return OK;

	int w = 0, h = 0, comp = 0;
	if (iio_conf->io_mode == single_img_file) {
		if (iio_conf->input_filepath[0] && stbi_info(iio_conf->input_filepath, &w, &h, &comp)) {
			double diag = sqrt((double)w * w + (double)h * h);
			iio_conf->img_diagonal = (uint16_t)round(diag);
			if (frame_size) {
				frame_size->x = (uint16_t)w;
				frame_size->y = (uint16_t)h;
			}
			return OK;
		}
	} else if (iio_conf->io_mode == input_img_dir || iio_conf->io_mode == input_video_file) {
		if (iio_conf->input_img_dir[0]) {
			vector_t *files = get_filepathes_from_dir(iio_conf->input_img_dir);
			if (files && files->size > 0) {
				str_t *f0 = (str_t *)vector_get(files, 0);
				char first_path[STR_MAX_LEN * 2 + 2];
				snprintf(first_path, sizeof(first_path), "%s/%s", iio_conf->input_img_dir, f0->name);
				if (stbi_info(first_path, &w, &h, &comp)) {
					double diag = sqrt((double)w * w + (double)h * h);
					iio_conf->img_diagonal = (uint16_t)round(diag);
					if (frame_size) {
						frame_size->x = (uint16_t)w;
						frame_size->y = (uint16_t)h;
					}
				}
				vector_destroy(files);
				if (iio_conf->img_diagonal > 0)
					return OK;
			}
			if (files)
				vector_destroy(files);
		}
	}

	return ENOENT;
}


image_t* image_create(
	const uint16_t width,
	const uint16_t height,
	const enum CHANNELS channel
) {
	image_t* img = (image_t*)malloc(sizeof(image_t));
	if (!img) {
		ddloge(TAG, "malloc image_t failed");
		return NULL;
	}

	img->width = width;
	img->height = height;
	img->channel = channel;

	size_t buffer_size = (size_t)width * height * channel;

	img->pixels = (uint8_t*)calloc(buffer_size, sizeof(uint8_t));

	if (!img->pixels) {
		ddloge(TAG, "pixels calloc failed");
		free(img);
		return NULL;
	}

	return img;
}


static bool is_numbered_img_file(
	const char *filename
) {
	if (!filename)
		return false;

	int num = 0;
	int chars_consumed = 0;

	if (sscanf(filename, "%d.jpg%n", &num, &chars_consumed) == 1 && chars_consumed == (int)strlen(filename))
		return true;

	chars_consumed = 0;
	if (sscanf(filename, "%d.png%n", &num, &chars_consumed) == 1 && chars_consumed == (int)strlen(filename))
		return true;

	return false;
}

static int compare_string_pointers(const void *a, const void *b) {
	const str_t *file_a = (const str_t *)a;
	const str_t *file_b = (const str_t *)b;

	int num_a = atoi(file_a->name);
	int num_b = atoi(file_b->name);

	return (num_a > num_b) - (num_a < num_b);
}

static void vector_print_strs(vector_t *vec) {
	ddlogi(TAG, "size %zu:", vec->size);
	for (size_t i = 0; i < vec->size; i++) {
		str_t *str = (str_t*)vector_get(vec, i);
		if (str)
			printf("%s ", str->name);
	}
	printf("\n");
}

vector_t *get_filepathes_from_dir(
	const char *img_dir
) {
	DIR *dir = opendir(img_dir);
	if (!dir) {
		ddloge(TAG, "couldn't open %s", img_dir);
		return NULL;
	}
	struct dirent *de;
	vector_t *filenames = vector_create(VECTOR_DEFAULT_INIT_CAPACITY, sizeof(str_t));
	if (!filenames) {
		ddloge(TAG, "couldn't vector_create");
		goto get_filepathes_from_dir_fail;
	}

	while ((de = readdir(dir)))
		if (is_numbered_img_file(de->d_name)) {
			str_t f_item;
			snprintf(f_item.name, sizeof(f_item.name), "%s", de->d_name);
			if (vector_push_back(filenames, &f_item) != OK)
				goto get_filepathes_from_dir_fail;
		}
	closedir(dir);

	if (filenames && filenames->size > 1 && filenames->data)
		qsort(
			filenames->data,
			filenames->size,
			filenames->sizeof_element,
			compare_string_pointers
		);
	else if (!filenames || !filenames->data)
		ddloge(TAG, "didn't qsort filenames");

	return filenames;

get_filepathes_from_dir_fail:
	closedir(dir);
	vector_destroy(filenames);
	return NULL;
}


errno_t image_save_jpg(
	const char* input_filepath,
	const char* output_dir,
	const image_t* img,
	const uint8_t dbg_lvl
) {
	assert(img && img->pixels && input_filepath && output_dir);

	const char *last_slash = strrchr(input_filepath, '/');
	const char *pure_filename = (last_slash != NULL) ? (last_slash + 1) : input_filepath;

	size_t dir_len = strlen(output_dir);
	const char *separator = "";

	if (dir_len > 0 && output_dir[dir_len - 1] != '/')
		separator = "/";

	size_t needed_size = dir_len + strlen(separator)
		+ strlen(INTERMEDIATE_IMAGES_SUBDIR) + 1 + strlen(pure_filename) + 1;

	char custom_output_file_path[needed_size];
	snprintf(custom_output_file_path, needed_size, "%s%s%s/%s",
		output_dir, separator, INTERMEDIATE_IMAGES_SUBDIR, pure_filename);

	if (stbi_write_jpg(custom_output_file_path, img->width, img->height, img->channel, img->pixels, 0)) {
		if (dbg_lvl >= 2)
			ddlogi(TAG, "saved to \033[0;32m%s\033[0;0m", custom_output_file_path);
		return OK;
	}

	ddloge(TAG, "couldn't stbi_write_jpg %s", custom_output_file_path);
	return EIO;
}


errno_t image_free(
	image_t* img
) {
	assert(img);
	stbi_image_free(img->pixels);
	free(img);
	return OK;
}


errno_t image_gray_to_rgb(
	image_t *img
) {
	assert(img && img->pixels);

	if (img->channel == RGB || img->channel == RGBA) {
		return OK; 
	}

	if (img->channel != GRAY) {
		ddloge(TAG, "unsupported source channel count: %d", img->channel);
		return ENOTSUP;
	}

	size_t pixel_count = (size_t)img->width * img->height;
	size_t new_buffer_size = pixel_count * RGB;

	uint8_t *rgb_pixels = (uint8_t *)malloc(new_buffer_size);
	if (!rgb_pixels) {
		ddloge(TAG, "malloc failed for GRAY->RGB conversion");
		return ENOMEM;
	}

	size_t i = 0;
#if defined(USE_SIMD) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
	for (; i + 16 <= pixel_count; i += 16) {
		uint8x16_t gray = vld1q_u8(img->pixels + i);
		uint8x16x3_t rgb = { gray, gray, gray };
		vst3q_u8(rgb_pixels + i * 3, rgb);
	}
#endif
	for (; i < pixel_count; i++) {
		uint8_t gray_val = img->pixels[i];
		rgb_pixels[i * RGB + 0] = gray_val;
		rgb_pixels[i * RGB + 1] = gray_val;
		rgb_pixels[i * RGB + 2] = gray_val;
	}

	stbi_image_free(img->pixels);

	img->pixels = rgb_pixels;
	img->channel = RGB;

	return OK;
}


errno_t images_to_video(
	const char *output_img_dir,
	const char *output_video_path
) {
	assert(output_img_dir && output_video_path);

	char cmd[STR_MAX_LEN * 3 + 1];
	int written = snprintf(cmd, sizeof(cmd),
		"ffmpeg -framerate 24 -i \"%s/%s/%%d.jpg\" -c:v libx264 -pix_fmt yuv420p \"%s\" -y -hide_banner -loglevel error",
			output_img_dir, INTERMEDIATE_IMAGES_SUBDIR, output_video_path);

	if (written < 0 || (size_t)written >= sizeof(cmd)) {
		ddloge(TAG, "command buffer overflowed");
		return ENOMEM;
	}

	int ret = system(cmd);
	if (ret != 0) {
		ddloge(TAG, "failed to execute ffmpeg command (exit code %d) \n mb it is not installed", ret);
		return EIO;
	}
	ddlogi(TAG, "ffmpegged successfully");

	return OK;
}


errno_t video_to_images(
	const char *input_video_path,
	const char *output_img_dir
) {
	assert(input_video_path && output_img_dir);

	char cmd[STR_MAX_LEN * 3 + 64];
	int written = snprintf(cmd, sizeof(cmd),
		"ffmpeg -i \"%s\" -start_number 1 -q:v 2 \"%s/%%d.jpg\" -y -hide_banner -loglevel error",
		input_video_path, output_img_dir);

	if (written < 0 || (size_t)written >= sizeof(cmd)) {
		ddloge(TAG, "command buffer overflowed");
		return ENOMEM;
	}

	int ret = system(cmd);
	if (ret != 0) {
		ddloge(TAG, "failed to execute ffmpeg command (exit code %d) \n mb it is not installed", ret);
		return EIO;
	}
	ddlogi(TAG, "extracted frames from \"%s\" to \"%s\"", input_video_path, output_img_dir);

	return OK;
}


bool get_label_drone_coord(
	const img_io_conf_t *iio_conf,
	pixel_coord_t *out_coord
) {
	pixel_coord_t coord = {.x = 0, .y = 0};
	if (out_coord)
		*out_coord = coord;

	if (!iio_conf || !iio_conf->input_filepath[0] || !iio_conf->input_img_dir[0])
		return false;

	const char *last_slash = strrchr(iio_conf->input_filepath, '/');
	const char *pure_filename = (last_slash != NULL) ? (last_slash + 1) : iio_conf->input_filepath;

	int frame_num = 0;
	if (sscanf(pure_filename, "%d", &frame_num) != 1)
		return false;

	char json_filepath[STR_MAX_LEN + 32];
	snprintf(json_filepath, sizeof(json_filepath), "%s/labels/%d.json", iio_conf->input_img_dir, frame_num);

	FILE *file = fopen(json_filepath, "r");
	if (!file)
		return false;

	char buffer[4096];
	size_t bytes_read = fread(buffer, 1, sizeof(buffer) - 1, file);
	buffer[bytes_read] = '\0';
	fclose(file);

	if (!strstr(buffer, "\"title\": \"Drone\"") && !strstr(buffer, "\"title\":\"Drone\""))
		return true;

	char *x_ptr = strstr(buffer, "\"x\"");
	char *y_ptr = strstr(buffer, "\"y\"");
	char *w_ptr = strstr(buffer, "\"width\"");
	char *h_ptr = strstr(buffer, "\"height\"");

	if (x_ptr && y_ptr && w_ptr && h_ptr) {
		float x_val = 0.0f;
		float y_val = 0.0f;
		float w_val = 0.0f;
		float h_val = 0.0f;

		if (sscanf(x_ptr, "\"x\" : %f", &x_val) != 1) sscanf(x_ptr, "\"x\":%f", &x_val);
		if (sscanf(y_ptr, "\"y\" : %f", &y_val) != 1) sscanf(y_ptr, "\"y\":%f", &y_val);
		if (sscanf(w_ptr, "\"width\" : %f", &w_val) != 1) sscanf(w_ptr, "\"width\":%f", &w_val);
		if (sscanf(h_ptr, "\"height\" : %f", &h_val) != 1) sscanf(h_ptr, "\"height\":%f", &h_val);

		float cx = x_val + (w_val * 0.5f);
		float cy = y_val + (h_val * 0.5f);
		coord = (pixel_coord_t){
			.x = (cx > 0.0f) ? (uint16_t)cx : 0,
			.y = (cy > 0.0f) ? (uint16_t)cy : 0
		};
	}

	if (out_coord)
		*out_coord = coord;
	return true;
}


static inline void set_pixel_fast(
	uint8_t *pixels,
	const size_t base_idx,
	const enum CHANNELS channel,
	const uint8_t r,
	const uint8_t g,
	const uint8_t b,
	const uint8_t a
) {
	if (channel == RGB) {
		pixels[base_idx + 0] = r;
		pixels[base_idx + 1] = g;
		pixels[base_idx + 2] = b;
	} else if (channel == GRAY) {
		pixels[base_idx] = a;
	} else if (channel == RGBA) {
		pixels[base_idx + 0] = r;
		pixels[base_idx + 1] = g;
		pixels[base_idx + 2] = b;
		pixels[base_idx + 3] = a;
	}
}


errno_t locate_single_point_on_img(
	image_t *img,
	const pixel_coord_t pixel_coord,
	const uint32_t color,
	const uint16_t radius_px
) {
	assert(img && img->pixels);

	const uint8_t r = COLOR_R_DECODE(color);
	const uint8_t g = COLOR_G_DECODE(color);
	const uint8_t b = COLOR_B_DECODE(color);
	const uint8_t a = COLOR_A_DECODE(color);
	const enum CHANNELS ch = img->channel;
	const int32_t width = (int32_t)img->width;
	const int32_t height = (int32_t)img->height;
	const int32_t cx = (int32_t)pixel_coord.x;
	const int32_t cy = (int32_t)pixel_coord.y;

	// Fast path for single-pixel markers (radius_px <= 1: dx^2 + dy^2 < 1 holds only at (0, 0))
	if (radius_px <= 1) {
		if (radius_px == 1 && cx >= 0 && cx < width && cy >= 0 && cy < height) {
			size_t base_idx = ((size_t)cy * (size_t)width + (size_t)cx) * (size_t)ch;
			set_pixel_fast(img->pixels, base_idx, ch, r, g, b, a);
		}
		return OK;
	}

	const int32_t rad = (int32_t)radius_px;
	const int32_t r_squared = rad * rad;
	int32_t y_min = cy - rad;
	int32_t y_max = cy + rad;
	int32_t x_min = cx - rad;
	int32_t x_max = cx + rad;
	if (y_min < 0) y_min = 0;
	if (y_max >= height) y_max = height - 1;
	if (x_min < 0) x_min = 0;
	if (x_max >= width) x_max = width - 1;

	for (int32_t py = y_min; py <= y_max; py++) {
		int32_t dy = py - cy;
		int32_t dy2 = dy * dy;
		size_t row_base = (size_t)py * (size_t)width;
		for (int32_t px = x_min; px <= x_max; px++) {
			int32_t dx = px - cx;
			if (dx * dx + dy2 < r_squared) {
				size_t base_idx = (row_base + (size_t)px) * (size_t)ch;
				set_pixel_fast(img->pixels, base_idx, ch, r, g, b, a);
			}
		}
	}
	return OK;
}


errno_t locate_keypoints_on_img(
	image_t *img,
	const vector_t *keypoints,
	const uint32_t color
) {
	assert(img && img->pixels && keypoints);
	const uint8_t r = COLOR_R_DECODE(color);
	const uint8_t g = COLOR_G_DECODE(color);
	const uint8_t b = COLOR_B_DECODE(color);
	const uint8_t a = COLOR_A_DECODE(color);
	const enum CHANNELS ch = img->channel;
	const pixel_coord_t *pts = (const pixel_coord_t *)keypoints->data;

	for (size_t i = 0; i < keypoints->size; i++) {
		uint16_t px = pts[i].x;
		uint16_t py = pts[i].y;
		if (px < img->width && py < img->height) {
			size_t base_idx = ((size_t)py * img->width + px) * ch;
			set_pixel_fast(img->pixels, base_idx, ch, r, g, b, a);
		}
	}
	return OK;
}


errno_t dim_img(
	image_t *img,
	const uint8_t dim_coef
) {
	assert(img && img->pixels);

	size_t total_bytes = (size_t)img->width * img->height * img->channel;

	if (dim_coef == MAX_DIM_COEF)
		return OK;

	if (dim_coef == 0) {
		memset(img->pixels, 0, total_bytes);
		return OK;
	}

	size_t i = 0;
#if defined(USE_SIMD) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
	uint8x8_t v_coef = vdup_n_u8(dim_coef);
	for (; i + 16 <= total_bytes; i += 16) {
		uint8x16_t v = vld1q_u8(img->pixels + i);
		uint16x8_t low = vmull_u8(vget_low_u8(v), v_coef);
		uint16x8_t high = vmull_u8(vget_high_u8(v), v_coef);
		low = vshrq_n_u16(low, 4);
		high = vshrq_n_u16(high, 4);
		uint8x16_t res = vcombine_u8(vmovn_u16(low), vmovn_u16(high));
		vst1q_u8(img->pixels + i, res);
	}
#endif
	for (; i < total_bytes; i++)
		img->pixels[i] = (uint8_t)(((int)img->pixels[i] * dim_coef) / MAX_DIM_COEF);

	return OK;
}


static uint32_t generate_cluster_color(uint16_t cluster_id) {
	if (cluster_id == DBSCAN_POINT_NOISE) {
		// keep noise dim
		return COLOR_RGB_ENCODE(90, 90, 90); 
	}

	// keep this pretty
	static const uint32_t bright_palette[] = {
		neon_red,
		bright_lime,
		electric_blue,
		clear_yellow,
		magenta,
		bright_cian,
		flame_orange,
		light_violet,
		neon_mint,
		hot_pink,
		acid_shatrez,
		light_green
	};

	size_t palette_size = sizeof(bright_palette) / sizeof(bright_palette[0]);

	if (cluster_id < palette_size) {
		return bright_palette[cluster_id];
	}

	// shift the shades around the circle so that every next 12 clusters do not copy the previous ones exactly.
	uint32_t base_color = bright_palette[cluster_id % palette_size];
	
	uint8_t r = COLOR_R_DECODE(base_color);
	uint8_t g = COLOR_G_DECODE(base_color);
	uint8_t b = COLOR_B_DECODE(base_color);

	if (r < 130) r = 130 + (cluster_id * 13) % 115;
	if (g < 130) g = 130 + (cluster_id * 23) % 115;
	if (b < 130) b = 130 + (cluster_id * 33) % 115;

	return COLOR_RGB_ENCODE(r, g, b);
}


errno_t locate_clusters_on_img(
	image_t *img,
	const vector_t *keypoints,
	const void *cctx_vp,
	const bool enable_locate_clusters
) {
	assert(img && keypoints && cctx_vp);
	if (img->channel == GRAY && image_gray_to_rgb(img) != OK) {
		ddloge(TAG, "failed to convert image to RGB");
		return UNLUCKY;
	}

	clusters_context_t *cctx = (clusters_context_t*)cctx_vp;
	const pixel_coord_t *pts = (const pixel_coord_t *)keypoints->data;
	const uint16_t width = img->width;
	const uint16_t height = img->height;
	const enum CHANNELS ch = img->channel;

	if (cctx->ids) {
		for (size_t i = 0; i < keypoints->size; i++) {
			uint16_t px = pts[i].x;
			uint16_t py = pts[i].y;
			if (px >= width || py >= height)
				continue;

			uint32_t color = generate_cluster_color(cctx->ids[i]);
			size_t base_idx = ((size_t)py * width + px) * ch;
			set_pixel_fast(
				img->pixels, base_idx, ch,
				COLOR_R_DECODE(color), COLOR_G_DECODE(color),
				COLOR_B_DECODE(color), COLOR_A_DECODE(color)
			);
		}
	}

	if (enable_locate_clusters && cctx->centers) {
		const pixel_coord_t *centers = (const pixel_coord_t *)cctx->centers->data;
		for (size_t i = 0; i < cctx->centers->size; i++) {
			locate_single_point_on_img(img, centers[i], dim_blue, 3);
		}
	}

	return OK;
}


static errno_t draw_line_on_img(
	image_t *img,
	const pixel_coord_t start,
	const pixel_coord_t end,
	const uint32_t color
) {
	assert(img && img->pixels);

	// Bresenham algorithm for a 1-pixel line
	int32_t x0 = (int32_t)start.x;
	int32_t y0 = (int32_t)start.y;
	const int32_t x1 = (int32_t)end.x;
	const int32_t y1 = (int32_t)end.y;

	const int32_t dx = abs(x1 - x0);
	const int32_t dy = abs(y1 - y0);
	const int32_t sx = (x0 < x1) ? 1 : -1;
	const int32_t sy = (y0 < y1) ? 1 : -1;
	int32_t err = dx - dy;

	const int32_t width = (int32_t)img->width;
	const int32_t height = (int32_t)img->height;
	const enum CHANNELS ch = img->channel;
	const uint8_t r = COLOR_R_DECODE(color);
	const uint8_t g = COLOR_G_DECODE(color);
	const uint8_t b = COLOR_B_DECODE(color);
	const uint8_t a = COLOR_A_DECODE(color);

	while (true) {
		if (x0 >= 0 && x0 < width && y0 >= 0 && y0 < height) {
			size_t base_idx = ((size_t)y0 * (size_t)width + (size_t)x0) * (size_t)ch;
			set_pixel_fast(img->pixels, base_idx, ch, r, g, b, a);
		}

		if (x0 == x1 && y0 == y1) break;

		int32_t e2 = 2 * err;
		if (e2 > -dy) {
			err -= dy;
			x0 += sx;
		}
		if (e2 < dx) {
			err += dx;
			y0 += sy;
		}
	}

	return OK;
}


errno_t locate_tracks_on_img(
	image_t *img,
	const void *tracker_ctx_vp,
	uint16_t track_deviation_squared_threshold
) {
	assert(img);
	if (!tracker_ctx_vp)
		return EINVAL;
	tracker_context_t *tracker_ctx = (tracker_context_t*)tracker_ctx_vp;
	if (!tracker_ctx->active_tracks)
		return EINVAL;

	const track_t *tracks = (const track_t *)tracker_ctx->active_tracks->data;
	const size_t n_tracks = tracker_ctx->active_tracks->size;

	for (size_t i = 0; i < n_tracks; i++) {
		const track_t *trk = &tracks[i];
		if (trk->age > 1 && (trk->missed_frames == 0 || trk->is_most_deviated)) {
			if (trk->is_most_deviated) {
				// Historical path segment (previous -> current)
				draw_line_on_img(img, trk->previous, trk->current, red);
				locate_single_point_on_img(img, trk->current, red, 5);

				// Draw multi-step predicted trajectory curve only when motion stands out enough
				if (trk->show_prediction) {
					static const uint32_t curve_colors[] = {
						bright_lime,   // step 1
						bright_lime,   // step 2
						acid_shatrez,  // step 3
						clear_yellow,  // step 4
						flame_orange   // step 5
					};
					size_t num_colors = sizeof(curve_colors) / sizeof(curve_colors[0]);

					pixel_coord_t prev_pt = trk->current;
					uint8_t n_steps = trk->predicted_steps_count;
					for (uint8_t s = 0; s < n_steps && s < TRACK_PREDICTION_STEPS_MAX; s++) {
						pixel_coord_t curr_pt = trk->predicted_steps[s];
						uint32_t col = curve_colors[s % num_colors];

						// Draw trajectory curve segment
						draw_line_on_img(img, prev_pt, curr_pt, col);

						// Draw predicted waypoint marker along the curve
						uint16_t pt_radius = (s == 0) ? 4 : ((s < 3) ? 3 : 2);
						locate_single_point_on_img(img, curr_pt, col, pt_radius);

						prev_pt = curr_pt;
					}
				}
			} else if (trk->deviation_squared > track_deviation_squared_threshold) {
				draw_line_on_img(img, trk->previous, trk->current, dim_magenta);
				locate_single_point_on_img(img, trk->current, dim_magenta, 4);
			} else {
				draw_line_on_img(img, trk->previous, trk->current, light_violet);
				locate_single_point_on_img(img, trk->current, light_violet, 3);
			}
		}
	}
	return OK;
}
