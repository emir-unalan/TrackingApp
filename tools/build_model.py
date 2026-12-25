#!/usr/bin/env python3
"""ONNX modelden cihaza özel DeepStream paketi üretir: models/<name>/

Paket: model.onnx, TensorRT motoru, labels.txt, config_infer.txt, build.json
"""
import argparse
import ast
import hashlib
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parent.parent
PARSER_LIB = ROOT / "nvdsinfer_custom_impl_yolo11/libnvdsinfer_custom_impl_yolo11.so"
NETWORK_MODE = {"fp32": 0, "fp16": 2}
DEFAULTS = {"model": None, "name": "auto", "confidence": 0.45}
ADVANCED = {"precision": "auto", "batch": "auto", "interval": 0,
            "nms_iou": 0.45, "topk": 300, "labels": "auto"}


class BuildError(Exception):
    pass


def merge(defaults, given, where):
    given = given or {}
    if not isinstance(given, dict):
        raise BuildError(f"{where}: anahtar/değer listesi bekleniyordu.")
    unknown = sorted(set(given) - set(defaults))
    if unknown:
        raise BuildError(f"{where}: bilinmeyen ayar: {', '.join(map(str, unknown))}")
    return {**defaults, **given}


def number(opts, key, kind, low, high):
    value = opts[key]
    allowed = int if kind is int else (int, float)
    if isinstance(value, bool) or not isinstance(value, allowed) or not low <= value <= high:
        raise BuildError(f"{key}: {low} ile {high} arasında olmalı, verilen: {value!r}")
    return kind(value)


def load_options(path, model, name):
    try:
        data = yaml.safe_load(path.read_text(encoding="utf-8")) or {}
    except (OSError, UnicodeDecodeError, yaml.YAMLError) as e:
        raise BuildError(f"Ayar dosyası okunamadı: {e}")
    if not isinstance(data, dict):
        raise BuildError(f"{path.name}: anahtar/değer listesi bekleniyordu.")
    adv = merge(ADVANCED, data.pop("advanced", None), "advanced")
    opts = merge(DEFAULTS, data, path.name)
    # Komut satırından gelen model bulunulan klasöre, dosyadaki proje köküne göredir.
    if model:
        opts["model"], opts["name"] = Path(model).resolve(), "auto"
    elif opts["model"]:
        opts["model"] = ROOT / str(opts["model"])
    else:
        raise BuildError("model belirtilmemiş.")
    if name:
        opts["name"] = name
    if opts["name"] == "auto":
        opts["name"] = opts["model"].stem
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", str(opts["name"])):
        raise BuildError(f"name yalnızca harf, rakam, nokta, - ve _ içerebilir: {opts['name']!r}")

    if adv["precision"] == "auto":
        adv["precision"] = "fp16"
    if adv["precision"] not in NETWORK_MODE:
        raise BuildError(f"precision fp16 veya fp32 olmalı, verilen: {adv['precision']!r}")
    if adv["batch"] == "auto":
        adv["batch"] = 1
    opts["confidence"] = number(opts, "confidence", float, 0, 1)
    adv["nms_iou"] = number(adv, "nms_iou", float, 0, 1)
    adv["batch"] = number(adv, "batch", int, 1, 64)
    adv["interval"] = number(adv, "interval", int, 0, 1000)
    adv["topk"] = number(adv, "topk", int, 1, 10000)
    return {**opts, **adv}


