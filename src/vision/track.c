#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "defs.h"
#include "vision.h"
#include "kalman.h"

#define TAG "track "

#define TRACK_STACK_CAP     256
#define PAIR_STACK_CAP      512
#define KP_STACK_PTS_CAP    2048
#define KP_STACK_CELLS_CAP  4096
#define KP_MAX_GRID_CELLS   65536
#define KP_GRID_MIN_PTS     32
#define KP_VOTE_MAX_BIN_R   24
#define KP_VOTE_MAX_DIM     (2 * KP_VOTE_MAX_BIN_R + 1)
#define KP_VOTE_MAX_SAMPLES 512

// Confidence & inertial lock tuning constants
#define CONF_EVIDENCE_MIN           0.16f
#define CONF_ALPHA_UP               0.25f
#define CONF_DECAY_LOCKED_STATIC    0.93f
#define CONF_DECAY_OTHER_STATIC     0.84f
#define CONF_DECAY_MISSED           0.85f
#define CONF_DECAY_GHOST            0.78f
#define CONF_ACQUIRE_THRESHOLD      0.20f
#define CONF_LOCK_KEEP_THRESHOLD    0.16f
#define CONF_PRIORITY_MATCH         0.35f
#define FRAME_EXIT_MARGIN_PX        12.0f


typedef struct {
	float hardness;
	float evidence_min;
	float alpha_up;
	float decay_locked_static;
	float decay_other_static;
	float decay_missed_mature;
	float decay_ghost;
	float innov_weight;
	float acquire_threshold;
	float lock_keep_threshold;
	float spatial_weight;
	float challenger_margin;
	float challenger_min_conf;
	uint16_t acquire_min_age;
	uint16_t acquire_min_consistent;
	uint16_t challenger_min_consistent;
} confidence_params_t;


static confidence_params_t build_confidence_params(float raw_hardness) {
	float h = (raw_hardness > 0.0f) ? raw_hardness : 0.0f;
	confidence_params_t cp = {0};
	cp.hardness = h;
	cp.decay_other_static = CONF_DECAY_OTHER_STATIC;

	if (h <= 0.0f) {
		cp.alpha_up = 0.45f;
		cp.decay_locked_static = CONF_DECAY_OTHER_STATIC;
		cp.decay_missed_mature = 0.50f;
		cp.decay_ghost = 0.0f;
		cp.acquire_min_age = 2;
		return cp;
	}

	float scale = 0.5f + 0.5f * h; // equals 1.0 at default hardness = 1.0
	float alpha = CONF_ALPHA_UP / (0.75f + 0.25f * h);
	if (alpha < 0.08f) alpha = 0.08f;
	else if (alpha > 0.45f) alpha = 0.45f;

	cp.evidence_min = fminf(0.45f, CONF_EVIDENCE_MIN * (0.6f + 0.4f * h));
	cp.alpha_up = alpha;
	cp.decay_locked_static = powf(CONF_DECAY_LOCKED_STATIC, 1.0f / scale);
	cp.decay_missed_mature = powf(CONF_DECAY_MISSED, 1.0f / scale);
	cp.decay_ghost = powf(CONF_DECAY_GHOST, 1.0f / scale);
	cp.innov_weight = 2.0f * h;
	cp.acquire_threshold = fminf(0.65f, CONF_ACQUIRE_THRESHOLD * scale);
	cp.lock_keep_threshold = fmaxf(0.08f, CONF_LOCK_KEEP_THRESHOLD / scale);
	cp.spatial_weight = 2.8f * h;
	cp.challenger_margin = fminf(0.45f, 0.25f * h);
	cp.challenger_min_conf = fminf(0.85f, 0.55f * sqrtf(h));
	cp.acquire_min_age = (uint16_t)(2 + (int)lroundf(fminf(4.0f, h)));
	cp.acquire_min_consistent = (uint16_t)lroundf(fminf(8.0f, 2.0f * h));
	cp.challenger_min_consistent = (uint16_t)lroundf(fminf(15.0f, 5.0f * h));
	return cp;
}


typedef struct {
	size_t track_idx;
	size_t center_idx;
	float dist_sq;
} match_pair_t;


static inline bool is_out_of_frame(
	const kalman_2d_t *kf,
	const pixel_coord_t frame_size
) {
	if (frame_size.x == 0 || frame_size.y == 0)
		return false;
	return (kf->kf_x.x < -FRAME_EXIT_MARGIN_PX ||
	        kf->kf_x.x > (float)frame_size.x + FRAME_EXIT_MARGIN_PX ||
	        kf->kf_y.x < -FRAME_EXIT_MARGIN_PX ||
	        kf->kf_y.x > (float)frame_size.y + FRAME_EXIT_MARGIN_PX);
}


static int compare_match_pairs(const void *a, const void *b) {
	float da = ((const match_pair_t *)a)->dist_sq;
	float db = ((const match_pair_t *)b)->dist_sq;
	return (da > db) - (da < db);
}


static void sort_match_pairs(
	match_pair_t *pairs,
	size_t count
) {
	if (count <= 1)
		return;
	if (count <= 32) {
		// Insertion sort is faster than qsort for small arrays
		for (size_t i = 1; i < count; i++) {
			match_pair_t key = pairs[i];
			size_t j = i;
			while (j > 0 && pairs[j - 1].dist_sq > key.dist_sq) {
				pairs[j] = pairs[j - 1];
				j--;
			}
			pairs[j] = key;
		}
	} else {
		qsort(pairs, count, sizeof(match_pair_t), compare_match_pairs);
	}
}


static int compare_floats(const void *a, const void *b) {
	float fa = *(const float *)a;
	float fb = *(const float *)b;
	return (fa > fb) - (fa < fb);
}


static void sort_floats(
	float *vals,
	size_t n
) {
	if (n <= 1)
		return;
	if (n <= 32) {
		for (size_t i = 1; i < n; i++) {
			float key = vals[i];
			size_t j = i;
			while (j > 0 && vals[j - 1] > key) {
				vals[j] = vals[j - 1];
				j--;
			}
			vals[j] = key;
		}
	} else {
		qsort(vals, n, sizeof(float), compare_floats);
	}
}


static float compute_median(
	float *vals,
	size_t n
) {
	if (n == 0)
		return 0.0f;
	if (n == 1)
		return vals[0];

	sort_floats(vals, n);
	if (n & 1)
		return vals[n >> 1];
	return 0.5f * (vals[(n >> 1) - 1] + vals[n >> 1]);
}


static void apply_measurement_to_track(
	track_t *trk,
	const pixel_coord_t *center,
	const uint16_t max_distance,
	const pixel_coord_t frame_size,
	const uint8_t prediction_steps
) {
	// Record prediction residual (innovation) before Kalman measurement update
	float innov_x = (float)center->x - trk->kf.kf_x.x;
	float innov_y = (float)center->y - trk->kf.kf_y.x;
	trk->last_innovation_sq = innov_x * innov_x + innov_y * innov_y;

	trk->previous = trk->current;
	trk->current = *center;

	// Save unquantized previous velocity before Kalman update
	trk->prev_vx = trk->kf.kf_x.v;
	trk->prev_vy = trk->kf.kf_y.v;

	kalman_2d_update(&trk->kf, (float)center->x, (float)center->y);

	trk->prev_dx = trk->dx;
	trk->prev_dy = trk->dy;
	trk->dx = (int16_t)roundf(trk->kf.kf_x.v);
	trk->dy = (int16_t)roundf(trk->kf.kf_y.v);

	// Estimate turning acceleration with exponential moving average and spike clamping
	if (trk->age >= 2) {
		float inst_ax = trk->kf.kf_x.v - trk->prev_vx;
		float inst_ay = trk->kf.kf_y.v - trk->prev_vy;
		float max_acc = (float)max_distance * 0.45f;
		if (inst_ax > max_acc) inst_ax = max_acc;
		else if (inst_ax < -max_acc) inst_ax = -max_acc;
		if (inst_ay > max_acc) inst_ay = max_acc;
		else if (inst_ay < -max_acc) inst_ay = -max_acc;

		trk->ax = 0.65f * trk->ax + 0.35f * inst_ax;
		trk->ay = 0.65f * trk->ay + 0.35f * inst_ay;
	} else {
		trk->ax = 0.0f;
		trk->ay = 0.0f;
	}

	trk->predicted_steps_count = prediction_steps;
	kalman_2d_get_predicted_trajectory_clamped(
		&trk->kf, trk->ax, trk->ay, frame_size, trk->predicted_steps, prediction_steps
	);
	trk->predicted_next = trk->predicted_steps[0];

	if (trk->age < UINT16_MAX)
		trk->age++;
	trk->missed_frames = 0;
}


