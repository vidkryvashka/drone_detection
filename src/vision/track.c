#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "defs.h"
#include "vision.h"
#include "kalman.h"

#define TAG "track "

#define TRACK_STACK_CAP 256
#define PAIR_STACK_CAP  512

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


static float compute_median(
	float *vals,
	size_t n
) {
	if (n == 0)
		return 0.0f;
	if (n == 1)
		return vals[0];

	// Insertion sort: active track counts are small (typically < 64)
	for (size_t i = 1; i < n; i++) {
		float key = vals[i];
		size_t j = i;
		while (j > 0 && vals[j - 1] > key) {
			vals[j] = vals[j - 1];
			j--;
		}
		vals[j] = key;
	}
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
		if (locked_idx != -1 && tracks[locked_idx].confidence >= CONF_LOCK_KEEP_THRESHOLD) {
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
	bool ghost_active = tracker->has_locked_target &&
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
	const uint8_t prediction_steps
) {
	const uint16_t max_missed = vconf->track_conf.max_missed;
	const pixel_coord_t frame_size = vconf->frame_size;

	for (int j = (int)initial_tracks_count - 1; j >= 0; j--) {
		if (track_updated[j])
			continue;

		track_t *trk = (track_t *)vector_get(tracker->active_tracks, (size_t)j);
		trk->missed_frames++;

		bool is_locked = tracker->has_locked_target && (trk->id == tracker->locked_track_id);
		bool out_of_frame = is_out_of_frame(&trk->kf, frame_size);

		// Prune single-frame noise early; keep mature/locked tracks up to max_missed
		bool should_delete = (trk->missed_frames > max_missed) ||
		                     (out_of_frame && trk->missed_frames >= 2) ||
		                     (trk->age == 1 && trk->missed_frames >= 2 && !is_locked);

		if (should_delete) {
			if (is_locked) {
				if (!out_of_frame && trk->confidence >= CONF_LOCK_KEEP_THRESHOLD) {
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
			float miss_decay = (trk->age <= 3) ? 0.55f : ((trk->age <= 6) ? 0.74f : CONF_DECAY_MISSED);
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


static void update_track_confidences(
	tracker_context_t *tracker,
	const vision_conf_t *vconf,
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

		float rel_vx = trk->kf.kf_x.v - global_vx;
		float rel_vy = trk->kf.kf_y.v - global_vy;
		float dev_sq = rel_vx * rel_vx + rel_vy * rel_vy;
		trk->deviation_squared = (dev_sq >= 65535.0f) ? UINT16_MAX : (uint16_t)roundf(dev_sq);

		if (trk->missed_frames > 0)
			continue;

		bool is_locked = tracker->has_locked_target && (trk->id == tracker->locked_track_id);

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
		if (trk->age >= 3) {
			float innov_ratio = trk->last_innovation_sq / (gate_sq + 1e-3f);
			pred_factor = 1.0f / (1.0f + 2.0f * innov_ratio);
		}

		float frame_evidence = speed_score * dir_factor * pred_factor;

		if (trk->age >= 2 && frame_evidence >= CONF_EVIDENCE_MIN) {
			if (trk->consistent_frames < 1000)
				trk->consistent_frames++;
			float maturity_bonus = 0.045f * (float)(trk->consistent_frames < 8 ? trk->consistent_frames : 8);
			float target_conf = frame_evidence * 1.35f + maturity_bonus;
			if (target_conf > 1.0f)
				target_conf = 1.0f;
			trk->confidence += CONF_ALPHA_UP * (target_conf - trk->confidence);
			if (trk->confidence > 1.0f)
				trk->confidence = 1.0f;
		} else {
			// Gentle confidence inertia during brief hovers/turns for locked target; faster decay for noise
			trk->confidence *= is_locked ? CONF_DECAY_LOCKED_STATIC : CONF_DECAY_OTHER_STATIC;
			if (trk->confidence < 1e-4f)
				trk->confidence = 0.0f;
			if (trk->consistent_frames > 0)
				trk->consistent_frames--;
		}

		trk->prev_rel_vx = rel_vx;
		trk->prev_rel_vy = rel_vy;
	}
}


static void detect_anomalous_track(
	tracker_context_t *tracker,
	const vision_conf_t *vconf,
	pixel_coord_t *aim
) {
	if (!tracker || !tracker->active_tracks || tracker->active_tracks->size == 0)
		return;

	tracker->drone_detected = false;

	float global_vx = 0.0f, global_vy = 0.0f;
	estimate_background_velocity(tracker, &global_vx, &global_vy);
	update_track_confidences(tracker, vconf, global_vx, global_vy);

	const size_t n = tracker->active_tracks->size;
	track_t *tracks = (track_t *)tracker->active_tracks->data;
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
		tracker->target_confidence *= CONF_DECAY_GHOST;
		if (tracker->ghost_missed_frames > vconf->track_conf.max_missed + 3 ||
		    tracker->target_confidence < CONF_LOCK_KEEP_THRESHOLD ||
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

		if (lock_conf >= CONF_LOCK_KEEP_THRESHOLD) {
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
				if (cand->missed_frames != 0 || cand->age < 2 || cand->confidence < CONF_ACQUIRE_THRESHOLD)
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
			float best_challenger_eff = (target_idx == locked_idx) ? barrier_conf : CONF_ACQUIRE_THRESHOLD;

			for (size_t i = 0; i < n; i++) {
				if ((int)i == locked_idx)
					continue;
				const track_t *cand = &tracks[i];
				if (cand->missed_frames != 0 || cand->age < 3 || cand->consistent_frames < 2)
					continue;

				float dist = hypotf(cand->kf.kf_x.x - exp_x, cand->kf.kf_y.x - exp_y);
				float norm_dist = dist / diag;
				float spatial_penalty = 1.0f + 2.8f * barrier_conf * fminf(1.0f, norm_dist * 3.0f);
				float eff_score = cand->confidence / spatial_penalty;

				if (target_idx == locked_idx) {
					// Challenging an active lock from elsewhere requires sustained high confidence
					if (cand->consistent_frames >= 5 &&
					    cand->confidence >= 0.55f &&
					    cand->confidence > barrier_conf + 0.25f &&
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

			if (dist_sq <= reacquire_gate_sq && cand->confidence >= 0.16f) {
				float score = cand->confidence + 0.35f * tracker->target_confidence;
				if (score > best_score) {
					best_score = score;
					target_idx = (int)i;
				}
			} else if (tracker->target_confidence < 0.35f &&
			           cand->age >= 3 &&
			           cand->consistent_frames >= 4 &&
			           cand->confidence >= 0.45f) {
				float norm_dist = sqrtf(dist_sq) / diag;
				float eff = cand->confidence / (1.0f + 1.5f * tracker->target_confidence * fminf(1.0f, norm_dist * 3.0f));
				if (eff > best_score) {
					best_score = eff;
					target_idx = (int)i;
				}
			}
		}
	} else {
		// No active lock: acquire the highest-confidence sustained moving track (age >= 3)
		float best_score = CONF_ACQUIRE_THRESHOLD;
		for (size_t i = 0; i < n; i++) {
			const track_t *cand = &tracks[i];
			if (cand->missed_frames != 0 || cand->age < 3 || cand->consistent_frames < 2)
				continue;

			// Tie-break gently by capped deviation so coherent moving objects acquire cleanly
			float tie_boost = 0.02f * fminf((float)cand->deviation_squared / 25.0f, 1.0f);
			float score = cand->confidence + tie_boost;
			if (cand->confidence >= CONF_ACQUIRE_THRESHOLD && score > best_score) {
				best_score = score;
				target_idx = (int)i;
			}
		}
	}

	if (target_idx != -1) {
		track_t *trk = &tracks[target_idx];
		trk->is_most_deviated = true;

		tracker->locked_track_id = trk->id;
		tracker->has_locked_target = true;
		tracker->target_confidence = trk->confidence;
		tracker->ghost_missed_frames = 0;

		tracker->drone_detected = true;
		tracker->drone_predicted = trk->predicted_next;
		tracker->drone_predicted_steps_count = trk->predicted_steps_count;
		for (uint8_t s = 0; s < trk->predicted_steps_count && s < TRACK_PREDICTION_STEPS_MAX; s++) {
			tracker->drone_predicted_steps[s] = trk->predicted_steps[s];
		}
		*aim = trk->current;
	} else if (locked_idx != -1) {
		// Locked track dropped below keep threshold and no challenger replaced it
		tracker->has_locked_target = false;
		tracker->target_confidence = 0.0f;
	}
}


pixel_coord_t update_tracker(
	tracker_context_t *tracker,
	const vector_t *new_centers,
	const vision_conf_t *vconf,
	const uint8_t dbg_lvl
) {
	pixel_coord_t aim = {0, 0};
	if (!tracker || !tracker->active_tracks || !vconf)
		return aim;

	tracker->drone_detected = false;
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
	if (tracker->has_locked_target && tracker->ghost_missed_frames > 0) {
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
		match_new_centers(tracker, new_centers, initial_tracks_count, vconf, prediction_steps, track_updated);
	handle_missing_tracks(tracker, initial_tracks_count, track_updated, vconf, prediction_steps);
	detect_anomalous_track(tracker, vconf, &aim);

	if (dbg_lvl)
		printf(" got tracks ntid %u, conf %.2f, aim: x %d y %d, pred(1..%d): x %d y %d",
			tracker->next_track_id, tracker->target_confidence, aim.x, aim.y,
			tracker->drone_predicted_steps_count,
			tracker->drone_predicted.x, tracker->drone_predicted.y);

	if (track_updated && track_updated != track_updated_stack)
		free(track_updated);
	return aim;
}
