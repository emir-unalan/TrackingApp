# TrackingApp

Real-time multi-object detection and tracking on NVIDIA Jetson, written in C++17 on GStreamer + DeepStream. It grew out of JetsonApp (hand-written CUDA/TensorRT inference); the goal here is a flexible, optimized tracking pipeline that can take different models and sources: models are trained in Colab on different datasets, then built on the target device, where all inference settings are chosen.

README.md (Turkish) explains the GStreamer/DeepStream concepts behind the design.

## Environment

- Development board: Jetson on L4T R36.5.2, CUDA 12.6, TensorRT 10.3, DeepStream 7.1, GStreamer 1.20
- DeepStream is expected at `/opt/nvidia/deepstream/deepstream`

## Build and run

```bash
make -C nvdsinfer_custom_impl_yolo11 CUDA_VER=12.6   # YOLO11 output parser (.so)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4

python3 tools/build_model.py -m models/yolo11s.onnx  # model package, once per model

./build/deepstreamApp --model yolo11s --file a.mp4 --rtsp rtsp://...   # over SSH: DISPLAY=:0
./build/deepstreamApp --model yolo11s --camera 0 --no-display
```

- `--model` takes a package name in `models/` or a folder path. Sources (`--file`, `--rtsp`, `--camera`) can be repeated and mixed.
- `--output file.csv` writes every tracked object per frame; boxes are in the source video's own resolution.
- Without `--no-display` the app needs a display (`nveglglessink`). Ctrl+C stops it cleanly.
- Exit codes: 0 finished, 1 pipeline error, 2 wrong arguments or missing package.
- There are no automated tests.

Don't commit models, engines or videos.

## Building a model package

```bash
python3 tools/build_model.py                      # uses configs/build.yaml
python3 tools/build_model.py -m best.onnx -n uav  # another model, output in models/uav/
python3 tools/build_model.py --dry-run            # validate and print, write nothing
```

- Input is a YOLO detection ONNX exported without NMS. Class names and input size come from its metadata.
- `configs/build.yaml` has basic options at the top and advanced ones under `advanced:`.
- The package in `models/<name>/` holds the ONNX copy, TensorRT engine, labels, `config_infer.txt` and `build.json`. It is git-ignored.
- The engine is rebuilt only when the ONNX, input size, batch, precision, device or TensorRT version changes. Builds take minutes.
- Needs the Python `onnx` and `yaml` packages and the compiled YOLO parser.

## Measuring accuracy

```bash
python3 tools/evaluate.py yolo11s yolo11m -d ~/datasets/MOT17   # --label car for another class
```

- Runs the app on labelled sequences in MOT format (`seqinfo.ini`, `gt/gt.txt`, `img1/`) and prints recall, precision, MOTA, IDF1 and ID switches. Results match TrackEval exactly on MOT17.
- Ground truth class 1 is the target; classes 2, 7, 8 and 12 are ignored, as in MOT17.
- Needs `numpy`, `scipy` and `ffmpeg`. Datasets stay out of git; MOT17 is CC BY-NC-SA 3.0.

## Choosing settings for a target

```bash
python3 tools/recommend.py yolo11s yolo11m --streams 4 --fps 30 --dataset ~/datasets/MOT17
python3 tools/recommend.py yolo11s --streams 4 --fps 30 --video a.mp4   # speed only
```

- Measures each package with `interval` 0, 1 and 2 on this device and recommends the one with the best IDF1 among those that reach the target with 5% headroom. Packages are not modified.
- Speed is measured headless with file sources, so window drawing and live-stream decoding are not included.
- Keep the GPU free while it runs.

## Architecture

```
Source (filesrc) -> decodebin -> queue --+
Source (filesrc) -> decodebin -> queue --+-> nvstreammux -> nvinfer -> nvtracker -> [nvmultistreamtiler] -> nvdsosd -> queue -> nveglglessink | fakesink
                                                                           |
                                                             getResultsProb (pad probe)
```

- `src/main.cpp`: parses the command line, finds the model package, creates the sources and starts the app.
- `Source`: wraps one GStreamer source element. Types: `c` camera (`nvarguscamerasrc`), `f` file, `r` RTSP, `u` UDP. `setConf(name, value, ...)` sets element properties.
- `App`: owns the pipeline and main loop.
  - `addSource()` adds a decodebin + queue per source; decodebin pads are linked later in `padAddedCallback`.
  - `run()` sets the mux batch size, links everything and blocks in the main loop. It returns `false` if setup fails or the pipeline reports an error, and `main` turns that into exit code 1. The tiler is used only when several sources are shown in a window; its grid follows the source count.
  - `getResultsProb` reads the tracking metadata (ID, label, confidence) and prints it per source. It sits on the tracker output, before the tiler merges the streams. This is the place to hook in anything that consumes results.
- `tools/build_model.py` + `configs/build.yaml`: produce the model package the app loads.
- `nvdsinfer_custom_impl_yolo11/`: `NvDsInferParseCustomYolo` turns raw YOLO output into boxes. It finds the attribute axis by matching `num-detected-classes` + 4 (or + 5 with objectness). NMS is left to `nvinfer`.
- Tracker: NvDCF, with DeepStream's sample `config_tracker_NvDCF_perf.yml`.

## Roadmap

From the README:
- [ ] Support for different NVIDIA AI boards
- [ ] Multi-stream support (works for file sources; still unchecked in the README)
- [ ] GUI and CLI for settings
- [ ] Automatic configuration for different models
- [ ] ROS2 integration
- [ ] Quantization options
- [ ] Sensor data support

## Known issues

- UDP sources need `caps` set (e.g. `application/x-rtp, ...`); `Source` does not do this yet.
- RTSP has only been tested with a local H.264 test server. If the stream drops, the app exits with code 1 instead of reconnecting.
- The CSI camera source has not been tested.
- YOLO11s (80 classes) reaches about 23-27 fps per stream on four 1080p streams with `interval=0` and 35-44 with `interval=1`; YOLO11m about 15 with `interval=0`. Batch 4 gained only about 2%.
- `interval=2` measured slower than `interval=1` for YOLO11s on four streams; the cause is not known.

## Conventions

- Commit messages, README and most code comments are in Turkish; log messages are mostly English with a `[Tracking App]` prefix.
- CMake globs `src/*.cpp`, so re-run the configure step after adding a file.