static float compute_track_gate(
	const track_t *trk,
	const tracker_context_t *tracker,
	const float base_gate
) {
	bool is_locked = tracker->has_locked_target &&
	                 (trk->id == tracker->locked_track_id) &&
	                 (tracker->target_confidence >= CONF_PRIORITY_MATCH);
	float miss_clamped = (float)(trk->missed_frames < 4 ? trk->missed_frames : 4);
	float scale;

	if (is_locked) {
		scale = 1.25f + 0.35f * miss_clamped;
	} else if (trk->missed_frames > 0) {
		scale = 1.0f + 0.30f * miss_clamped;
	} else if (trk->age == 1) {
		// Bootstrap gate for brand-new tracks that still have v = 0
		scale = 1.55f;
	} else {
		scale = 1.0f;
	}

	if (scale > 2.3f)
		scale = 2.3f;
	return base_gate * scale;
}


static void match_priority_track(
	track_t *trk,
	const pixel_coord_t *centers,
	const size_t centers_count,
	bool *center_used,
	const float pred_x,
	const float pred_y,
	const float gate_sq,
	const uint16_t max_distance,
	const pixel_coord_t frame_size,
	const uint8_t prediction_steps,
	bool *updated_flag
) {
	int best_center_idx = -1;
	float best_cost = gate_sq;

	float vx = trk->kf.kf_x.v;
	float vy = trk->kf.kf_y.v;
	float v_sq = vx * vx + vy * vy;
	bool check_dir = (trk->missed_frames > 0 && v_sq > 2.25f);

	for (size_t i = 0; i < centers_count; i++) {
		if (center_used[i])
			continue;

		float dx = (float)centers[i].x - pred_x;
		float dy = (float)centers[i].y - pred_y;
		float dist_sq = dx * dx + dy * dy;
		if (dist_sq > gate_sq)
			continue;

		float cost = dist_sq;
		if (check_dir) {
			// When coasting, slightly penalize clusters lying behind the inertial direction
			float disp_x = (float)centers[i].x - (float)trk->current.x;
			float disp_y = (float)centers[i].y - (float)trk->current.y;
			float dot = disp_x * vx + disp_y * vy;
			if (dot < 0.0f)
				cost *= 1.5f;
		}

		if (cost < best_cost) {
			best_cost = cost;
			best_center_idx = (int)i;
		}
	}

	if (best_center_idx != -1) {
		apply_measurement_to_track(trk, &centers[best_center_idx], max_distance, frame_size, prediction_steps);
		*updated_flag = true;
		center_used[best_center_idx] = true;
	}
}


static void match_new_centers(
	tracker_context_t *tracker,
	const vector_t *new_centers,
	const size_t initial_tracks_count,
	const vision_conf_t *vconf,
	const confidence_params_t *cp,
	const uint8_t prediction_steps,
	bool *track_updated
) {
	assert(new_centers);
	const size_t centers_count = new_centers->size;
	if (centers_count == 0)
		return;

	const pixel_coord_t *centers = (const pixel_coord_t *)new_centers->data;
	const uint16_t max_distance = vconf->track_conf.max_distance;
	const pixel_coord_t frame_size = vconf->frame_size;
	const float base_gate = (float)(max_distance > 0 ? max_distance : 1);

	bool center_used_stack[TRACK_STACK_CAP];
	bool *center_used = center_used_stack;
	if (centers_count > TRACK_STACK_CAP) {
		center_used = (bool *)calloc(centers_count, sizeof(bool));
		if (!center_used)
			return;
	} else {
		memset(center_used, 0, centers_count * sizeof(bool));
	}

	if (initial_tracks_count > 0) {
		float pred_x_stack[TRACK_STACK_CAP];
		float pred_y_stack[TRACK_STACK_CAP];
		float gate_sq_stack[TRACK_STACK_CAP];
		float *pred_x = pred_x_stack;
		float *pred_y = pred_y_stack;
		float *gate_sq = gate_sq_stack;

		if (initial_tracks_count > TRACK_STACK_CAP) {
			pred_x = (float *)malloc(initial_tracks_count * sizeof(float));
			pred_y = (float *)malloc(initial_tracks_count * sizeof(float));
			gate_sq = (float *)malloc(initial_tracks_count * sizeof(float));
			if (!pred_x || !pred_y || !gate_sq) {
				free(pred_x);
				free(pred_y);
				free(gate_sq);
				if (center_used != center_used_stack)
					free(center_used);
				return;
			}
		}

		track_t *tracks = (track_t *)tracker->active_tracks->data;
		int locked_idx = -1;

		for (size_t j = 0; j < initial_tracks_count; j++) {
			track_t *trk = &tracks[j];
			float px = trk->kf.kf_x.x;
			float py = trk->kf.kf_y.x;
			if (trk->age >= 4 && trk->missed_frames == 0) {
				px += 0.35f * trk->ax;
				py += 0.35f * trk->ay;
			}
			pred_x[j] = px;
			pred_y[j] = py;

			float g = compute_track_gate(trk, tracker, base_gate);
			gate_sq[j] = g * g;

			if (tracker->has_locked_target && trk->id == tracker->locked_track_id)
				locked_idx = (int)j;
		}

		// --- STAGE 1: Cascade priority matching (locked target first, then high-confidence tracks) ---
		if (cp->hardness > 0.0f) {
			if (locked_idx != -1 && tracks[locked_idx].confidence >= cp->lock_keep_threshold) {
				match_priority_track(
					&tracks[locked_idx], centers, centers_count, center_used,
					pred_x[locked_idx], pred_y[locked_idx], gate_sq[locked_idx],
					max_distance, frame_size, prediction_steps, &track_updated[locked_idx]
				);
			}

			for (size_t j = 0; j < initial_tracks_count; j++) {
				if (track_updated[j])
					continue;
				if (tracks[j].confidence >= CONF_PRIORITY_MATCH) {
					match_priority_track(
						&tracks[j], centers, centers_count, center_used,
						pred_x[j], pred_y[j], gate_sq[j],
						max_distance, frame_size, prediction_steps, &track_updated[j]
					);
				}
			}
		}

		// --- STAGE 2: Global closest-pair matching for remaining tracks and centers ---
		match_pair_t pairs_stack[PAIR_STACK_CAP];
		match_pair_t *pairs = pairs_stack;
		size_t pair_cap = PAIR_STACK_CAP;
		size_t pair_count = 0;

		for (size_t j = 0; j < initial_tracks_count; j++) {
			if (track_updated[j])
				continue;

			float px = pred_x[j];
			float py = pred_y[j];
			float g_sq = gate_sq[j];
			// Small preference for established tracks over age==1 bootstrap tracks at equal distance
			float cost_bias = (tracks[j].age == 1) ? (base_gate * base_gate * 0.25f) : 0.0f;

			for (size_t i = 0; i < centers_count; i++) {
				if (center_used[i])
					continue;

				float dx = (float)centers[i].x - px;
				float dy = (float)centers[i].y - py;
				float dist_sq = dx * dx + dy * dy;
				if (dist_sq <= g_sq) {
					if (pair_count >= pair_cap) {
						size_t new_cap = pair_cap * 2;
						match_pair_t *new_buf;
						if (pairs == pairs_stack) {
							new_buf = (match_pair_t *)malloc(new_cap * sizeof(match_pair_t));
							if (new_buf)
								memcpy(new_buf, pairs_stack, pair_count * sizeof(match_pair_t));
						} else {
							new_buf = (match_pair_t *)realloc(pairs, new_cap * sizeof(match_pair_t));
						}
						if (!new_buf)
							break;
						pairs = new_buf;
						pair_cap = new_cap;
					}
					pairs[pair_count++] = (match_pair_t){
						.track_idx = j,
						.center_idx = i,
						.dist_sq = dist_sq + cost_bias
					};
				}
			}
		}

		sort_match_pairs(pairs, pair_count);

		for (size_t p = 0; p < pair_count; p++) {
			size_t j = pairs[p].track_idx;
			size_t i = pairs[p].center_idx;
			if (track_updated[j] || center_used[i])
				continue;

			apply_measurement_to_track(&tracks[j], &centers[i], max_distance, frame_size, prediction_steps);
			track_updated[j] = true;
			center_used[i] = true;
		}

		if (pairs != pairs_stack)
			free(pairs);
		if (initial_tracks_count > TRACK_STACK_CAP) {
			free(pred_x);
			free(pred_y);
			free(gate_sq);
		}
	}

	// --- STAGE 3: Spawn new tracks for unmatched centers ---
	bool ghost_active = (cp->hardness > 0.0f) &&
	                    tracker->has_locked_target &&
	                    tracker->ghost_missed_frames > 0 &&
	                    tracker->target_confidence >= 0.25f;
	float ghost_gate_sq = (base_gate * 2.2f) * (base_gate * 2.2f);

	for (size_t i = 0; i < centers_count; i++) {
		if (center_used[i])
			continue;

		track_t new_track = {
			.id = tracker->next_track_id++,
			.current = centers[i],
			.previous = centers[i],
			.dx = 0,
			.dy = 0,
			.prev_dx = 0,
			.prev_dy = 0,
			.prev_vx = 0.0f,
			.prev_vy = 0.0f,
			.prev_rel_vx = 0.0f,
			.prev_rel_vy = 0.0f,
			.ax = 0.0f,
			.ay = 0.0f,
			.confidence = 0.0f,
			.last_innovation_sq = 0.0f,
			.consistent_frames = 0,
			.age = 1,
			.missed_frames = 0,
			.deviation_squared = 0,
			.is_most_deviated = false,
			.show_prediction = false,
			.predicted_steps_count = prediction_steps
		};
		kalman_2d_init(&new_track.kf, (float)centers[i].x, (float)centers[i].y,
		               KF_Q_POS_DEFAULT, KF_Q_VEL_DEFAULT, KF_R_DEFAULT);

		// If this new cluster appeared right along a recently lost locked target's inertial path,
		// softly seed its initial velocity so Kalman converges faster upon re-acquisition.
		if (ghost_active) {
			float gx = (float)centers[i].x - tracker->ghost_kf.kf_x.x;
			float gy = (float)centers[i].y - tracker->ghost_kf.kf_y.x;
			if (gx * gx + gy * gy <= ghost_gate_sq) {
				new_track.kf.kf_x.v = 0.5f * tracker->ghost_kf.kf_x.v;
				new_track.kf.kf_y.v = 0.5f * tracker->ghost_kf.kf_y.v;
				new_track.prev_vx = new_track.kf.kf_x.v;
				new_track.prev_vy = new_track.kf.kf_y.v;
				new_track.confidence = 0.25f * tracker->target_confidence;
			}
		}

		kalman_2d_get_predicted_trajectory_clamped(
			&new_track.kf, 0.0f, 0.0f, frame_size, new_track.predicted_steps, prediction_steps
		);
		new_track.predicted_next = new_track.predicted_steps[0];
		vector_push_back(tracker->active_tracks, &new_track);
	}

	if (center_used != center_used_stack)
		free(center_used);
}