def inspect_model(path, batch, labels_path):
    """Giriş boyutunu ve etiketleri okur, modelin parser ile uyumunu denetler."""
    try:
        import onnx
    except ImportError:
        raise BuildError("Python 'onnx' paketi gerekli: pip3 install onnx")
    if not path.is_file():
        raise BuildError(f"Model bulunamadı: {path}")
    try:
        model = onnx.load(str(path), load_external_data=False)
    except Exception as e:
        raise BuildError(f"ONNX okunamadı: {e}")

    meta = {p.key: p.value for p in model.metadata_props}
    if meta.get("task", "detect") != "detect":
        raise BuildError(f"Yalnızca tespit (detect) modelleri destekleniyor, bu model: {meta['task']}")

    def shape(value):
        return [d.dim_value or None for d in value.type.tensor_type.shape.dim]

    weights = {i.name for i in model.graph.initializer}
    inputs = [i for i in model.graph.input if i.name not in weights]
    if len(inputs) != 1 or len(shape(inputs[0])) != 4 or shape(inputs[0])[1] not in (3, None):
        raise BuildError("Tek girişli, 3 kanallı (NCHW) bir görüntü modeli bekleniyordu.")
    model_batch, _, height, width = shape(inputs[0])
    if model_batch and model_batch != batch:
        raise BuildError(f"Model sabit batch {model_batch} ile dışa aktarılmış, istenen batch {batch}. "
                         "ONNX'i dynamic=True ile dışa aktarın ya da batch değerini değiştirin.")
    if not height or not width:
        try:
            height, width = ast.literal_eval(meta["imgsz"])
        except (KeyError, ValueError, SyntaxError, TypeError):
            raise BuildError("Giriş boyutu dinamik ve ONNX'te imgsz bilgisi yok.")

    if labels_path != "auto":
        try:
            text = (ROOT / str(labels_path)).read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError) as e:
            raise BuildError(f"Etiket dosyası okunamadı: {e}")
        labels = [line.strip() for line in text.splitlines() if line.strip()]
    else:
        try:
            names = ast.literal_eval(meta["names"])
            labels = [str(names[i]) for i in range(len(names))]
        except (KeyError, ValueError, SyntaxError, TypeError):
            raise BuildError("ONNX'te sınıf isimleri yok, advanced.labels ile etiket dosyası verin.")
    if not labels:
        raise BuildError("Etiket listesi boş.")

    # Parser 4 kutu + sınıf (veya 5 + sınıf) özniteliği arar.
    output = shape(model.graph.output[0])
    if len(output) != 3:
        raise BuildError(f"Desteklenmeyen model çıktısı: {output}. NMS'siz YOLO çıktısı bekleniyor.")
    if all(output[1:]) and not {len(labels) + 4, len(labels) + 5} & set(output[1:]):
        raise BuildError(f"Model çıktısı {output}, {len(labels)} sınıfla uyuşmuyor.")
    return int(height), int(width), labels


def infer_config(o, height, width, labels, engine):
    # Yollar bu dosyanın klasörüne göredir.
    return f"""# tools/build_model.py tarafından üretildi, elle değiştirmeyin.
[property]
gpu-id=0
onnx-file=model.onnx
model-engine-file={engine}
labelfile-path=labels.txt
batch-size={o['batch']}
# 0=FP32  2=FP16
network-mode={NETWORK_MODE[o['precision']]}
infer-dims=3;{height};{width}
net-scale-factor=0.0039215697906911373
model-color-format=0
offsets=0;0;0
maintain-aspect-ratio=1
symmetric-padding=1
num-detected-classes={len(labels)}
interval={o['interval']}
gie-unique-id=1
process-mode=1
network-type=0
parse-bbox-func-name=NvDsInferParseCustomYolo
custom-lib-path=../../{PARSER_LIB.relative_to(ROOT)}
cluster-mode=2

[class-attrs-all]
pre-cluster-threshold={o['confidence']}
nms-iou-threshold={o['nms_iou']}
topk={o['topk']}
"""


def build_engine(out, batch):
    """nvinfer'i birkaç boş kareyle çalıştırır; motor yoksa derlenip kaydedilir."""
    cmd = ["gst-launch-1.0", "videotestsrc", f"num-buffers={batch * 4}", "!", "nvvideoconvert", "!",
           "video/x-raw(memory:NVMM),format=NV12,width=1280,height=720", "!", "m.sink_0",
           "nvstreammux", "name=m", f"batch-size={batch}", "width=1280", "height=720", "!",
           "nvinfer", f"config-file-path={out / 'config_infer.txt'}", "!", "fakesink", "sync=false"]
    log = out / "build.log"
    with log.open("w") as f:
        code = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT).returncode
    return code == 0, log


