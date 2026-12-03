#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "defs.h"
#include "my_vector.h"
#include "vision.h"

#define TAG "dbscan "

#define DBSCAN_STACK_PTS_CAP   2048
#define DBSCAN_STACK_CELLS_CAP 4096
#define DBSCAN_MAX_GRID_CELLS  65536
#define DBSCAN_GRID_MIN_PTS    32


typedef struct {
	uint32_t min_x;
	uint32_t min_y;
	uint32_t cell_size;
	uint32_t grid_w;
	uint32_t grid_h;
	uint32_t num_cells;
	uint32_t *cell_offsets;
	uint32_t *sorted_indices;
	bool enabled;
} dbscan_grid_t;


static size_t get_neighbors_linear(
	const pixel_coord_t *pts,
	const size_t n,
	const size_t index,
	const int32_t max_dist_sq,
	uint32_t *neighbors
) {
	const int32_t px = (int32_t)pts[index].x;
	const int32_t py = (int32_t)pts[index].y;
	size_t count = 0;

	for (size_t i = 0; i < n; i++) {
		if (i == index)
			continue;
		int32_t dx = px - (int32_t)pts[i].x;
		int32_t dy = py - (int32_t)pts[i].y;
		if (dx * dx + dy * dy <= max_dist_sq)
			neighbors[count++] = (uint32_t)i;
	}
	return count;
}


static size_t get_neighbors_grid(
	const pixel_coord_t *pts,
	const size_t index,
	const int32_t max_dist_sq,
	const dbscan_grid_t *grid,
	uint32_t *neighbors
) {
	const int32_t px = (int32_t)pts[index].x;
	const int32_t py = (int32_t)pts[index].y;
	const uint32_t cx = ((uint32_t)px - grid->min_x) / grid->cell_size;
	const uint32_t cy = ((uint32_t)py - grid->min_y) / grid->cell_size;

	const uint32_t x0 = (cx > 0) ? (cx - 1) : 0;
	const uint32_t y0 = (cy > 0) ? (cy - 1) : 0;
	const uint32_t x1 = (cx + 1 < grid->grid_w) ? (cx + 1) : (grid->grid_w - 1);
	const uint32_t y1 = (cy + 1 < grid->grid_h) ? (cy + 1) : (grid->grid_h - 1);

	const uint32_t *offsets = grid->cell_offsets;
	const uint32_t *sorted = grid->sorted_indices;
	size_t count = 0;

	for (uint32_t ny = y0; ny <= y1; ny++) {
		uint32_t row_base = ny * grid->grid_w;
		for (uint32_t nx = x0; nx <= x1; nx++) {
			uint32_t cell = row_base + nx;
			uint32_t start = offsets[cell];
			uint32_t end = offsets[cell + 1];
			for (uint32_t k = start; k < end; k++) {
				uint32_t other_idx = sorted[k];
				if (other_idx == (uint32_t)index)
					continue;
				int32_t dx = px - (int32_t)pts[other_idx].x;
				int32_t dy = py - (int32_t)pts[other_idx].y;
				if (dx * dx + dy * dy <= max_dist_sq)
					neighbors[count++] = other_idx;
			}
		}
	}
	return count;
}


static inline size_t get_neighbors(
	const pixel_coord_t *pts,
	const size_t n,
	const size_t index,
	const int32_t max_dist_sq,
	const dbscan_grid_t *grid,
	uint32_t *neighbors
) {
	if (grid->enabled)
		return get_neighbors_grid(pts, index, max_dist_sq, grid, neighbors);
	return get_neighbors_linear(pts, n, index, max_dist_sq, neighbors);
}


/**
 * @brief Expands a DBSCAN cluster from starting point using reusable BFS buffers.
 * @return true if a new cluster was created, false if point was classified as noise.
 */