static void handle_missing_tracks(
	tracker_context_t *tracker,
	const size_t initial_tracks_count,
	const bool *track_updated,
	const vision_conf_t *vconf,
	const confidence_params_t *cp,
	const uint8_t prediction_steps
) {
	const uint16_t max_missed = vconf->track_conf.max_missed;
	const pixel_coord_t frame_size = vconf->frame_size;

	for (int j = (int)initial_tracks_count - 1; j >= 0; j--) {
		if (track_updated[j])
			continue;

		track_t *trk = (track_t *)vector_get(tracker->active_tracks, (size_t)j);
		trk->missed_frames++;

		bool is_locked = (cp->hardness > 0.0f) &&
		                 tracker->has_locked_target &&
		                 (trk->id == tracker->locked_track_id);
		bool out_of_frame = is_out_of_frame(&trk->kf, frame_size);

		// Prune single-frame noise early; keep mature/locked tracks up to max_missed
		bool should_delete = (trk->missed_frames > max_missed) ||
		                     (out_of_frame && trk->missed_frames >= 2) ||
		                     (trk->age == 1 && trk->missed_frames >= 2 && !is_locked);

		if (should_delete) {
			if (is_locked) {
				if (!out_of_frame && trk->confidence >= cp->lock_keep_threshold) {
					// Preserve inertial ghost state briefly for trajectory re-acquisition
					tracker->ghost_kf = trk->kf;
					tracker->ghost_ax = trk->ax;
					tracker->ghost_ay = trk->ay;
					tracker->ghost_missed_frames = trk->missed_frames;
					tracker->target_confidence = trk->confidence;
				} else {
					tracker->has_locked_target = false;
					tracker->target_confidence = 0.0f;
					tracker->ghost_missed_frames = 0;
				}
			}
			vector_erase(tracker->active_tracks, (size_t)j);
		} else {
			// Coast forward along Kalman predicted trajectory with damped acceleration
			trk->previous = trk->current;
			trk->current = kalman_2d_get_current_pos_clamped(&trk->kf, frame_size);
			trk->prev_dx = trk->dx;
			trk->prev_dy = trk->dy;
			trk->dx = (int16_t)roundf(trk->kf.kf_x.v);
			trk->dy = (int16_t)roundf(trk->kf.kf_y.v);
			trk->ax *= 0.7f;
			trk->ay *= 0.7f;
			// Maturity-aware confidence decay when missed:
			// mature drones keep strong inertia through brief occlusions, immature tracks fade faster
			float miss_decay = (trk->age <= 3) ? 0.55f : ((trk->age <= 6) ? 0.74f : cp->decay_missed_mature);
			trk->confidence *= miss_decay;
			if (trk->consistent_frames > 0)
				trk->consistent_frames--;
			trk->predicted_steps_count = prediction_steps;
			kalman_2d_get_predicted_trajectory_clamped(
				&trk->kf, trk->ax, trk->ay, frame_size, trk->predicted_steps, prediction_steps
			);
			trk->predicted_next = trk->predicted_steps[0];
		}
	}
}


static void estimate_background_velocity(
	const tracker_context_t *tracker,
	float *out_vx,
	float *out_vy
) {
	*out_vx = 0.0f;
	*out_vy = 0.0f;

	size_t n = tracker->active_tracks->size;
	if (n < 2)
		return;

	float vx_stack[TRACK_STACK_CAP];
	float vy_stack[TRACK_STACK_CAP];
	float *vx_buf = vx_stack;
	float *vy_buf = vy_stack;
	if (n > TRACK_STACK_CAP) {
		vx_buf = (float *)malloc(n * sizeof(float));
		vy_buf = (float *)malloc(n * sizeof(float));
		if (!vx_buf || !vy_buf) {
			free(vx_buf);
			free(vy_buf);
			return;
		}
	}

	const track_t *tracks = (const track_t *)tracker->active_tracks->data;
	bool exclude_locked = tracker->has_locked_target && (tracker->target_confidence >= CONF_PRIORITY_MATCH);
	size_t count = 0;

	for (size_t i = 0; i < n; i++) {
		const track_t *trk = &tracks[i];
		if (trk->age >= 2 && trk->missed_frames == 0) {
			if (exclude_locked && trk->id == tracker->locked_track_id)
				continue;
			vx_buf[count] = trk->kf.kf_x.v;
			vy_buf[count] = trk->kf.kf_y.v;
			count++;
		}
	}

	if (count >= 2) {
		*out_vx = compute_median(vx_buf, count);
		*out_vy = compute_median(vy_buf, count);
	}

	if (n > TRACK_STACK_CAP) {
		free(vx_buf);
		free(vy_buf);
	}
}


typedef struct {
	int32_t min_x;
	int32_t max_x;
	int32_t min_y;
	int32_t max_y;
	uint32_t cell_size;
	uint32_t grid_w;
	uint32_t grid_h;
	const uint32_t *cell_offsets;
	const uint32_t *sorted_indices;
	bool enabled;
} kp_grid_t;


