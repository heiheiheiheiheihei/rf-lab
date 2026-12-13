#!/usr/bin/env python3
"""case_check.py — 外壳 STL 外发打印前自检(尺寸/体积/水密/壁厚)。

外发 3D 打印前跑一遍,不要等平台人工审图退回:
嘉立创 3D 打印的硬规则是「壁厚 >1.2mm、薄处不低于 0.8mm」,材料精度 ±0.2~0.3mm,
所以名义 0.8mm 打出来可能只有 0.6mm。**自动报价不查壁厚,人工审图才查**,退回一轮
就是 2~5 天返工。

测的是"法向探针"厚度:在外表面取面积加权的采样点,沿外法向反方向打射线,取最近的
另一面距离。不用射线全扫(会被外棱骗出假阳性),也不做球开运算。

用法:
    python3 tools/case_check.py hardware/case-slim-*.stl
    python3 tools/case_check.py --min-wall 1.0 hardware/case-slim-base.stl
    python3 tools/case_check.py --samples 6000 --json out.json hardware/*.stl

退出码:0 = 全部通过;1 = 有文件壁厚低于 --min-wall(或模型不水密)。
依赖:numpy(仅此工具需要,不进 CI)。
"""
from __future__ import annotations

import argparse
import glob
import json
import os
import struct
import sys

import numpy as np

# 平台门槛(嘉立创 3D 打印上传区原文):壁厚 >1.2mm,薄处不低于 0.8mm
PLATFORM_HARD_MIN_MM = 0.8
PLATFORM_RECOMMEND_MM = 1.2


def load_stl(path: str) -> np.ndarray:
    """读二进制/ASCII STL,返回 (n,3,3) 三角面数组。"""
    data = open(path, "rb").read()
    if data[:5] == b"solid" and b"facet" in data[:400]:
        tris, cur = [], []
        for line in data.decode("utf-8", "replace").splitlines():
            f = line.split()
            if f and f[0] == "vertex":
                cur.append(tuple(float(x) for x in f[1:4]))
                if len(cur) == 3:
                    tris.append(tuple(cur))
                    cur = []
        return np.array(tris, dtype=np.float64)
    n = struct.unpack("<I", data[80:84])[0]
    raw = np.frombuffer(data[84 : 84 + n * 50], dtype=np.uint8).reshape(n, 50)
    return raw[:, 12:48].copy().view("<f4").reshape(n, 3, 3).astype(np.float64)


def mesh_stats(tris: np.ndarray) -> dict:
    """外形尺寸、体积、水密性。体积用散度定理,只对闭合网格成立。"""
    v = tris.reshape(-1, 3)
    bbox = v.max(0) - v.min(0)
    vol = float(
        np.einsum("ij,ij->i", tris[:, 0], np.cross(tris[:, 1], tris[:, 2])).sum() / 6.0
    )
    edges: dict[tuple, int] = {}
    for tri in tris:
        k = [tuple(np.round(p, 4)) for p in tri]
        for i in range(3):
            e = tuple(sorted((k[i], k[(i + 1) % 3])))
            edges[e] = edges.get(e, 0) + 1
    open_edge = sum(1 for c in edges.values() if c != 2)
    normals = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    area = float(0.5 * np.linalg.norm(normals, axis=1).sum())
    return {
        "bbox_mm": [round(float(x), 2) for x in bbox],
        "tris": int(len(tris)),
        "volume_cm3": round(abs(vol) / 1000.0, 3),
        "surface_cm2": round(area / 100.0, 1),
        "watertight": open_edge == 0,
        "open_edges": int(open_edge),
    }


def probe_thickness(tris: np.ndarray, origin: np.ndarray, direction: np.ndarray,
                    eps: float = 0.02) -> np.ndarray:
    """对每个 (origin, direction) 沿方向找最近交点距离。返回 nan 表示打不到。"""
    v0 = tris[:, 0]
    e1 = tris[:, 1] - v0
    e2 = tris[:, 2] - v0
    out = np.full(len(origin), np.nan)
    for i in range(len(origin)):
        d = direction[i]
        o = origin[i] + d * eps
        h = np.cross(d, e2)
        a = np.einsum("ij,ij->i", e1, h)
        ok = np.abs(a) > 1e-9
        f = np.zeros_like(a)
        f[ok] = 1.0 / a[ok]
        s = o - v0
        u = f * np.einsum("ij,ij->i", s, h)
        q = np.cross(s, e1)
        vv = f * np.einsum("ij,j->i", q, d)
        tt = f * np.einsum("ij,ij->i", e2, q)
        hit = (
            ok
            & (u >= -1e-9)
            & (vv >= -1e-9)
            & ((u + vv) <= 1 + 1e-9)
            & (tt > 1e-6)
        )
        if hit.any():
            out[i] = tt[hit].min()
    return out


def wall_stats(tris: np.ndarray, samples: int, seed: int = 7) -> dict:
    """法向探针测壁厚:面积加权采样外表面点,沿外法向内侧打射线。"""
    n = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    area = 0.5 * np.linalg.norm(n, axis=1)
    rng = np.random.default_rng(seed)
    idx = rng.choice(len(tris), size=min(samples, len(tris)), p=area / area.sum())
    centre = tris[idx].mean(1)
    norm = np.linalg.norm(n[idx], axis=1)
    norm[norm == 0] = 1.0
    th = probe_thickness(tris, centre, -(n[idx] / norm[:, None]))
    keep = ~np.isnan(th) & (th > 0.01) & (th < 30.0)
    th, pts = th[keep], centre[keep]
    if not len(th):
        return {"n": 0}
    p = np.percentile(th, [1, 5, 50])
    thin = th < PLATFORM_HARD_MIN_MM
    return {
        "n": int(len(th)),
        "min_mm": round(float(th.min()), 2),
        "p1_mm": round(float(p[0]), 2),
        "p5_mm": round(float(p[1]), 2),
        "median_mm": round(float(p[2]), 2),
        "below_0.8_pct": round(float(100 * thin.mean()), 1),
        "below_1.2_pct": round(float(100 * (th < PLATFORM_RECOMMEND_MM).mean()), 1),
        "thin_spots": [
            {
                "mm": round(float(t), 2),
                "xyz": [round(float(x), 2) for x in q],
            }
            for t, q in sorted(zip(th[thin], pts[thin]), key=lambda z: z[0])[:8]
        ],
    }