static bool expand_cluster(
	const size_t index,
	const int32_t max_dist_sq,
	const uint8_t min_cluster_size,
	const pixel_coord_t *pts,
	const size_t n,
	const dbscan_grid_t *grid,
	clusters_context_t *cctx,
	uint32_t *seeds,
	uint32_t *neighbors
) {
	size_t seeds_size = get_neighbors(pts, n, index, max_dist_sq, grid, seeds);

	// Core point check: if not enough neighbors, classify as noise
	if (seeds_size < min_cluster_size) {
		cctx->ids[index] = DBSCAN_POINT_NOISE;
		return false;
	}

	const uint16_t cluster_id = cctx->unique_count;
	cctx->ids[index] = cluster_id;
	for (size_t i = 0; i < seeds_size; i++) {
		cctx->ids[seeds[i]] = cluster_id;
	}

	// BFS queue traversal; seeds_size grows as unclassified neighbors are discovered
	for (size_t seed_idx = 0; seed_idx < seeds_size; seed_idx++) {
		uint32_t current_index = seeds[seed_idx];
		size_t n_count = get_neighbors(pts, n, current_index, max_dist_sq, grid, neighbors);

		if (n_count >= min_cluster_size) {
			for (size_t j = 0; j < n_count; j++) {
				uint32_t n_index = neighbors[j];
				uint16_t cur_id = cctx->ids[n_index];

				if (cur_id == DBSCAN_CLUSTER_POINT_UNCLASSIFIED) {
					cctx->ids[n_index] = cluster_id;
					seeds[seeds_size++] = n_index;
				} else if (cur_id == DBSCAN_POINT_NOISE) {
					cctx->ids[n_index] = cluster_id;
				}
			}
		}
	}

	return true;
}


typedef struct {
	uint32_t sum_x;
	uint32_t sum_y;
	uint32_t count;
	uint16_t min_x;
	uint16_t max_x;
	uint16_t min_y;
	uint16_t max_y;
} cluster_stat_t;


static errno_t calculate_and_filter_cluster_centers(
	clusters_context_t *cctx,
	const vector_t *keypoints,
	const vision_conf_t *vconf,
	const uint8_t dbg_lvl
) {
	if (!keypoints || !cctx || cctx->unique_count == 0 || !cctx->ids || !cctx->centers) {
		return EINVAL;
	}

	cluster_stat_t stats_stack[256];
	cluster_stat_t *stats = stats_stack;
	if (cctx->unique_count > 256) {
		stats = (cluster_stat_t *)calloc(cctx->unique_count, sizeof(cluster_stat_t));
		if (!stats)
			return ENOMEM;
	} else {
		memset(stats, 0, cctx->unique_count * sizeof(cluster_stat_t));
	}

	for (uint16_t g = 0; g < cctx->unique_count; g++) {
		stats[g].min_x = 0xFFFF;
		stats[g].min_y = 0xFFFF;
	}

	const pixel_coord_t *pts = (const pixel_coord_t *)keypoints->data;
	const size_t n = keypoints->size;
	const uint16_t *ids = cctx->ids;
	const uint16_t unique_count = cctx->unique_count;

	// First pass: collect per-cluster bounding boxes and coordinate sums
	for (size_t i = 0; i < n; i++) {
		uint16_t id = ids[i];
		if (id >= unique_count)
			continue;

		uint16_t px = pts[i].x;
		uint16_t py = pts[i].y;
		cluster_stat_t *st = &stats[id];

		st->sum_x += px;
		st->sum_y += py;
		st->count++;

		if (px < st->min_x) st->min_x = px;
		if (px > st->max_x) st->max_x = px;
		if (py < st->min_y) st->min_y = py;
		if (py > st->max_y) st->max_y = py;
	}

	const uint16_t max_w = (uint16_t)(vconf->frame_size.x * 4 / 10);
	const uint16_t max_h = (uint16_t)(vconf->frame_size.y * 4 / 10);
	const bool geo_filter = vconf->dbscan_conf.enable_geometric_filtering;

	// Second pass: optional geometric filtering and centroid calculation
	for (uint16_t g = 0; g < unique_count; g++) {
		if (stats[g].count == 0)
			continue;

		uint16_t cluster_w = stats[g].max_x - stats[g].min_x + 1;
		uint16_t cluster_h = stats[g].max_y - stats[g].min_y + 1;

		bool is_too_large = (cluster_w > max_w) || (cluster_h > max_h);
		bool is_too_eccentric = (cluster_w * 2 > cluster_h * 7) || (cluster_h * 2 > cluster_w * 7);

		if (geo_filter && (is_too_large || is_too_eccentric)) {
			if (dbg_lvl >= 2)
				ddlogw(TAG, "cluster %d filtered out (W:%d, H:%d)%s%s.", g, cluster_w, cluster_h,
					is_too_large ? " too_large" : "", is_too_eccentric ? " too_eccentric" : "");
		} else {
			pixel_coord_t valid_center = {
				.x = (uint16_t)(stats[g].sum_x / stats[g].count),
				.y = (uint16_t)(stats[g].sum_y / stats[g].count)
			};

			vector_push_back(cctx->centers, &valid_center);

			if (dbg_lvl >= 2)
				ddlogi(TAG, "cluster %d center calculated: x=%d, y=%d", g, valid_center.x, valid_center.y);
		}
	}

	if (stats != stats_stack)
		free(stats);
	return OK;
}