static inline bool kp_grid_query_bounds(
	const kp_grid_t *grid,
	const int32_t cx,
	const int32_t cy,
	const int32_t radius,
	uint32_t *x0,
	uint32_t *x1,
	uint32_t *y0,
	uint32_t *y1
) {
	int32_t q_min_x = cx - radius;
	int32_t q_max_x = cx + radius;
	int32_t q_min_y = cy - radius;
	int32_t q_max_y = cy + radius;

	if (q_max_x < grid->min_x || q_min_x > grid->max_x ||
	    q_max_y < grid->min_y || q_min_y > grid->max_y)
		return false;

	if (q_min_x < grid->min_x) q_min_x = grid->min_x;
	if (q_max_x > grid->max_x) q_max_x = grid->max_x;
	if (q_min_y < grid->min_y) q_min_y = grid->min_y;
	if (q_max_y > grid->max_y) q_max_y = grid->max_y;

	*x0 = (uint32_t)(q_min_x - grid->min_x) / grid->cell_size;
	*x1 = (uint32_t)(q_max_x - grid->min_x) / grid->cell_size;
	*y0 = (uint32_t)(q_min_y - grid->min_y) / grid->cell_size;
	*y1 = (uint32_t)(q_max_y - grid->min_y) / grid->cell_size;

	if (*x1 >= grid->grid_w) *x1 = grid->grid_w - 1;
	if (*y1 >= grid->grid_h) *y1 = grid->grid_h - 1;
	return true;
}