def device_info():
    def read(path):
        try:
            return Path(path).read_text(errors="replace").strip("\0\n ")
        except OSError:
            return "bilinmiyor"
    trt = subprocess.run(["dpkg-query", "-W", "-f=${Version}", "libnvinfer10"],
                         capture_output=True, text=True).stdout
    return {"device": read("/proc/device-tree/model"), "tensorrt": trt or "bilinmiyor"}


def main():
    ap = argparse.ArgumentParser(description="ONNX modelden cihaza özel DeepStream paketi üretir.")
    ap.add_argument("-c", "--config", type=Path, default=ROOT / "configs/build.yaml")
    ap.add_argument("-m", "--model", help="ayar dosyasındaki model yerine kullanılacak ONNX")
    ap.add_argument("-n", "--name", help="çıktı klasörünün adı")
    ap.add_argument("--dry-run", action="store_true", help="hiçbir şey yazmadan ayarları göster")
    args = ap.parse_args()

    o = load_options(args.config, args.model, args.name)
    height, width, labels = inspect_model(o["model"], o["batch"], o["labels"])
    dev = device_info()
    out = ROOT / "models" / o["name"]
    engine = out / f"model.onnx_b{o['batch']}_gpu0_{o['precision']}.engine"
    config = infer_config(o, height, width, labels, engine.name)

    print(f"Cihaz  : {dev['device']} (TensorRT {dev['tensorrt']})")
    print(f"Model  : {o['model'].name}, {width}x{height}, {len(labels)} sınıf")
    print(f"Ayarlar: {o['precision']}, batch {o['batch']}, interval {o['interval']}, "
          f"confidence {o['confidence']}, nms_iou {o['nms_iou']}, topk {o['topk']}")
    if args.dry_run:
        print(config)
        return
    if not PARSER_LIB.is_file():
        raise BuildError("YOLO parser derlenmemiş: make -C nvdsinfer_custom_impl_yolo11 CUDA_VER=12.6")

    # Motor yalnızca bunlardan biri değişince yeniden derlenir.
    key = {"onnx_sha256": hashlib.sha256(o["model"].read_bytes()).hexdigest(),
           "input": [height, width], "batch": o["batch"], "precision": o["precision"], **dev}
    info = out / "build.json"
    try:
        cached = json.loads(info.read_text())["engine_key"] == key and engine.is_file()
    except (OSError, ValueError, KeyError, TypeError):
        cached = False

    out.mkdir(parents=True, exist_ok=True)
    if not cached:
        info.unlink(missing_ok=True)
        for old in out.glob("model.onnx_b*.engine"):
            old.unlink()
        shutil.copyfile(o["model"], out / "model.onnx")
    (out / "labels.txt").write_text("\n".join(labels) + "\n", encoding="utf-8")
    (out / "config_infer.txt").write_text(config, encoding="utf-8")

    print("Motor  : güncel, yeniden derlenmiyor; paket doğrulanıyor." if cached
          else "Motor  : derleniyor, büyük modellerde uzun sürebilir...", flush=True)
    start = time.time()
    ok, log = build_engine(out, o["batch"])
    if not ok or not engine.is_file():
        raise BuildError(f"nvinfer başarısız oldu, ayrıntılar: {log}")
    settings = {k: str(v) if isinstance(v, Path) else v for k, v in o.items()}
    info.write_text(json.dumps({"engine_key": key, "options": settings}, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")
    print(f"Hazır  : {out.relative_to(ROOT)}/ ({time.time() - start:.0f} sn)")


if __name__ == "__main__":
    try:
        main()
    except BuildError as e:
        sys.exit(f"HATA: {e}")
