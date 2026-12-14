#ifndef VISION_H
#define VISION_H

#include "defs.h"
#include "my_vector.h"
#include "kalman.h"

typedef struct {
	uint16_t max_distance;					// maximum 2D distance in pixels between points to attribute the point to the cluster
	uint8_t min_cluster_size;
	uint16_t min_clusters_count_merge;
	bool enable_geometric_filtering;
} dbscan_conf_t;

#define TRACK_PREDICTION_STEPS_DEFAULT						5
#define TRACK_PREDICTION_STEPS_MAX							10

typedef struct {
	uint16_t max_distance;					// maximum 2D distance in pixels that an object can move in 1 frame
	uint16_t max_missed;					// how many frames to wait before deleting a lost track
	uint16_t deviation_squared_threshold;
	uint8_t prediction_steps;				// number of future frames to predict trajectory curve (e.g. 3-5)
	float confidence_hardness;				// >= 0.0: 0 disables confidence gating/lock, 1.0 default, >1.0 stricter lock
	uint8_t reactivity_threshold;			// [0..255]: 0 reacts to any movement, higher requires stronger standout motion to draw prediction
	bool relative_to_keypoints;				// true: compute cluster center motion relative to all keypoints; false: relative to other cluster centers
} track_conf_t;

typedef struct {
	pixel_coord_t frame_size;
	uint8_t fast9_threshold;
	dbscan_conf_t dbscan_conf;
	track_conf_t track_conf;
} vision_conf_t;

#define FAST9_DEFAULT_THRESHOLD 40

#define DBSCAN_MAX_DISTANCE_DIAGONAL_PERCENT_DEFAULT		3.0f		// max 2D distance (% of diagonal) between points to attribute the point to the cluster
#define DBSCAN_MIN_CLUSTER_SIZE_DEFAULT						3			// min points number in cluster
#define DBSCAN_MIN_CLUSTERS_COUNT_MERGE_DEFAULT				24			// Trigger threshold for secondary DBSCAN
#define DBSCAN_ENABLE_GEOMETRIC_FILTERING_DEFAULT			false	// may be excessive for optical flow calculate, default off
#define DBSCAN_CLUSTER_POINT_UNCLASSIFIED					UINT16_MAX
#define DBSCAN_POINT_NOISE									UINT16_MAX - 1
#define DBSCAN_CLUSTER_MAX_UNIQUE_COUNT						UINT16_MAX - 2

#define TRACK_MAX_DISTANCE_DIAGONAL_PERCENT_DEFAULT			1.8f
#define TRACK_MAX_MISSED_DEFAULT							5
#define TRACK_DEVIATION_THRESHOLD_SQUARED_DEFAULT			8
#define TRACK_CONFIDENCE_HARDNESS_DEFAULT					0.2f
#define TRACK_REACTIVITY_THRESHOLD_DEFAULT					0
#define TRACK_RELATIVE_TO_KEYPOINTS_DEFAULT					false

/**
 * @brief Keypoints search algorithm, took from habr and modified types
 */
vector_t *fast9(
	const image_t *gray_img,
	const uint8_t threshold,
	const uint8_t dbg_lvl
);


typedef struct {
	vector_t *centers;
	uint16_t *ids;
	uint16_t unique_count;
} clusters_context_t;


clusters_context_t dbscan(
	const vector_t *keypoints,
	vision_conf_t *vconf,
	const uint8_t dbg_lvl
);


typedef struct {
	uint32_t id;
	pixel_coord_t current;
	pixel_coord_t previous;
	pixel_coord_t predicted_next;	// Kalman filter predicted position for the next frame (step 1)
	pixel_coord_t predicted_steps[TRACK_PREDICTION_STEPS_MAX]; // Multi-step predicted trajectory (steps 1..N)
	uint8_t predicted_steps_count;
	int16_t dx;
	int16_t dy;
	int16_t prev_dx;
	int16_t prev_dy;
	float prev_vx;					// Unquantized previous Kalman velocity X
	float prev_vy;					// Unquantized previous Kalman velocity Y
	float prev_rel_vx;				// Previous background-relative velocity X
	float prev_rel_vy;				// Previous background-relative velocity Y
	float ax;						// Estimated acceleration X
	float ay;						// Estimated acceleration Y
	kalman_2d_t kf;					// 2D Kalman filter
	float confidence;				// Kinematic target confidence [0.0 .. 1.0]
	float last_innovation_sq;		// Squared prediction residual on last update
	uint16_t consistent_frames;		// Consecutive frames of coherent anomalous motion
	uint16_t age;					// How many frames in a row is it visible
	uint16_t missed_frames;			// How many frames isn't it visible (not to delete immediately)
	uint16_t deviation_squared;
	bool is_most_deviated;
	bool show_prediction;			// Whether target motion stands out enough to draw predicted trajectory
} track_t;

// The tracker context that lives between process_one_image calls
typedef struct {
	vector_t *active_tracks;
	vector_t *prev_keypoints;		// previous frame keypoints for keypoint-relative motion estimation
	uint32_t next_track_id;			// counter for issuing new IDs
	uint32_t locked_track_id;		// ID of the currently locked drone target
	bool has_locked_target;			// whether a locked target (active or coasting ghost) exists
	float target_confidence;		// confidence [0.0 .. 1.0] of the locked target
	float target_standout;			// background-relative motion standout score (0..255+ scale) of the selected target
	kalman_2d_t ghost_kf;			// inertial state of recently lost locked target
	float ghost_ax;
	float ghost_ay;
	uint16_t ghost_missed_frames;	// frames since locked track disappeared from active_tracks
	pixel_coord_t drone_predicted;	// predicted next position of the detected drone (step 1)
	pixel_coord_t drone_predicted_steps[TRACK_PREDICTION_STEPS_MAX]; // Multi-step predicted trajectory curve
	uint8_t drone_predicted_steps_count;
	bool drone_detected;			// whether a drone was detected in the current frame
} tracker_context_t;


pixel_coord_t update_tracker(
	tracker_context_t *tracker,
	const vector_t *new_centers,
	const vector_t *keypoints,
	const vision_conf_t *vconf,
	const uint8_t dbg_lvl
);

#endif
