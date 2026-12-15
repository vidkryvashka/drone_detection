# video stream drone detection

Pure ISO C99 video-stream drone detector and tracker with no external computer-vision libraries.

## close FPV

![](./assets/kalman_fpv.gif)

## distant matrice (mb long loading, pls wait)

![](./assets/matrice.gif)

# principle

## 1. FAST-9 looks for key points

![](./assets/fast9_bevel.jpg)
![](./assets/fast9_mavic.jpg)
<!-- sheet for my datasets
ffmpeg -i output/vidos.mp4 -vf "fps=24,scale=640:-1:flags=lanczos,split[s0][s1];[s0]palettegen[p];[s1][p]paletteuse" assets/kalman_fpv.gif
ffmpeg -i output/dildo.mp4 -vf "fps=24,scale=1920:-1:flags=lanczos,split[s0][s1];[s0]palettegen[p];[s1][p]paletteuse" assets/matrice.gif
-->

## 2. DBSCAN groups them into clusters

Spatial uniform-grid DBSCAN groups key points into cluster centroids, with optional recursive merging and geometric filtering.

![](./assets/dbscan_mavic.jpg "width=400px")

## 3. Kalman tracking looks for suspicious dynamics between frames

- Robust background-motion compensation separates camera panning from moving targets.
- 2D constant-velocity Kalman filter with multi-step curved trajectory extrapolation.
- Kinematic confidence & inertial target lock (`confidence_hardness`) prevents random background noise at the opposite side of the frame from hijacking the locked target.
- Configurable prediction reactivity (`reactivity_threshold`, `0..255`) controls how strongly the target's motion must stand out from the background before drawing the predicted trajectory.
- Optional keypoint-relative motion mode (`relative_to_keypoints`) computes each cluster center's relative movement against all frame keypoints instead of other cluster centers.

## compile

```sh
make                      # builds bin/program (auto-downloads stb headers, SIMD=1 by default)
make SIMD=0               # build without SIMD
make test                 # quick single-image test on assets/mavic_in_bush.jpg
bear -- make clean compile # generates compile_commands.json for clangd
```

## how to use

### parameters

```
-h --help
-c --config          path to toml vision config file (default: vconf.toml)
-j --threads         worker thread count
-i --input           path to image file, directory, or video file (frames extracted to ./tmp/video_images)
-o --output_dir      path to folder for frames output (default: output)
-d --dim_coef        0 - 16, 0 is black img output (points only), default 2
   --output_video    path to video saving location (default: output/dildo.mp4)
   --dbg_lvl         0 | 1 | 2
```

### vision config (`vconf.toml`)

Scale-independent vision parameters (distances are expressed as `%` of the frame diagonal):

```toml
fast9_threshold = 40

[dbscan]
max_distance = 3.0                 # % of frame diagonal
min_cluster_size = 3
min_clusters_count_merge = 24
enable_geometric_filtering = false

[track]
max_distance = 1.8                 # % of frame diagonal per frame
max_missed = 5
deviation_squared_threshold = 8
prediction_steps = 5               # 0..10 future frames to extrapolate
confidence_hardness = 0.1          # >= 0.0: 0 disables confidence lock, 1.0 default, >1.0 stricter
reactivity_threshold = 10          # 0..255: 0 reacts to any movement, higher requires stronger standout motion for prediction
relative_to_keypoints = false      # true: compute cluster motion relative to all keypoints; false: relative to other cluster centers
```

### examples

```sh
# single image (defaults to dbg_lvl=2)
./bin/program assets/mavic_in_bush.jpg -d 5

# mp4 video -> extracts frames to ./tmp/video_images -> annotated video
./bin/program -c vconf.toml -i input.mp4 -o output --output_video output/vidos.mp4
# (or pass video directly as positional argument)
./bin/program -c vconf.toml input.mp4

# directory of numbered frames -> annotated video
./bin/program -c vconf.toml \
              -i "$INPUT" \
              -o "$INTERMEDIATE_OUTPUT_DIR" \
              -d 0 \
              --dbg_lvl "$DBG_LVL" \
              --output_video "$INTERMEDIATE_OUTPUT_DIR/vidos.mp4"

# or via helper script
./run.sh <input_dir> [output_dir] [dbg_lvl]
```

Folder with images must contain numbered filenames (`1.jpg`, `2.jpg`, ...). Then `ffmpeg` glues the output frames into a video.

## Dependencies for loading & saving (I/O) image & video demo

Single-file libs in `include/foreign/` (downloaded automatically by `Makefile`):
- [stb_image.h](https://raw.githubusercontent.com/nothings/stb/master/stb_image.h)
- [stb_image_write.h](https://raw.githubusercontent.com/nothings/stb/master/stb_image_write.h)
- `ffmpeg` installed (for assembling output video)