def write_stl(path: str, tris: np.ndarray) -> None:
    """写二进制 STL(带面法向),给打印平台用。"""
    dt = np.dtype([("n", "<f4", (3,)), ("v", "<f4", (3, 3)), ("attr", "<u2")])
    arr = np.zeros(len(tris), dtype=dt)
    arr["v"] = tris.astype("<f4")
    nor = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    ln = np.linalg.norm(nor, axis=1)
    ln[ln == 0] = 1.0
    arr["n"] = (nor / ln[:, None]).astype("<f4")
    with open(path, "wb") as fh:
        fh.write(b"case_check.py normalize".ljust(80, b" "))
        fh.write(struct.pack("<I", len(tris)))
        fh.write(arr.tobytes())


def drop_to_bed(tris: np.ndarray) -> tuple[np.ndarray, list[float]]:
    """平移到「底面贴 Z=0、XY 居中」,不旋转(保持设计姿态)。"""
    v = tris.reshape(-1, 3)
    lo, hi = v.min(0), v.max(0)
    shift = np.array([-(lo[0] + hi[0]) / 2.0, -(lo[1] + hi[1]) / 2.0, -lo[2]])
    return tris + shift, [round(float(x), 3) for x in shift]


def main() -> int:
    ap = argparse.ArgumentParser(description="外壳 STL 外发打印前自检")
    ap.add_argument("files", nargs="+", help="STL 文件或通配符")
    ap.add_argument("--samples", type=int, default=4000, help="每件壁厚采样点数(默认 4000)")
    ap.add_argument("--min-wall", type=float, default=PLATFORM_HARD_MIN_MM,
                    help=f"判定为薄壁的阈值(默认 {PLATFORM_HARD_MIN_MM}mm,平台硬线)")
    ap.add_argument("--json", help="把结果写到 JSON")
    ap.add_argument("--normalize-out", metavar="DIR",
                    help="把每件搬到「底面 Z=0、XY 居中」后写到 DIR(不改几何,只平移)")
    args = ap.parse_args()

    paths: list[str] = []
    for f in args.files:
        paths.extend(sorted(glob.glob(f)) or [f])

    if args.normalize_out:
        os.makedirs(args.normalize_out, exist_ok=True)

    failed = False
    report = {}
    for path in paths:
        tris = load_stl(path)
        st = mesh_stats(tris)
        ws = wall_stats(tris, args.samples)
        if ws.get("n") and ws["min_mm"] < args.min_wall:
            st["flag"] = f"min wall {ws['min_mm']}mm < {args.min_wall}mm"
            failed = True
        if not st["watertight"]:
            st["flag"] = f"{st['open_edges']} 条非二流形边"
            failed = True
        if args.normalize_out:
            moved, shift = drop_to_bed(tris)
            out = os.path.join(args.normalize_out, os.path.basename(path))
            write_stl(out, moved)
            # 回读校验:体积与三角面数必须一致,平移不许改形
            back = load_stl(out)
            bst = mesh_stats(back)
            same = (abs(bst["volume_cm3"] - st["volume_cm3"]) < 0.002
                    and bst["tris"] == st["tris"] and bst["watertight"])
            st["normalized"] = {"path": out, "shift_mm": shift, "verified": same}
            if not same:
                st["flag"] = "normalize 后体积/面数/水密不一致"
                failed = True
        report[path] = {**st, "wall": ws}
        print(f"\n{path}")
        print(f"  尺寸  {' x '.join(str(x) for x in st['bbox_mm'])} mm   三角面 {st['tris']}")
        print(f"  体积  {st['volume_cm3']} cm3   表面积 {st['surface_cm2']} cm2   "
              f"水密 {'OK' if st['watertight'] else 'FAIL(' + str(st['open_edges']) + ')'}")
        if ws.get("n"):
            print(f"  壁厚  min {ws['min_mm']}  p1 {ws['p1_mm']}  p5 {ws['p5_mm']}  "
                  f"中位 {ws['median_mm']} mm   薄壁占比 <0.8mm {ws['below_0.8_pct']}% / "
                  f"<1.2mm {ws['below_1.2_pct']}%")
            for spot in ws["thin_spots"][:5]:
                print(f"        {spot['mm']} mm @ X={spot['xyz'][0]} Y={spot['xyz'][1]} Z={spot['xyz'][2]}")
        if "normalized" in st:
            nz = st["normalized"]
            print(f"  -> {nz['path']}  平移 {nz['shift_mm']} mm  "
                  f"{'体积/水密复核 OK' if nz['verified'] else '复核 FAIL'}")
        if st.get("flag"):
            print(f"  !! {st['flag']}")

    if args.json:
        with open(args.json, "w", encoding="utf-8") as fh:
            json.dump(report, fh, ensure_ascii=False, indent=1)
        print(f"\nJSON -> {args.json}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
