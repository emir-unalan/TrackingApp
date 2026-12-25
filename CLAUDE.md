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

cd build && ./deepstreamApp                          # over SSH: DISPLAY=:0 ./deepstreamApp
```

- Run from `build/`: model, config and video paths are relative (`../`).
- The app needs a display (`nveglglessink`). For headless checks, use an equivalent `gst-launch-1.0` pipeline ending in `fakesink`.
- There are no automated tests.

Files needed at runtime that are not in git:
- `models/yolo11m.onnx`
- `models/yolo11m.onnx_b1_gpu0_fp16.engine`: built by `nvinfer` from the ONNX file if missing (slow first start). Specific to the device and TensorRT version.
- `video.mkv` in the repo root: the input hardcoded in `src/main.cpp`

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
- The app does not read these packages yet; it still uses `configs/config_infer_primary_yolo11.txt`.

## Architecture

```
Source (filesrc) -> decodebin -> queue --+
Source (filesrc) -> decodebin -> queue --+-> nvstreammux -> nvinfer -> nvtracker -> [nvmultistreamtiler] -> nvdsosd -> queue -> nveglglessink
                                                                                                                      |
                                                                                                    getResultsProb (pad probe)
```

- `src/main.cpp`: creates the sources and starts the app. Currently four copies of `../video.mkv` in a 2x2 grid.
- `Source`: wraps one GStreamer source element. Types: `c` camera (`nvarguscamerasrc`), `f` file, `r` RTSP, `u` UDP. `setConf(name, value, ...)` sets element properties.
- `App`: owns the pipeline and main loop.
  - `addSource()` adds a decodebin + queue per source; decodebin pads are linked later in `padAddedCallback`.
  - `run()` sets the mux batch size, links everything and blocks in the main loop. It returns `false` if setup fails or the pipeline reports an error, and `main` turns that into exit code 1. The tiler is used only with more than one source.
  - `getResultsProb` reads the tracking metadata (ID, label, confidence) and prints it. This is the place to hook in anything that consumes results.
- `configs/config_infer_primary_yolo11.txt`: `nvinfer` settings (YOLO11m, 640x640, FP16, 80 classes, NMS).
- `nvdsinfer_custom_impl_yolo11/`: `NvDsInferParseCustomYolo` turns raw YOLO output into boxes. It finds the attribute axis by matching `num-detected-classes` + 4 (or + 5 with objectness). NMS is left to `nvinfer`.
- Tracker: NvDCF, with DeepStream's sample `config_tracker_NvDCF_perf.yml`.

To switch models, update `onnx-file`, `model-engine-file`, `labelfile-path`, `num-detected-classes` and, if needed, `infer-dims` in the config.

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
- RTSP and CSI camera sources are linked in code but have not been tested on real streams. Only file sources have.
- Inference runs at batch size 1 while the mux batches all streams. Four 1080p streams run at roughly 15 fps each (headless test).

## Conventions

- Commit messages, README and most code comments are in Turkish; log messages are mostly English with a `[Tracking App]` prefix.
- CMake globs `src/*.cpp`, so re-run the configure step after adding a file.