static bool estimate_keypoint_background_motion(
	const tracker_context_t *tracker,
	const vector_t *curr_keypoints,
	const vision_conf_t *vconf,
	float *out_vx,
	float *out_vy,
	float *out_bg_spread
) {
	*out_vx = 0.0f;
	*out_vy = 0.0f;
	*out_bg_spread = 0.0f;

	if (!tracker || !tracker->prev_keypoints || tracker->prev_keypoints->size < 2 ||
	    !curr_keypoints || curr_keypoints->size < 2)
		return false;

	const pixel_coord_t *prev_pts = (const pixel_coord_t *)tracker->prev_keypoints->data;
	const size_t prev_n = tracker->prev_keypoints->size;
	const pixel_coord_t *curr_pts = (const pixel_coord_t *)curr_keypoints->data;
	const size_t curr_n = curr_keypoints->size;

	const int32_t max_dist = (int32_t)(vconf->track_conf.max_distance > 0 ? vconf->track_conf.max_distance : 1);
	const int32_t max_dist_sq = max_dist * max_dist;

	// Optional exclusion zone around locked target's previous position so a close-up drone
	// with many keypoints cannot dominate the background motion estimate
	bool use_lock_excl = false;
	int32_t lock_x = 0, lock_y = 0;
	int32_t excl_r_sq = 0;
	if (tracker->has_locked_target && tracker->target_confidence >= CONF_PRIORITY_MATCH) {
		const track_t *tracks = (const track_t *)tracker->active_tracks->data;
		const size_t n_tracks = tracker->active_tracks->size;
		for (size_t t = 0; t < n_tracks; t++) {
			if (tracks[t].id == tracker->locked_track_id) {
				pixel_coord_t ref_pt = (tracks[t].missed_frames == 0) ? tracks[t].previous : tracks[t].current;
				lock_x = (int32_t)ref_pt.x;
				lock_y = (int32_t)ref_pt.y;
				int32_t db_r = (int32_t)vconf->dbscan_conf.max_distance * 2;
				int32_t excl_r = (db_r > max_dist) ? db_r : max_dist;
				excl_r_sq = excl_r * excl_r;

				size_t outside = 0;
				for (size_t i = 0; i < prev_n; i++) {
					int32_t dx = (int32_t)prev_pts[i].x - lock_x;
					int32_t dy = (int32_t)prev_pts[i].y - lock_y;
					if (dx * dx + dy * dy > excl_r_sq) {
						outside++;
						if (outside >= 2) {
							use_lock_excl = true;
							break;
						}
					}
				}
				break;
			}
		}
	}

	// Build uniform spatial grid over current-frame keypoints for O(N) neighbor lookup
	uint32_t offsets_stack[KP_STACK_CELLS_CAP + 1];
	uint32_t cursor_stack[KP_STACK_CELLS_CAP];
	uint32_t sorted_stack[KP_STACK_PTS_CAP];
	uint32_t *cell_offsets = NULL;
	uint32_t *cell_cursor = NULL;
	uint32_t *sorted_indices = NULL;

	int32_t curr_best_dist_stack[KP_STACK_PTS_CAP];
	int32_t curr_best_prev_stack[KP_STACK_PTS_CAP];
	int32_t *curr_best_dist = NULL;
	int32_t *curr_best_prev = NULL;

	float vx_stack[KP_STACK_PTS_CAP];
	float vy_stack[KP_STACK_PTS_CAP];
	float tmp_stack[KP_STACK_PTS_CAP];
	float *vx_buf = NULL;
	float *vy_buf = NULL;
	float *tmp_buf = NULL;

	bool success = false;
	kp_grid_t grid = {.enabled = false};

	if (curr_n >= KP_GRID_MIN_PTS) {
		int32_t min_x = (int32_t)curr_pts[0].x, max_x = min_x;
		int32_t min_y = (int32_t)curr_pts[0].y, max_y = min_y;
		for (size_t k = 1; k < curr_n; k++) {
			int32_t x = (int32_t)curr_pts[k].x;
			int32_t y = (int32_t)curr_pts[k].y;
			if (x < min_x) min_x = x;
			else if (x > max_x) max_x = x;
			if (y < min_y) min_y = y;
			else if (y > max_y) max_y = y;
		}

		uint32_t cell_size = (uint32_t)max_dist;
		uint32_t grid_w = ((uint32_t)(max_x - min_x) / cell_size) + 1;
		uint32_t grid_h = ((uint32_t)(max_y - min_y) / cell_size) + 1;
		uint64_t total_cells = (uint64_t)grid_w * (uint64_t)grid_h;

		if (total_cells <= KP_MAX_GRID_CELLS) {
			uint32_t num_cells = (uint32_t)total_cells;
			cell_offsets = (num_cells <= KP_STACK_CELLS_CAP)
				? offsets_stack
				: (uint32_t *)malloc((num_cells + 1) * sizeof(uint32_t));
			cell_cursor = (num_cells <= KP_STACK_CELLS_CAP)
				? cursor_stack
				: (uint32_t *)malloc(num_cells * sizeof(uint32_t));
			sorted_indices = (curr_n <= KP_STACK_PTS_CAP)
				? sorted_stack
				: (uint32_t *)malloc(curr_n * sizeof(uint32_t));

			if (cell_offsets && cell_cursor && sorted_indices) {
				memset(cell_offsets, 0, (num_cells + 1) * sizeof(uint32_t));
				for (size_t k = 0; k < curr_n; k++) {
					uint32_t cx = (uint32_t)((int32_t)curr_pts[k].x - min_x) / cell_size;
					uint32_t cy = (uint32_t)((int32_t)curr_pts[k].y - min_y) / cell_size;
					cell_offsets[cy * grid_w + cx + 1]++;
				}
				for (uint32_t c = 1; c <= num_cells; c++) {
					cell_offsets[c] += cell_offsets[c - 1];
				}
				memcpy(cell_cursor, cell_offsets, num_cells * sizeof(uint32_t));
				for (size_t k = 0; k < curr_n; k++) {
					uint32_t cx = (uint32_t)((int32_t)curr_pts[k].x - min_x) / cell_size;
					uint32_t cy = (uint32_t)((int32_t)curr_pts[k].y - min_y) / cell_size;
					sorted_indices[cell_cursor[cy * grid_w + cx]++] = (uint32_t)k;
				}
				grid = (kp_grid_t){
					.min_x = min_x,
					.max_x = max_x,
					.min_y = min_y,
					.max_y = max_y,
					.cell_size = cell_size,
					.grid_w = grid_w,
					.grid_h = grid_h,
					.cell_offsets = cell_offsets,
					.sorted_indices = sorted_indices,
					.enabled = true
				};
			}
		}
	}

	// --- STAGE 1: Coarse 2D displacement vote (prevents dense-texture aliasing during camera pan) ---
	const int32_t bin_step = (max_dist > KP_VOTE_MAX_BIN_R)
		? ((max_dist + KP_VOTE_MAX_BIN_R - 1) / KP_VOTE_MAX_BIN_R)
		: 1;
	const int32_t bin_r = (max_dist + bin_step - 1) / bin_step;
	const int32_t grid_dim = 2 * bin_r + 1;
	uint16_t votes[KP_VOTE_MAX_DIM * KP_VOTE_MAX_DIM];
	memset(votes, 0, (size_t)grid_dim * (size_t)grid_dim * sizeof(uint16_t));

	const size_t vote_stride = (prev_n > KP_VOTE_MAX_SAMPLES) ? (prev_n / KP_VOTE_MAX_SAMPLES) : 1;
	for (size_t i = 0; i < prev_n; i += vote_stride) {
		int32_t px = (int32_t)prev_pts[i].x;
		int32_t py = (int32_t)prev_pts[i].y;
		if (use_lock_excl) {
			int32_t ldx = px - lock_x;
			int32_t ldy = py - lock_y;
			if (ldx * ldx + ldy * ldy <= excl_r_sq)
				continue;
		}

		if (grid.enabled) {
			uint32_t x0, x1, y0, y1;
			if (!kp_grid_query_bounds(&grid, px, py, max_dist, &x0, &x1, &y0, &y1))
				continue;
			for (uint32_t ny = y0; ny <= y1; ny++) {
				uint32_t row_base = ny * grid.grid_w;
				for (uint32_t nx = x0; nx <= x1; nx++) {
					uint32_t cell = row_base + nx;
					uint32_t start = grid.cell_offsets[cell];
					uint32_t end = grid.cell_offsets[cell + 1];
					for (uint32_t s = start; s < end; s++) {
						uint32_t k = grid.sorted_indices[s];
						int32_t dx = (int32_t)curr_pts[k].x - px;
						int32_t dy = (int32_t)curr_pts[k].y - py;
						if (dx * dx + dy * dy <= max_dist_sq) {
							int32_t qx = (dx >= 0) ? ((dx + bin_step / 2) / bin_step) : -((-dx + bin_step / 2) / bin_step);
							int32_t qy = (dy >= 0) ? ((dy + bin_step / 2) / bin_step) : -((-dy + bin_step / 2) / bin_step);
							if (qx < -bin_r) qx = -bin_r;
							else if (qx > bin_r) qx = bin_r;
							if (qy < -bin_r) qy = -bin_r;
							else if (qy > bin_r) qy = bin_r;
							size_t v_idx = (size_t)(qy + bin_r) * (size_t)grid_dim + (size_t)(qx + bin_r);
							if (votes[v_idx] < UINT16_MAX)
								votes[v_idx]++;
						}
					}
				}
			}
		} else {
			for (size_t k = 0; k < curr_n; k++) {
				int32_t dx = (int32_t)curr_pts[k].x - px;
				int32_t dy = (int32_t)curr_pts[k].y - py;
				if (dx * dx + dy * dy <= max_dist_sq) {
					int32_t qx = (dx >= 0) ? ((dx + bin_step / 2) / bin_step) : -((-dx + bin_step / 2) / bin_step);
					int32_t qy = (dy >= 0) ? ((dy + bin_step / 2) / bin_step) : -((-dy + bin_step / 2) / bin_step);
					if (qx < -bin_r) qx = -bin_r;
					else if (qx > bin_r) qx = bin_r;
					if (qy < -bin_r) qy = -bin_r;
					else if (qy > bin_r) qy = bin_r;
					size_t v_idx = (size_t)(qy + bin_r) * (size_t)grid_dim + (size_t)(qx + bin_r);
					if (votes[v_idx] < UINT16_MAX)
						votes[v_idx]++;
				}
			}
		}
	}

	uint32_t best_sum = 0;
	int32_t best_qx = 0, best_qy = 0;
	int32_t best_q_dist_sq = INT32_MAX;
	for (int32_t by = 0; by < grid_dim; by++) {
		int32_t ny0 = (by > 0) ? (by - 1) : 0;
		int32_t ny1 = (by + 1 < grid_dim) ? (by + 1) : (grid_dim - 1);
		for (int32_t bx = 0; bx < grid_dim; bx++) {
			int32_t nx0 = (bx > 0) ? (bx - 1) : 0;
			int32_t nx1 = (bx + 1 < grid_dim) ? (bx + 1) : (grid_dim - 1);
			uint32_t sum = 0;
			for (int32_t ny = ny0; ny <= ny1; ny++) {
				size_t row = (size_t)ny * (size_t)grid_dim;
				for (int32_t nx = nx0; nx <= nx1; nx++) {
					sum += votes[row + (size_t)nx];
				}
			}
			if (sum == 0)
				continue;
			int32_t qx = bx - bin_r;
			int32_t qy = by - bin_r;
			int32_t q_dist_sq = qx * qx + qy * qy;
			if (sum > best_sum || (sum == best_sum && q_dist_sq < best_q_dist_sq)) {
				best_sum = sum;
				best_qx = qx;
				best_qy = qy;
				best_q_dist_sq = q_dist_sq;
			}
		}
	}

	if (best_sum == 0)
		goto cleanup;

	const int32_t prior_dx = best_qx * bin_step;
	const int32_t prior_dy = best_qy * bin_step;
	int32_t match_r = bin_step * 3 + 4;
	if (max_dist / 2 > match_r)
		match_r = max_dist / 2;
	if (match_r < 6)
		match_r = 6;
	if (match_r > max_dist)
		match_r = max_dist;
	const int32_t match_r_sq = match_r * match_r;

	// --- STAGE 2: One-to-one keypoint correspondence around coarse displacement prior ---
	curr_best_dist = (curr_n <= KP_STACK_PTS_CAP)
		? curr_best_dist_stack
		: (int32_t *)malloc(curr_n * sizeof(int32_t));
	curr_best_prev = (curr_n <= KP_STACK_PTS_CAP)
		? curr_best_prev_stack
		: (int32_t *)malloc(curr_n * sizeof(int32_t));
	if (!curr_best_dist || !curr_best_prev)
		goto cleanup;

	for (size_t k = 0; k < curr_n; k++) {
		curr_best_dist[k] = INT32_MAX;
		curr_best_prev[k] = -1;
	}

	for (size_t i = 0; i < prev_n; i++) {
		int32_t px = (int32_t)prev_pts[i].x;
		int32_t py = (int32_t)prev_pts[i].y;
		if (use_lock_excl) {
			int32_t ldx = px - lock_x;
			int32_t ldy = py - lock_y;
			if (ldx * ldx + ldy * ldy <= excl_r_sq)
				continue;
		}

		int32_t exp_x = px + prior_dx;
		int32_t exp_y = py + prior_dy;
		int32_t best_k = -1;
		int32_t best_d_sq = match_r_sq + 1;

		if (grid.enabled) {
			uint32_t x0, x1, y0, y1;
			if (!kp_grid_query_bounds(&grid, exp_x, exp_y, match_r, &x0, &x1, &y0, &y1))
				continue;
			for (uint32_t ny = y0; ny <= y1; ny++) {
				uint32_t row_base = ny * grid.grid_w;
				for (uint32_t nx = x0; nx <= x1; nx++) {
					uint32_t cell = row_base + nx;
					uint32_t start = grid.cell_offsets[cell];
					uint32_t end = grid.cell_offsets[cell + 1];
					for (uint32_t s = start; s < end; s++) {
						uint32_t k = grid.sorted_indices[s];
						int32_t ex = (int32_t)curr_pts[k].x - exp_x;
						int32_t ey = (int32_t)curr_pts[k].y - exp_y;
						int32_t d_sq = ex * ex + ey * ey;
						if (d_sq < best_d_sq) {
							int32_t dx = (int32_t)curr_pts[k].x - px;
							int32_t dy = (int32_t)curr_pts[k].y - py;
							if (dx * dx + dy * dy <= max_dist_sq) {
								best_d_sq = d_sq;
								best_k = (int32_t)k;
							}
						}
					}
				}
			}
		} else {
			for (size_t k = 0; k < curr_n; k++) {
				int32_t ex = (int32_t)curr_pts[k].x - exp_x;
				int32_t ey = (int32_t)curr_pts[k].y - exp_y;
				int32_t d_sq = ex * ex + ey * ey;
				if (d_sq < best_d_sq) {
					int32_t dx = (int32_t)curr_pts[k].x - px;
					int32_t dy = (int32_t)curr_pts[k].y - py;
					if (dx * dx + dy * dy <= max_dist_sq) {
						best_d_sq = d_sq;
						best_k = (int32_t)k;
					}
				}
			}
		}

		if (best_k != -1 && best_d_sq < curr_best_dist[best_k]) {
			curr_best_dist[best_k] = best_d_sq;
			curr_best_prev[best_k] = (int32_t)i;
		}
	}

	// --- STAGE 3: Subpixel robust background velocity + 75th-percentile spread across keypoints ---
	vx_buf = (curr_n <= KP_STACK_PTS_CAP) ? vx_stack : (float *)malloc(curr_n * sizeof(float));
	vy_buf = (curr_n <= KP_STACK_PTS_CAP) ? vy_stack : (float *)malloc(curr_n * sizeof(float));
	tmp_buf = (curr_n <= KP_STACK_PTS_CAP) ? tmp_stack : (float *)malloc(curr_n * sizeof(float));
	if (!vx_buf || !vy_buf || !tmp_buf)
		goto cleanup;

	size_t count = 0;
	for (size_t k = 0; k < curr_n; k++) {
		int32_t prev_i = curr_best_prev[k];
		if (prev_i >= 0) {
			vx_buf[count] = (float)((int32_t)curr_pts[k].x - (int32_t)prev_pts[prev_i].x);
			vy_buf[count] = (float)((int32_t)curr_pts[k].y - (int32_t)prev_pts[prev_i].y);
			count++;
		}
	}

	if (count < 2)
		goto cleanup;

	memcpy(tmp_buf, vx_buf, count * sizeof(float));
	float med_vx = compute_median(tmp_buf, count);
	memcpy(tmp_buf, vy_buf, count * sizeof(float));
	float med_vy = compute_median(tmp_buf, count);

	// Subpixel refinement: average inliers within +-2 px of the component-wise median
	double sum_vx = 0.0, sum_vy = 0.0;
	size_t inlier_count = 0;
	for (size_t m = 0; m < count; m++) {
		if (fabsf(vx_buf[m] - med_vx) <= 2.0f && fabsf(vy_buf[m] - med_vy) <= 2.0f) {
			sum_vx += (double)vx_buf[m];
			sum_vy += (double)vy_buf[m];
			inlier_count++;
		}
	}

	if (inlier_count > 0) {
		*out_vx = (float)(sum_vx / (double)inlier_count);
		*out_vy = (float)(sum_vy / (double)inlier_count);
	} else {
		*out_vx = med_vx;
		*out_vy = med_vy;
	}

	for (size_t m = 0; m < count; m++) {
		tmp_buf[m] = hypotf(vx_buf[m] - *out_vx, vy_buf[m] - *out_vy);
	}
	sort_floats(tmp_buf, count);
	*out_bg_spread = tmp_buf[(3 * (count - 1)) / 4];
	success = true;

cleanup:
	if (cell_offsets && cell_offsets != offsets_stack) free(cell_offsets);
	if (cell_cursor && cell_cursor != cursor_stack) free(cell_cursor);
	if (sorted_indices && sorted_indices != sorted_stack) free(sorted_indices);
	if (curr_best_dist && curr_best_dist != curr_best_dist_stack) free(curr_best_dist);
	if (curr_best_prev && curr_best_prev != curr_best_prev_stack) free(curr_best_prev);
	if (vx_buf && vx_buf != vx_stack) free(vx_buf);
	if (vy_buf && vy_buf != vy_stack) free(vy_buf);
	if (tmp_buf && tmp_buf != tmp_stack) free(tmp_buf);
	return success;
}


