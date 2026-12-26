#!/usr/bin/env python3
"""Model paketlerini etiketli videolarla sınar: tespit ve takip doğruluğu.

Veri seti MOT biçimindedir: <dizi>/seqinfo.ini, <dizi>/gt/gt.txt, <dizi>/img1/
"""
import argparse
import configparser
import csv
import subprocess
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

import numpy as np
from scipy.optimize import linear_sum_assignment

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "build/deepstreamApp"
IOU_MIN = 0.5
# MOT17: hedef sınıf 1 (yaya). Bu sınıflarla eşleşen tespitler ne doğru ne yanlış sayılır.
TARGET_CLASS = 1
IGNORED_CLASSES = {2, 7, 8, 12}


def iou_matrix(a, b):
    """a, b: (N, 4) dizileri, [left, top, width, height]"""
    if not len(a) or not len(b):
        return np.zeros((len(a), len(b)))
    top_left = np.maximum(a[:, None, :2], b[None, :, :2])
    bottom_right = np.minimum(a[:, None, :2] + a[:, None, 2:], b[None, :, :2] + b[None, :, 2:])
    inter = np.prod(np.clip(bottom_right - top_left, 0, None), axis=2)
    union = np.prod(a[:, 2:], axis=1)[:, None] + np.prod(b[:, 2:], axis=1)[None] - inter
    return inter / np.maximum(union, 1e-9)


def read_ground_truth(path):
    """Kare -> (id, kutu, sınıf, sayılır mı) dizileri"""
    frames = defaultdict(list)
    with path.open() as f:
        for row in csv.reader(f):
            v = [float(x) for x in row]
            frames[int(v[0])].append((int(v[1]), v[2:6], int(v[7]), v[6] != 0))
    return frames


def read_results(path, label):
    """Uygulamanın CSV çıktısı. Uygulama kareleri 0'dan, MOT 1'den sayar."""
    frames = defaultdict(list)
    with path.open() as f:
        for r in csv.DictReader(f):
            if r["label"] == label:
                box = [float(r[k]) for k in ("left", "top", "width", "height")]
                frames[int(r["frame"]) + 1].append((int(r["id"]), box))
    return frames


def score(truth, results, frame_count):
    """MOTA ve IDF1'i bileşenleriyle hesaplar (CLEAR MOT, Identity)."""
    c = defaultdict(int)
    last_id = {}          # gerçek nesne -> en son eşleştiği takip kimliği
    previous = {}         # bir önceki karedeki eşleşmeler
    pairs = defaultdict(int)
    gt_frames, res_frames = defaultdict(int), defaultdict(int)

    for frame in range(1, frame_count + 1):
        gt, res = truth.get(frame, []), results.get(frame, [])
        gt_box = np.array([g[1] for g in gt], float).reshape(-1, 4)
        res_box = np.array([r[1] for r in res], float).reshape(-1, 4)

        # Yok sayılacak nesnelerle eşleşen sonuçları çıkar.
        iou = iou_matrix(gt_box, res_box)
        cost = np.where(iou >= IOU_MIN - 1e-9, iou, 0)
        drop = {int(j) for i, j in zip(*linear_sum_assignment(-cost))
                if cost[i, j] > 0 and gt[i][2] in IGNORED_CLASSES}
        keep_res = [j for j in range(len(res)) if j not in drop]
        keep_gt = [i for i, g in enumerate(gt) if g[2] == TARGET_CLASS and g[3]]
        iou = iou[np.ix_(keep_gt, keep_res)]
        gt_ids = [gt[i][0] for i in keep_gt]
        res_ids = [res[j][0] for j in keep_res]

        for i in gt_ids:
            gt_frames[i] += 1
        for j in res_ids:
            res_frames[j] += 1
        valid = iou >= IOU_MIN - 1e-9
        for i, j in zip(*np.nonzero(valid)):
            pairs[gt_ids[i], res_ids[j]] += 1

        # Önceki karedeki eşleşme hâlâ geçerliyse korunur.
        same = np.array([[previous.get(g) == r for r in res_ids] for g in gt_ids]).reshape(iou.shape)
        weight = np.where(valid, iou + 1000 * same, 0)
        matches = {gt_ids[i]: res_ids[j] for i, j in zip(*linear_sum_assignment(-weight)) if weight[i, j] > 0}
        c["switches"] += sum(g in last_id and last_id[g] != r for g, r in matches.items())
        last_id.update(matches)
        previous = matches
        c["tp"] += len(matches)
        c["fn"] += len(gt_ids) - len(matches)
        c["fp"] += len(res_ids) - len(matches)

    # IDF1: her gerçek nesneye tüm video boyunca tek bir takip kimliği atanır.
    if pairs:
        rows = {g: k for k, g in enumerate(gt_frames)}
        cols = {r: k for k, r in enumerate(res_frames)}
        table = np.zeros((len(rows), len(cols)))
        for (g, r), n in pairs.items():
            table[rows[g], cols[r]] = n
        c["idtp"] = int(table[linear_sum_assignment(-table)].sum())
    return c


