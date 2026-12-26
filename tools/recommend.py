#!/usr/bin/env python3
"""Yayın sayısı ve hedef fps için bu cihazda ölçüm yapar, uygun model ve interval önerir.

Etiketli veri seti verilirse hedefe yetişen ayarlar arasından takibi en iyi olan seçilir.
"""
import argparse
import re
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from evaluate import APP, ROOT, evaluate, find_sequences, read_info, sequence_video

MAX_FRAMES = 400      # yayın başına ölçülecek en fazla kare
HEADROOM = 1.05       # hedefin %5 üstü: ölçümler arasındaki küçük farklar için pay
WARMUP = 0.2          # ilk karelerin bu oranı ölçüme katılmaz


def find_package(model):
    package = Path(model) if "/" in model else ROOT / "models" / model
    if not (package / "config_infer.txt").is_file():
        sys.exit(f"HATA: model paketi bulunamadı: {package}\n"
                 "Önce derleyin: python3 tools/build_model.py -m <model.onnx>")
    return package.resolve()


def variant(package, interval, folder):
    """Paketin yalnızca interval değeri farklı, geçici bir kopyası. Asıl paket değişmez."""
    out = folder / f"{package.name}-interval{interval}"
    out.mkdir()
    for f in package.iterdir():
        if f.name != "config_infer.txt":
            (out / f.name).symlink_to(f)
    text = (package / "config_infer.txt").read_text(encoding="utf-8")
    lib = re.search(r"^custom-lib-path=(.*)$", text, re.M)[1]
    text = text.replace(f"custom-lib-path={lib}", f"custom-lib-path={(package / lib).resolve()}")
    text, count = re.subn(r"^interval=.*$", f"interval={interval}", text, flags=re.M)
    if count != 1:
        sys.exit(f"HATA: {package / 'config_infer.txt'} içinde interval ayarı yok.")
    (out / "config_infer.txt").write_text(text, encoding="utf-8")
    return out


def measure_fps(package, video, streams):
    """Aynı videoyu yayın sayısı kadar açar, yayın başına kararlı fps değerini döndürür."""
    cmd = [str(APP), "--model", str(package), "--no-display"] + ["--file", str(video)] * streams
    times, tail = [], []
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace") as p:
        for line in p.stdout:
            if " | Frame " in line:
                times.append(time.monotonic())
                if len(times) == MAX_FRAMES * streams:
                    p.send_signal(signal.SIGINT)
                    break
            elif not line.startswith("Object ID"):
                tail = (tail + [line.rstrip()])[-5:]
        for line in p.stdout:   # kapanana kadar çıktıyı boşalt
            pass
    if p.returncode:
        sys.exit(f"HATA: uygulama {p.returncode} koduyla çıktı:\n" + "\n".join(tail))
    times = times[int(len(times) * WARMUP):]
    if len(times) < 100 * streams:
        sys.exit("HATA: video ölçüm için çok kısa, yayın başına en az 125 kare gerekli.")
    return (len(times) - 1) / (times[-1] - times[0]) / streams


def main():
    ap = argparse.ArgumentParser(description="Bu cihaz için model ve interval önerir.")
    ap.add_argument("models", nargs="+", help="karşılaştırılacak model paketleri")
    ap.add_argument("-s", "--streams", type=int, required=True, help="yayın sayısı")
    ap.add_argument("-f", "--fps", type=float, required=True, help="yayın başına hedef fps")
    ap.add_argument("-d", "--dataset", type=Path, help="MOT biçimindeki etiketli diziler")
    ap.add_argument("-l", "--label", default="person", help="doğruluğu ölçülecek sınıf (varsayılan: person)")
    ap.add_argument("-v", "--video", type=Path, help="hız ölçümünde kullanılacak video (varsayılan: ilk dizi)")
    ap.add_argument("--max-interval", type=int, default=2, help="denenecek en büyük interval (varsayılan: 2)")
    args = ap.parse_args()
    if args.streams < 1 or args.fps <= 0 or args.max_interval < 0:
        ap.error("yayın sayısı ve fps pozitif olmalı, interval negatif olamaz")
    if not args.video and not args.dataset:
        ap.error("--video veya --dataset gerekli")
    if not APP.is_file():
        sys.exit("HATA: önce uygulamayı derleyin: cmake --build build")
    if args.video and not args.video.is_file():
        sys.exit(f"HATA: video bulunamadı: {args.video}")

    packages = [find_package(m) for m in args.models]
    sequences = find_sequences(args.dataset) if args.dataset else []
    video = args.video or sequence_video(sequences[0], read_info(sequences[0]))
    print(f"Hedef: {args.streams} yayın, yayın başına {args.fps:g} fps\n")
    line = "{:<14}{:>9}{:>8}  {:<10}{:>8}{:>8}"
    print(line.format("Model", "interval", "fps", "Hedef", "MOTA", "IDF1"), flush=True)

    fitting = []
    with tempfile.TemporaryDirectory() as tmp:
        for package in packages:
            for interval in range(args.max_interval + 1):
                test = variant(package, interval, Path(tmp))
                fps = measure_fps(test, video, args.streams)
                fits = fps >= args.fps * HEADROOM
                # Doğruluk ölçümü uzun sürer, hedefe yetişmeyen ayarlar için yapılmaz.
                quality = evaluate(str(test), sequences, args.label) if fits and sequences else None
                print(line.format(package.name, interval, f"{fps:.1f}", "yetişiyor" if fits else "yavaş",
                                  f"{100 * quality['mota']:.1f}" if quality else "-",
                                  f"{100 * quality['idf1']:.1f}" if quality else "-"), flush=True)
                if fits:
                    fitting.append((package.name, interval, fps, quality))

    if not fitting:
        sys.exit("\nHiçbir ayar hedefe yetişmedi. Daha küçük bir model, daha az yayın veya daha düşük fps deneyin.")
    if not sequences:
        print("\nHedefe yetişen ayarlar yukarıda. Doğruluk ölçülmedi; aynı modelde en düşük interval'ı tercih edin.\n"
              "Modeller arasında seçim için --dataset ile etiketli video verin.")
        return
    name, interval, fps, quality = max(fitting, key=lambda f: f[3]["idf1"])
    print(f"\nÖneri: {name}, interval {interval} ({fps:.1f} fps, IDF1 {100 * quality['idf1']:.1f})\n"
          f"Uygulamak için configs/build.yaml içinde interval: {interval} yapıp modeli yeniden build edin; "
          "motor yeniden derlenmez.")


if __name__ == "__main__":
    main()