static void save_prev_keypoints(
	tracker_context_t *tracker,
	const vector_t *keypoints
) {
	if (!tracker)
		return;
	if (!keypoints || keypoints->size == 0) {
		if (tracker->prev_keypoints)
			tracker->prev_keypoints->size = 0;
		return;
	}
	if (!tracker->prev_keypoints) {
		tracker->prev_keypoints = vector_create(keypoints->size, sizeof(pixel_coord_t));
		if (!tracker->prev_keypoints)
			return;
	} else if (tracker->prev_keypoints->capacity < keypoints->size) {
		if (vector_reserve(tracker->prev_keypoints, keypoints->size) != OK) {
			tracker->prev_keypoints->size = 0;
			return;
		}
	}
	memcpy(tracker->prev_keypoints->data, keypoints->data, keypoints->size * sizeof(pixel_coord_t));
	tracker->prev_keypoints->size = keypoints->size;
}


static void update_track_confidences(
	tracker_context_t *tracker,
	const vision_conf_t *vconf,
	const confidence_params_t *cp,
	const float global_vx,
	const float global_vy
) {
	const size_t n = tracker->active_tracks->size;
	track_t *tracks = (track_t *)tracker->active_tracks->data;

	float dev_thresh = (float)(vconf->track_conf.deviation_squared_threshold > 0
		? vconf->track_conf.deviation_squared_threshold
		: TRACK_DEVIATION_THRESHOLD_SQUARED_DEFAULT);
	float max_dist = (float)(vconf->track_conf.max_distance > 0 ? vconf->track_conf.max_distance : 1);
	float gate_sq = max_dist * max_dist;

	for (size_t i = 0; i < n; i++) {
		track_t *trk = &tracks[i];
		trk->is_most_deviated = false;
		trk->show_prediction = false;

		float rel_vx = trk->kf.kf_x.v - global_vx;
		float rel_vy = trk->kf.kf_y.v - global_vy;
		float dev_sq = rel_vx * rel_vx + rel_vy * rel_vy;
		trk->deviation_squared = (dev_sq >= 65535.0f) ? UINT16_MAX : (uint16_t)roundf(dev_sq);

		if (trk->missed_frames > 0)
			continue;

		bool is_locked = (cp->hardness > 0.0f) &&
		                 tracker->has_locked_target &&
		                 (trk->id == tracker->locked_track_id);

		// 1. Saturated speed evidence in [0, 1] so a single huge jump cannot dominate
		float speed_score = dev_sq / (dev_sq + dev_thresh);

		// 2. Directional inertia (cosine similarity of background-relative velocity)
		float dir_factor = 0.0f;
		if (trk->age == 2) {
			dir_factor = 0.45f;
		} else if (trk->age >= 3) {
			float cur_spd = sqrtf(dev_sq);
			float prev_spd = sqrtf(trk->prev_rel_vx * trk->prev_rel_vx + trk->prev_rel_vy * trk->prev_rel_vy);
			if (cur_spd > 0.4f && prev_spd > 0.4f) {
				float cos_sim = (rel_vx * trk->prev_rel_vx + rel_vy * trk->prev_rel_vy) / (cur_spd * prev_spd);
				if (cos_sim > 0.2f) {
					dir_factor = 0.4f + 0.6f * cos_sim;
				} else if (cos_sim > -0.25f) {
					dir_factor = 0.25f; // Sharp maneuver / turn
				} else {
					dir_factor = 0.0f;  // Oscillation / Brownian rebound
				}
			}
		}

		// 3. Trajectory predictability (low Kalman innovation residual for mature tracks)
		float pred_factor = 1.0f;
		if (trk->age >= 3 && cp->innov_weight > 0.0f) {
			float innov_ratio = trk->last_innovation_sq / (gate_sq + 1e-3f);
			pred_factor = 1.0f / (1.0f + cp->innov_weight * innov_ratio);
		}

		float frame_evidence = speed_score * dir_factor * pred_factor;

		if (trk->age >= 2 && frame_evidence >= cp->evidence_min) {
			if (trk->consistent_frames < 1000)
				trk->consistent_frames++;
			float maturity_bonus = 0.045f * (float)(trk->consistent_frames < 8 ? trk->consistent_frames : 8);
			float target_conf = frame_evidence * 1.35f + maturity_bonus;
			if (target_conf > 1.0f)
				target_conf = 1.0f;
			trk->confidence += cp->alpha_up * (target_conf - trk->confidence);
			if (trk->confidence > 1.0f)
				trk->confidence = 1.0f;
		} else {
			// Gentle confidence inertia during brief hovers/turns for locked target; faster decay for noise
			trk->confidence *= is_locked ? cp->decay_locked_static : cp->decay_other_static;
			if (trk->confidence < 1e-4f)
				trk->confidence = 0.0f;
			if (trk->consistent_frames > 0)
				trk->consistent_frames--;
		}

		trk->prev_rel_vx = rel_vx;
		trk->prev_rel_vy = rel_vy;
	}
}