def ratio(a, b):
    return a / b if b else 0.0


def summary(c):
    total, found = c["tp"] + c["fn"], c["tp"] + c["fp"]
    return {"recall": ratio(c["tp"], total), "precision": ratio(c["tp"], found),
            "mota": 1 - ratio(c["fn"] + c["fp"] + c["switches"], total) if total else 0.0,
            "idf1": ratio(2 * c["idtp"], total + found), "switches": c["switches"]}


def sequence_video(seq, info):
    """Kareleri bir kez videoya çevirir, sonraki çalıştırmalarda yeniden kullanır."""
    video = seq / "video.mp4"
    if not video.is_file():
        part = seq / "video.part.mp4"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-framerate", info["frameRate"],
                        "-i", str(seq / info["imDir"] / f"%06d{info['imExt']}"),
                        "-c:v", "libx264", "-preset", "veryfast", "-crf", "15", "-pix_fmt", "yuv420p",
                        str(part)], check=True)
        part.rename(video)
    return video


def run_app(model, video, output, log):
    with log.open("w") as f:
        code = subprocess.run([str(APP), "--model", model, "--file", str(video), "--output", str(output),
                               "--no-display"], stdout=f, stderr=subprocess.STDOUT).returncode
    if code:
        sys.exit(f"HATA: uygulama {code} koduyla çıktı:\n" + "\n".join(log.read_text().splitlines()[-5:]))
    return sum(" | Frame " in line for line in log.open(errors="replace"))


def find_sequences(dataset):
    sequences = sorted(p.parent for p in dataset.glob("*/seqinfo.ini"))
    if not sequences:
        sys.exit(f"HATA: {dataset} içinde MOT dizisi yok.")
    return sequences


def read_info(seq):
    ini = configparser.ConfigParser()
    ini.optionxform = str
    ini.read(seq / "seqinfo.ini")
    return ini["Sequence"]


def evaluate(model, sequences, label, on_sequence=None):
    """Modeli bütün dizilerde çalıştırır, toplam özeti döndürür."""
    total = defaultdict(int)
    with tempfile.TemporaryDirectory() as tmp:
        out, log = Path(tmp) / "out.csv", Path(tmp) / "app.log"
        for seq in sequences:
            info = read_info(seq)
            expected = int(info["seqLength"])
            frames = run_app(model, sequence_video(seq, info), out, log)
            if frames != expected:
                sys.exit(f"HATA: {seq.name}: {expected} kareden {frames} tanesi işlendi.")
            counts = score(read_ground_truth(seq / "gt/gt.txt"), read_results(out, label), expected)
            for k, v in counts.items():
                total[k] += v
            if on_sequence:
                on_sequence(seq.name, summary(counts))
    return summary(total)


def main():
    ap = argparse.ArgumentParser(description="Model paketlerinin tespit ve takip doğruluğunu ölçer.")
    ap.add_argument("models", nargs="+", help="model paketi adları veya klasörleri")
    ap.add_argument("-d", "--dataset", type=Path, required=True, help="MOT biçimindeki dizilerin klasörü")
    ap.add_argument("-l", "--label", default="person", help="modelin ölçülecek sınıfı (varsayılan: person)")
    args = ap.parse_args()
    if not APP.is_file():
        sys.exit("HATA: önce uygulamayı derleyin: cmake --build build")
    sequences = find_sequences(args.dataset)

    line = "{:<14}{:<18}{:>9}{:>9}{:>8}{:>8}{:>13}"
    print(line.format("Model", "Video", "Bulunan", "Doğru", "MOTA", "IDF1", "Kimlik değ."))
    for model in args.models:
        total = evaluate(model, sequences, args.label, lambda name, s: show(line, model, name, s))
        show(line, model, "TOPLAM", total)


def show(line, model, name, s):
    print(line.format(Path(model).name, name, f"%{100 * s['recall']:.1f}", f"%{100 * s['precision']:.1f}",
                      f"{100 * s['mota']:.1f}", f"{100 * s['idf1']:.1f}", s["switches"]), flush=True)


if __name__ == "__main__":
    main()
