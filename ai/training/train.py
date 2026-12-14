"""Train, evaluate, export to ONNX with INT8 weights, and benchmark.

usage: python train.py UT1_DIR OUTPUT_DIR [--majestic majestic_million.csv]
"""
import argparse
import hashlib
import json
import subprocess
import time
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
from onnx import TensorProto as T, helper as h, numpy_helper
from scipy.sparse import csr_matrix
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import confusion_matrix, precision_recall_fscore_support

from data import BUCKETS, features, load


def matrix(rows):
    indices, values, pointers = [], [], [0]
    for domain, _ in rows:
        f = features(domain)
        indices.extend(f)
        values.extend([1 / np.sqrt(len(f))] * len(f))
        pointers.append(len(indices))
    return csr_matrix((values, indices, pointers), shape=(len(rows), BUCKETS), dtype=np.float32), \
        np.array([label for _, label in rows])


def export(model, path):
    """Graph: probability = sigmoid(sum(weight[idx]) / sqrt(count(idx)) + bias)."""
    weights = model.coef_[0].astype(np.float32)
    scale = np.float32(np.abs(weights).max() / 127)
    quantized = np.clip(np.round(weights / scale), -127, 127).astype(np.int8)
    init = [numpy_helper.from_array(a, n) for n, a in (
        ("weights", quantized), ("scale", np.array(scale)), ("zero", np.array(0, np.int8)),
        ("bias", model.intercept_.astype(np.float32)))]
    nodes = [
        h.make_node("Gather", ["weights", "indices"], ["picked_q"]),
        h.make_node("DequantizeLinear", ["picked_q", "scale", "zero"], ["picked"]),
        h.make_node("ReduceSum", ["picked"], ["total"], keepdims=1),
        h.make_node("Size", ["indices"], ["count"]),
        h.make_node("Cast", ["count"], ["count_f"], to=T.FLOAT),
        h.make_node("Sqrt", ["count_f"], ["root"]),
        h.make_node("Div", ["total", "root"], ["mean"]),
        h.make_node("Add", ["mean", "bias"], ["logit"]),
        h.make_node("Sigmoid", ["logit"], ["probability"]),
    ]
    graph = h.make_graph(nodes, "domain_classifier",
                         [h.make_tensor_value_info("indices", T.INT64, ["n"])],
                         [h.make_tensor_value_info("probability", T.FLOAT, [1])], init)
    m = h.make_model(graph, opset_imports=[h.make_opsetid("", 17)], ir_version=9)
    onnx.checker.check_model(m)
    onnx.save(m, path)


def evaluate(session, rows, threshold):
    truth = [label for _, label in rows]
    guess = [int(session.run(None, {"indices": np.array(features(d), np.int64)})[0][0] >= threshold)
             for d, _ in rows]
    p, r, f1, _ = precision_recall_fscore_support(truth, guess, average="binary", zero_division=0)
    tn, fp, fn, tp = map(int, confusion_matrix(truth, guess, labels=[0, 1]).ravel())
    return {"precision": round(float(p), 4), "recall": round(float(r), 4), "f1": round(float(f1), 4),
            "false_positive_rate": round(fp / max(fp + tn, 1), 4), "tn": tn, "fp": fp, "fn": fn, "tp": tp}


def main():
    args = argparse.ArgumentParser()
    args.add_argument("ut1")
    args.add_argument("output")
    args.add_argument("--majestic")
    args = args.parse_args()
    out = Path(args.output)
    out.mkdir(parents=True, exist_ok=True)

    splits = load(args.ut1, args.majestic)
    x, y = matrix(splits["train"])
    vx, vy = matrix(splits["validation"])
    best = None
    for c in (1.0, 4.0, 16.0):  # choose regularization on the validation split only
        model = LogisticRegression(C=c, solver="liblinear", dual=True).fit(x, y)
        score = model.score(vx, vy)
        if best is None or score > best[0]:
            best = (score, c, model)

    path = out / "domain_classifier.onnx"
    export(best[2], path)
    session = ort.InferenceSession(str(path), providers=["CPUExecutionProvider"])
    start = time.perf_counter()
    for domain, _ in splits["test"][:2000]:
        session.run(None, {"indices": np.array(features(domain), np.int64)})
    latency = (time.perf_counter() - start) / min(len(splits["test"]), 2000) * 1000
    commit = subprocess.run(["git", "-C", args.ut1, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    report = {
        "model_sha256": hashlib.sha256(path.read_bytes()).hexdigest(), "model_bytes": path.stat().st_size,
        "parameters": BUCKETS + 1, "ut1_commit": commit, "majestic_used": bool(args.majestic),
        "examples": {k: len(v) for k, v in splits.items()}, "C": best[1],
        "test_threshold_0.5": evaluate(session, splits["test"], 0.5),
        "test_threshold_0.85": evaluate(session, splits["test"], 0.85),
        "python_latency_ms_including_features": round(latency, 3),
    }
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