static float compute_motion_standout(
	const tracker_context_t *tracker,
	const int target_idx,
	const float global_vx,
	const float global_vy,
	const float *override_bg_spread
) {
	const size_t n = tracker->active_tracks->size;
	const track_t *tracks = (const track_t *)tracker->active_tracks->data;
	const track_t *target = &tracks[target_idx];

	float rel_vx = target->kf.kf_x.v - global_vx;
	float rel_vy = target->kf.kf_y.v - global_vy;
	float target_speed = hypotf(rel_vx, rel_vy);

	if (override_bg_spread) {
		return 10.0f * (target_speed / (1.0f + *override_bg_spread));
	}

	float bg_stack[TRACK_STACK_CAP];
	float *bg_buf = bg_stack;
	if (n > TRACK_STACK_CAP) {
		bg_buf = (float *)malloc(n * sizeof(float));
		if (!bg_buf)
			return 10.0f * target_speed;
	}

	size_t bg_count = 0;
	for (size_t i = 0; i < n; i++) {
		if ((int)i == target_idx)
			continue;
		const track_t *trk = &tracks[i];
		if (trk->age >= 2 && trk->missed_frames == 0) {
			float dvx = trk->kf.kf_x.v - global_vx;
			float dvy = trk->kf.kf_y.v - global_vy;
			bg_buf[bg_count++] = hypotf(dvx, dvy);
		}
	}

	float bg_spread = 0.0f;
	if (bg_count > 0) {
		sort_floats(bg_buf, bg_count);
		size_t q3_idx = (3 * (bg_count - 1)) / 4;
		bg_spread = bg_buf[q3_idx];
	}

	if (n > TRACK_STACK_CAP)
		free(bg_buf);

	// Target background-relative speed normalized by pixel noise floor + background motion spread,
	// scaled by 10 to map directly onto the uint8_t [0..255] reactivity_threshold range (10 == 1.0x)
	return 10.0f * (target_speed / (1.0f + bg_spread));
}


static void apply_target_prediction(
	tracker_context_t *tracker,
	const int target_idx,
	const float global_vx,
	const float global_vy,
	const float *override_bg_spread,
	const vision_conf_t *vconf,
	pixel_coord_t *aim
) {
	track_t *tracks = (track_t *)tracker->active_tracks->data;
	track_t *trk = &tracks[target_idx];

	float standout = compute_motion_standout(tracker, target_idx, global_vx, global_vy, override_bg_spread);
	uint8_t react_thresh = vconf->track_conf.reactivity_threshold;
	bool show_pred = (react_thresh == 0) || (standout >= (float)react_thresh);

	trk->is_most_deviated = true;
	trk->show_prediction = show_pred;

	tracker->drone_detected = true;
	tracker->target_confidence = trk->confidence;
	tracker->target_standout = standout;

	if (show_pred) {
		tracker->drone_predicted = trk->predicted_next;
		tracker->drone_predicted_steps_count = trk->predicted_steps_count;
		for (uint8_t s = 0; s < trk->predicted_steps_count && s < TRACK_PREDICTION_STEPS_MAX; s++) {
			tracker->drone_predicted_steps[s] = trk->predicted_steps[s];
		}
	}
	*aim = trk->current;
}