// Internal recursive function to allow merging centers without infinite recursion
static clusters_context_t dbscan_core(
	const vector_t *keypoints,
	vision_conf_t *vconf,
	const uint8_t dbg_lvl,
	uint16_t min_clusters_count_merge
) {
	assert(vconf);
	if (!keypoints || keypoints->size == 0)
		return (clusters_context_t){0};

	const size_t n = keypoints->size;
	const pixel_coord_t *pts = (const pixel_coord_t *)keypoints->data;
	dbscan_conf_t dconf = vconf->dbscan_conf;

	clusters_context_t cctx = {
		.ids = (uint16_t *)malloc(n * sizeof(uint16_t)),
		.unique_count = 0,
		.centers = NULL
	};
	if (!cctx.ids)
		return (clusters_context_t){0};

	// Fill with DBSCAN_CLUSTER_POINT_UNCLASSIFIED (0xFFFF) via fast memset
	memset(cctx.ids, 0xFF, n * sizeof(uint16_t));

	uint16_t max_distance = dconf.max_distance;
	if (max_distance == 0)
		max_distance = 1;
	const int32_t max_dist_sq = (int32_t)max_distance * (int32_t)max_distance;

	// Reusable BFS scratch buffers (allocated once per dbscan_core call)
	uint32_t seeds_stack[DBSCAN_STACK_PTS_CAP];
	uint32_t neighbors_stack[DBSCAN_STACK_PTS_CAP];
	uint32_t *seeds = seeds_stack;
	uint32_t *neighbors = neighbors_stack;

	if (n > DBSCAN_STACK_PTS_CAP) {
		seeds = (uint32_t *)malloc(n * sizeof(uint32_t));
		neighbors = (uint32_t *)malloc(n * sizeof(uint32_t));
		if (!seeds || !neighbors) {
			free(seeds);
			free(neighbors);
			free(cctx.ids);
			return (clusters_context_t){0};
		}
	}

	// Build uniform spatial grid for O(N) neighbor queries when point count warrants it
	uint32_t offsets_stack[DBSCAN_STACK_CELLS_CAP + 1];
	uint32_t cursor_stack[DBSCAN_STACK_CELLS_CAP];
	uint32_t sorted_stack[DBSCAN_STACK_PTS_CAP];
	uint32_t *cell_offsets = NULL;
	uint32_t *cell_cursor = NULL;
	uint32_t *sorted_indices = NULL;

	dbscan_grid_t grid = {.enabled = false};

	if (n >= DBSCAN_GRID_MIN_PTS) {
		uint16_t min_x = pts[0].x, max_x = pts[0].x;
		uint16_t min_y = pts[0].y, max_y = pts[0].y;
		for (size_t i = 1; i < n; i++) {
			if (pts[i].x < min_x) min_x = pts[i].x;
			else if (pts[i].x > max_x) max_x = pts[i].x;
			if (pts[i].y < min_y) min_y = pts[i].y;
			else if (pts[i].y > max_y) max_y = pts[i].y;
		}

		uint32_t cell_size = (uint32_t)max_distance;
		uint32_t grid_w = ((uint32_t)(max_x - min_x) / cell_size) + 1;
		uint32_t grid_h = ((uint32_t)(max_y - min_y) / cell_size) + 1;
		uint64_t total_cells = (uint64_t)grid_w * (uint64_t)grid_h;

		if (total_cells <= DBSCAN_MAX_GRID_CELLS) {
			uint32_t num_cells = (uint32_t)total_cells;
			cell_offsets = (num_cells <= DBSCAN_STACK_CELLS_CAP)
				? offsets_stack
				: (uint32_t *)malloc((num_cells + 1) * sizeof(uint32_t));
			cell_cursor = (num_cells <= DBSCAN_STACK_CELLS_CAP)
				? cursor_stack
				: (uint32_t *)malloc(num_cells * sizeof(uint32_t));
			sorted_indices = (n <= DBSCAN_STACK_PTS_CAP)
				? sorted_stack
				: (uint32_t *)malloc(n * sizeof(uint32_t));

			if (cell_offsets && cell_cursor && sorted_indices) {
				memset(cell_offsets, 0, (num_cells + 1) * sizeof(uint32_t));

				// Pass 1: histogram point counts per cell
				for (size_t i = 0; i < n; i++) {
					uint32_t cx = ((uint32_t)pts[i].x - min_x) / cell_size;
					uint32_t cy = ((uint32_t)pts[i].y - min_y) / cell_size;
					cell_offsets[cy * grid_w + cx + 1]++;
				}

				// Pass 2: prefix sum
				for (uint32_t c = 1; c <= num_cells; c++) {
					cell_offsets[c] += cell_offsets[c - 1];
				}
				memcpy(cell_cursor, cell_offsets, num_cells * sizeof(uint32_t));

				// Pass 3: scatter point indices into cell buckets
				for (size_t i = 0; i < n; i++) {
					uint32_t cx = ((uint32_t)pts[i].x - min_x) / cell_size;
					uint32_t cy = ((uint32_t)pts[i].y - min_y) / cell_size;
					uint32_t cell = cy * grid_w + cx;
					sorted_indices[cell_cursor[cell]++] = (uint32_t)i;
				}

				grid = (dbscan_grid_t){
					.min_x = min_x,
					.min_y = min_y,
					.cell_size = cell_size,
					.grid_w = grid_w,
					.grid_h = grid_h,
					.num_cells = num_cells,
					.cell_offsets = cell_offsets,
					.sorted_indices = sorted_indices,
					.enabled = true
				};
			}
		}
	}

	for (size_t i = 0; i < n; i++) {
		if (cctx.ids[i] == DBSCAN_CLUSTER_POINT_UNCLASSIFIED) {
			if (cctx.unique_count >= DBSCAN_CLUSTER_MAX_UNIQUE_COUNT)
				break;
			if (expand_cluster(i, max_dist_sq, dconf.min_cluster_size, pts, n, &grid, &cctx, seeds, neighbors)) {
				cctx.unique_count++;
			}
		}
	}

	if (cell_offsets && cell_offsets != offsets_stack) free(cell_offsets);
	if (cell_cursor && cell_cursor != cursor_stack) free(cell_cursor);
	if (sorted_indices && sorted_indices != sorted_stack) free(sorted_indices);
	if (n > DBSCAN_STACK_PTS_CAP) {
		free(seeds);
		free(neighbors);
	}

	if (cctx.unique_count == 0)
		return cctx;

	cctx.centers = vector_create(cctx.unique_count, sizeof(pixel_coord_t));
	if (!cctx.centers) {
		ddloge(TAG, "failed to calloc centers vector");
		return cctx;
	}

	calculate_and_filter_cluster_centers(&cctx, keypoints, vconf, dbg_lvl);

	// --- SECONDARY DBSCAN: MERGE CLOUDS OF CENTERS ---
	if (min_clusters_count_merge && cctx.centers->size > min_clusters_count_merge) {
		if (dbg_lvl) {
			ddlogw(TAG, "too many centers (%zu). Running secondary DBSCAN to merge them...", cctx.centers->size);
		}

		// Backup vconf fields to temporarily override them for centers merging
		dbscan_conf_t orig_dconf = vconf->dbscan_conf;

		vconf->dbscan_conf.min_cluster_size = 1;
		vconf->dbscan_conf.enable_geometric_filtering = false;
		vconf->dbscan_conf.max_distance = orig_dconf.max_distance * 2;

		// Call core recursively on the centers vector. min_clusters_count_merge = 0 prevents infinite recursion
		clusters_context_t merged_cctx = dbscan_core(cctx.centers, vconf, dbg_lvl, 0);

		// Restore original dbscan_conf
		vconf->dbscan_conf = orig_dconf;

		vector_destroy(cctx.centers);
		cctx.centers = merged_cctx.centers;

		free(merged_cctx.ids);
	}

	return cctx;
}


clusters_context_t dbscan(
	const vector_t *keypoints,
	vision_conf_t *vconf,
	const uint8_t dbg_lvl
) {
	return dbscan_core(keypoints, vconf, dbg_lvl, vconf->dbscan_conf.min_clusters_count_merge);
}