static void detect_anomalous_track(
	tracker_context_t *tracker,
	const vector_t *keypoints,
	const vision_conf_t *vconf,
	const confidence_params_t *cp,
	pixel_coord_t *aim
) {
	if (!tracker || !tracker->active_tracks || tracker->active_tracks->size == 0)
		return;

	tracker->drone_detected = false;

	float global_vx = 0.0f, global_vy = 0.0f;
	float kp_bg_spread = 0.0f;
	const float *bg_spread_override = NULL;
	if (vconf->track_conf.relative_to_keypoints) {
		estimate_keypoint_background_motion(tracker, keypoints, vconf, &global_vx, &global_vy, &kp_bg_spread);
		bg_spread_override = &kp_bg_spread;
	} else {
		estimate_background_velocity(tracker, &global_vx, &global_vy);
	}
	update_track_confidences(tracker, vconf, cp, global_vx, global_vy);

	const size_t n = tracker->active_tracks->size;
	track_t *tracks = (track_t *)tracker->active_tracks->data;

	// Hardness == 0: disable confidence gating and spatial lock, pick highest raw dynamic score
	if (cp->hardness <= 0.0f) {
		tracker->has_locked_target = false;
		tracker->target_confidence = 0.0f;
		tracker->ghost_missed_frames = 0;

		uint64_t max_score_strict = 0;
		int best_strict_idx = -1;
		uint64_t max_score_fallback = 0;
		int best_fallback_idx = -1;

		for (size_t i = 0; i < n; i++) {
			const track_t *trk = &tracks[i];
			if (trk->missed_frames != 0)
				continue;

			uint64_t score = (uint64_t)trk->deviation_squared * trk->age;
			if (score >= max_score_fallback && trk->deviation_squared > 0) {
				max_score_fallback = score;
				best_fallback_idx = (int)i;
			}
			if (trk->age > 2) {
				float dot = trk->kf.kf_x.v * trk->prev_vx + trk->kf.kf_y.v * trk->prev_vy;
				if (dot > 0.0f && score >= max_score_strict) {
					max_score_strict = score;
					best_strict_idx = (int)i;
				}
			}
		}

		int target_idx = (best_strict_idx != -1) ? best_strict_idx : best_fallback_idx;
		if (target_idx != -1) {
			apply_target_prediction(tracker, target_idx, global_vx, global_vy, bg_spread_override, vconf, aim);
		}
		return;
	}

	const float max_dist = (float)(vconf->track_conf.max_distance > 0 ? vconf->track_conf.max_distance : 1);
	const float diag = (vconf->frame_size.x > 0 && vconf->frame_size.y > 0)
		? sqrtf((float)vconf->frame_size.x * (float)vconf->frame_size.x +
		        (float)vconf->frame_size.y * (float)vconf->frame_size.y)
		: 1000.0f;

	// Locate currently locked track if it is still active
	int locked_idx = -1;
	if (tracker->has_locked_target) {
		for (size_t i = 0; i < n; i++) {
			if (tracks[i].id == tracker->locked_track_id) {
				locked_idx = (int)i;
				break;
			}
		}
	}

	// Update inertial ghost when locked track was recently deleted
	if (tracker->has_locked_target && locked_idx == -1) {
		tracker->ghost_missed_frames++;
		tracker->target_confidence *= cp->decay_ghost;
		if (tracker->ghost_missed_frames > vconf->track_conf.max_missed + 3 ||
		    tracker->target_confidence < cp->lock_keep_threshold ||
		    is_out_of_frame(&tracker->ghost_kf, vconf->frame_size)) {
			tracker->has_locked_target = false;
			tracker->target_confidence = 0.0f;
			tracker->ghost_missed_frames = 0;
		}
	}

	int target_idx = -1;

	if (tracker->has_locked_target && locked_idx != -1) {
		track_t *l_trk = &tracks[locked_idx];
		float lock_conf = l_trk->confidence;
		float exp_x = l_trk->kf.kf_x.x;
		float exp_y = l_trk->kf.kf_y.x;

		if (lock_conf >= cp->lock_keep_threshold) {
			target_idx = locked_idx;
		}

		// 1. Local trajectory re-acquisition if the locked track is currently coasting (missed_frames >= 1)
		if (l_trk->missed_frames >= 1) {
			float reacquire_gate_sq = (max_dist * 3.5f) * (max_dist * 3.5f);
			int best_local_idx = -1;
			float best_local_score = 0.0f;

			for (size_t i = 0; i < n; i++) {
				if ((int)i == locked_idx)
					continue;
				const track_t *cand = &tracks[i];
				if (cand->missed_frames != 0 || cand->age < 2 || cand->confidence < cp->acquire_threshold)
					continue;

				float dx = cand->kf.kf_x.x - exp_x;
				float dy = cand->kf.kf_y.x - exp_y;
				float dist_sq = dx * dx + dy * dy;
				if (dist_sq <= reacquire_gate_sq) {
					float proximity = 1.0f / (1.0f + dist_sq / (max_dist * max_dist));
					float s = cand->confidence * (0.5f + 0.5f * proximity);
					if (s > best_local_score) {
						best_local_score = s;
						best_local_idx = (int)i;
					}
				}
			}

			if (best_local_idx != -1) {
				target_idx = best_local_idx;
				// Carry forward inertial confidence on smooth local handoff
				if (tracks[target_idx].confidence < lock_conf * 0.85f)
					tracks[target_idx].confidence = lock_conf * 0.85f;
			}
		}

		// 2. Evaluate distant challengers under spatial-kinematic continuity barrier
		if (target_idx == locked_idx || target_idx == -1) {
			float barrier_conf = lock_conf / (1.0f + 0.35f * (float)l_trk->missed_frames);
			int best_challenger_idx = -1;
			float best_challenger_eff = (target_idx == locked_idx) ? barrier_conf : cp->acquire_threshold;

			for (size_t i = 0; i < n; i++) {
				if ((int)i == locked_idx)
					continue;
				const track_t *cand = &tracks[i];
				if (cand->missed_frames != 0 ||
				    cand->age < cp->acquire_min_age ||
				    cand->consistent_frames < cp->acquire_min_consistent)
					continue;

				float dist = hypotf(cand->kf.kf_x.x - exp_x, cand->kf.kf_y.x - exp_y);
				float norm_dist = dist / diag;
				float spatial_penalty = 1.0f + cp->spatial_weight * barrier_conf * fminf(1.0f, norm_dist * 3.0f);
				float eff_score = cand->confidence / spatial_penalty;

				if (target_idx == locked_idx) {
					// Challenging an active lock from elsewhere requires sustained high confidence
					if (cand->consistent_frames >= cp->challenger_min_consistent &&
					    cand->confidence >= cp->challenger_min_conf &&
					    cand->confidence > barrier_conf + cp->challenger_margin &&
					    eff_score > best_challenger_eff) {
						best_challenger_eff = eff_score;
						best_challenger_idx = (int)i;
					}
				} else if (eff_score > best_challenger_eff) {
					best_challenger_eff = eff_score;
					best_challenger_idx = (int)i;
				}
			}

			if (best_challenger_idx != -1)
				target_idx = best_challenger_idx;
		}
	} else if (tracker->has_locked_target && locked_idx == -1) {
		// Locked track expired into ghost: strongly prefer re-acquisition along ghost trajectory
		float exp_x = tracker->ghost_kf.kf_x.x;
		float exp_y = tracker->ghost_kf.kf_y.x;
		float reacquire_gate_sq = (max_dist * 4.0f) * (max_dist * 4.0f);
		float best_score = 0.0f;

		for (size_t i = 0; i < n; i++) {
			const track_t *cand = &tracks[i];
			if (cand->missed_frames != 0 || cand->age < 2)
				continue;

			float dx = cand->kf.kf_x.x - exp_x;
			float dy = cand->kf.kf_y.x - exp_y;
			float dist_sq = dx * dx + dy * dy;

			if (dist_sq <= reacquire_gate_sq && cand->confidence >= cp->lock_keep_threshold) {
				float score = cand->confidence + 0.35f * tracker->target_confidence;
				if (score > best_score) {
					best_score = score;
					target_idx = (int)i;
				}
			} else if (tracker->target_confidence < 0.35f &&
			           cand->age >= cp->acquire_min_age &&
			           cand->consistent_frames >= cp->challenger_min_consistent - (cp->challenger_min_consistent > 1 ? 1 : 0) &&
			           cand->confidence >= cp->challenger_min_conf * 0.82f) {
				float norm_dist = sqrtf(dist_sq) / diag;
				float eff = cand->confidence / (1.0f + (0.55f * cp->spatial_weight) * tracker->target_confidence * fminf(1.0f, norm_dist * 3.0f));
				if (eff > best_score) {
					best_score = eff;
					target_idx = (int)i;
				}
			}
		}
	} else {
		// No active lock: acquire the highest-confidence sustained moving track
		float best_score = cp->acquire_threshold;
		for (size_t i = 0; i < n; i++) {
			const track_t *cand = &tracks[i];
			if (cand->missed_frames != 0 ||
			    cand->age < cp->acquire_min_age ||
			    cand->consistent_frames < cp->acquire_min_consistent)
				continue;

			// Tie-break gently by capped deviation so coherent moving objects acquire cleanly
			float tie_boost = 0.02f * fminf((float)cand->deviation_squared / 25.0f, 1.0f);
			float score = cand->confidence + tie_boost;
			if (cand->confidence >= cp->acquire_threshold && score > best_score) {
				best_score = score;
				target_idx = (int)i;
			}
		}
	}

	if (target_idx != -1) {
		track_t *trk = &tracks[target_idx];
		tracker->locked_track_id = trk->id;
		tracker->has_locked_target = true;
		tracker->ghost_missed_frames = 0;
		apply_target_prediction(tracker, target_idx, global_vx, global_vy, bg_spread_override, vconf, aim);
	} else if (locked_idx != -1) {
		// Locked track dropped below keep threshold and no challenger replaced it
		tracker->has_locked_target = false;
		tracker->target_confidence = 0.0f;
	}
}


pixel_coord_t update_tracker(
	tracker_context_t *tracker,
	const vector_t *new_centers,
	const vector_t *keypoints,
	const vision_conf_t *vconf,
	const uint8_t dbg_lvl
) {
	pixel_coord_t aim = {0, 0};
	if (!tracker || !tracker->active_tracks || !vconf)
		return aim;

	const confidence_params_t cp = build_confidence_params(vconf->track_conf.confidence_hardness);

	tracker->drone_detected = false;
	tracker->target_standout = 0.0f;
	tracker->drone_predicted = (pixel_coord_t){0, 0};
	tracker->drone_predicted_steps_count = 0;
	memset(tracker->drone_predicted_steps, 0, sizeof(tracker->drone_predicted_steps));

	size_t initial_tracks_count = tracker->active_tracks->size;

	// Predict next state for all existing tracks to current frame
	track_t *tracks = (track_t *)tracker->active_tracks->data;
	for (size_t i = 0; i < initial_tracks_count; i++) {
		kalman_2d_predict(&tracks[i].kf, 1.0f);
	}

	// Extrapolate ghost state if active
	if (cp.hardness > 0.0f && tracker->has_locked_target && tracker->ghost_missed_frames > 0) {
		kalman_2d_predict(&tracker->ghost_kf, 1.0f);
		tracker->ghost_ax *= 0.7f;
		tracker->ghost_ay *= 0.7f;
	}

	bool track_updated_stack[TRACK_STACK_CAP];
	bool *track_updated = NULL;
	if (initial_tracks_count > 0) {
		if (initial_tracks_count <= TRACK_STACK_CAP) {
			track_updated = track_updated_stack;
			memset(track_updated, 0, initial_tracks_count * sizeof(bool));
		} else {
			track_updated = (bool *)calloc(initial_tracks_count, sizeof(bool));
			if (!track_updated)
				return aim;
		}
	}

	uint8_t prediction_steps = (vconf->track_conf.prediction_steps > 0)
		? vconf->track_conf.prediction_steps
		: TRACK_PREDICTION_STEPS_DEFAULT;
	if (prediction_steps > TRACK_PREDICTION_STEPS_MAX)
		prediction_steps = TRACK_PREDICTION_STEPS_MAX;

	if (new_centers && new_centers->size > 0)
		match_new_centers(tracker, new_centers, initial_tracks_count, vconf, &cp, prediction_steps, track_updated);
	handle_missing_tracks(tracker, initial_tracks_count, track_updated, vconf, &cp, prediction_steps);
	detect_anomalous_track(tracker, keypoints, vconf, &cp, &aim);
	if (vconf->track_conf.relative_to_keypoints)
		save_prev_keypoints(tracker, keypoints);

	if (dbg_lvl)
		printf(" got tracks ntid %u, conf %.2f, standout %.1f, aim: x %d y %d, pred(1..%d): x %d y %d",
			tracker->next_track_id, tracker->target_confidence, tracker->target_standout, aim.x, aim.y,
			tracker->drone_predicted_steps_count,
			tracker->drone_predicted.x, tracker->drone_predicted.y);

	if (track_updated && track_updated != track_updated_stack)
		free(track_updated);
	return aim;
}
