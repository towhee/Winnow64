#!/usr/bin/env python3
"""
camjpeg.py -- score Winnow's develop against the camera's own embedded JPEG.

The camera-JPEG harness of the greycard plan (notes/GreycardPlan.md, sections 2.1 and 3):
greycard scores its default develop this way (its docs/camera-match.md), and the same
measurement decides whether a greycard trial moves Winnow toward or away from the camera.
Offline tooling: it shells out to exiftool for the embedded JPEG, which is fine here and
never acceptable at runtime.

Per frame: dump the raw once (Winnow --dumpworking, with any --dump-args), render it with
tests developrender at 2048 px, register the camera's JPEG onto it (OpenCV ECC), cut 32 px
blocks (texture, clipping and the border dropped), match exposure per frame (the EV that
lands the median Oklab L on the camera's), and report Oklab dE, chroma ratio, hue shift.

Usage:
  camjpeg.py measure <list.tsv> <outdir> [--dump-args "greycard=1 gc.sc=dual"]
                     [--render-args "view=1"] [--winnow PATH] [--render PATH]
  camjpeg.py ab <list.tsv> <outdir> --a "gc.sc=off" --b "gc.sc=dual" [--temp K]
      (input-stage keys -- gc.sc, temp, tint, engine -- go to --dumpworking; every
       other gc.* trial, e.g. gc.gamut=1, goes to developrender)
      both sides with greycard=1 plus the given dump args; prints the per-group delta.
  camjpeg.py summary <outdir>/results.json
  camjpeg.py formfit <outdir>/results.json --group "ILCE-7RM5 DRO Off"
      Camera Match's form question, held out: matrix + curve, then greycard's RGB
      lattice (form B) vs the DCP HSV LookTable (form A). Section 4.1.1 of the plan.

list.tsv: one raw per line, "path<TAB>group" (group = body + style, e.g. "ILCE-1 DRO Off").
The list names personal files, so keep it out of the repository.
"""
import argparse
import json
import os
import subprocess
import sys

import numpy as np
import cv2

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WINNOW = os.path.join(REPO, 'build/mac-debug/Winnow.app/Contents/MacOS/Winnow')
RENDER = os.path.join(REPO, 'build/mac-debug/tests/developrender')
LONG = 2048
BLOCK = 32

# ---------------------------------------------------------------- color

M1 = np.array([[0.4122214708, 0.5363325363, 0.0514459929],
               [0.2119034982, 0.6806995451, 0.1073969566],
               [0.0883024619, 0.2817188376, 0.6299787005]])
M2 = np.array([[0.2104542553, 0.7936177850, -0.0040720468],
               [1.9779984951, -2.4285922050, 0.4505937099],
               [0.0259040371, 0.7827717662, -0.8086757660]])


def srgb_to_lin(v):
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def oklab(lin):
    return np.cbrt(np.maximum(lin @ M1.T, 0)) @ M2.T


def from_oklab(lab):
    return ((lab @ np.linalg.inv(M2).T) ** 3) @ np.linalg.inv(M1).T


enc = lambda v: np.where(v <= 0.0031308, 12.92 * v,
                         1.055 * np.abs(v) ** (1 / 2.4) * np.sign(v) - 0.055)
dec = lambda v: np.where(v <= 0.04045, v / 12.92,
                         ((np.abs(v) + 0.055) / 1.055) ** 2.4 * np.sign(v))

# ---------------------------------------------------------------- measure


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(' '.join(cmd) + '\n' + r.stderr[-800:])
    return r.stdout


def camera_jpeg(raw, out):
    for tag in ('-JpgFromRaw', '-PreviewImage'):
        with open(out, 'wb') as f:
            subprocess.run(['exiftool', '-b', tag, raw], stdout=f)
        if os.path.getsize(out) > 200000:
            im = cv2.imread(out, cv2.IMREAD_COLOR)
            if im is not None and max(im.shape[:2]) >= 1600:
                return im[:, :, ::-1].astype(np.float64) / 255.0
    return None


def best_orientation(jpg, ren):
    best, bestc = None, -2
    for c in (jpg, np.rot90(jpg, 1), np.rot90(jpg, -1), np.rot90(jpg, 2)):
        if abs(c.shape[1] / c.shape[0] - ren.shape[1] / ren.shape[0]) > 0.08:
            continue
        size = (256, int(256 * ren.shape[0] / ren.shape[1]))
        corr = np.corrcoef(cv2.resize(c, size).mean(2).ravel(),
                           cv2.resize(ren, size).mean(2).ravel())[0, 1]
        if corr > bestc:
            best, bestc = c, corr
    return best


def register(jpg, ren):
    """Warp the render onto the JPEG: a homography by ECC on luma at 1024 px."""
    h, w = jpg.shape[:2]
    s = 1024 / max(h, w)
    a = cv2.resize(jpg.mean(2).astype(np.float32), (int(w * s), int(h * s)))
    b = cv2.resize(ren.mean(2).astype(np.float32), (int(w * s), int(h * s)))
    warp = np.eye(3, dtype=np.float32)
    try:
        _, warp = cv2.findTransformECC(
            a, b, warp, cv2.MOTION_HOMOGRAPHY,
            (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 200, 1e-6), None, 5)
    except cv2.error:
        pass
    S = np.diag([s, s, 1]).astype(np.float32)
    full = np.linalg.inv(S) @ warp @ S
    out = cv2.warpPerspective(ren.astype(np.float32), full, (w, h),
                              flags=cv2.INTER_LINEAR + cv2.WARP_INVERSE_MAP)
    aw = cv2.warpPerspective(b, warp, (a.shape[1], a.shape[0]),
                             flags=cv2.INTER_LINEAR + cv2.WARP_INVERSE_MAP)
    return out.astype(np.float64), np.corrcoef(a.ravel(), aw.ravel())[0, 1]


def blocks(enc_c, enc_r):
    """Block means in linear light, with the texture / clip / border cuts."""
    h, w = enc_c.shape[:2]
    bh, bw = h // BLOCK, w // BLOCK
    cut = lambda x: x[:bh * BLOCK, :bw * BLOCK].reshape(bh, BLOCK, bw, BLOCK, 3)
    ec, er = cut(enc_c), cut(enc_r)
    mc, mr = srgb_to_lin(ec).mean((1, 3)), srgb_to_lin(er).mean((1, 3))
    sc, sr = ec.mean(4).std((1, 3)), er.mean(4).std((1, 3))
    maxc, maxr = ec.max((1, 3)).max(-1), er.max((1, 3)).max(-1)
    minc = ec.min((1, 3)).min(-1)
    yy, xx = np.mgrid[0:bh, 0:bw]
    inner = (yy >= bh * 0.08) & (yy < bh * 0.92) & (xx >= bw * 0.08) & (xx < bw * 0.92)
    tex = np.maximum(sc, sr)
    keep = (inner & (maxc < 0.96) & (maxr < 0.96) & (minc > 0.02)
            & (tex < np.quantile(tex[inner], 0.6)) & (tex < 0.04))
    rad = np.hypot((yy + 0.5) / bh - 0.5, (xx + 0.5) / bw - 0.5)
    return mc[keep], mr[keep], rad[keep]


def render(tool, wkg, out, ev, extra):
    run([tool, wkg, out, f'long={LONG}', f'exposure={ev:.4f}'] + extra)
    im = cv2.imread(out, cv2.IMREAD_UNCHANGED)
    return im[:, :, ::-1].astype(np.float64) / 65535.0


def measure_one(raw, outdir, group, a):
    base = os.path.splitext(os.path.basename(raw))[0]
    cam = camera_jpeg(raw, os.path.join(outdir, base + '_cam.jpg'))
    if cam is None:
        return {'raw': raw, 'skip': 'no large embedded JPEG'}
    wkg = os.path.join(outdir, base + '.wkg')
    tif = os.path.join(outdir, base + '_w.tif')
    run([a.winnow, '--dumpworking', raw, wkg] + a.dump_args.split())
    extra = a.render_args.split()
    try:
        ren0 = render(a.render, wkg, tif, 0.0, extra)
        cam = best_orientation(cam, ren0)
        if cam is None:
            return {'raw': raw, 'skip': 'orientation'}
        cam = cv2.resize(cam, (ren0.shape[1], ren0.shape[0]), interpolation=cv2.INTER_AREA)
        _, corr = register(cam, ren0)
        if corr < 0.85:
            return {'raw': raw, 'skip': f'registration corr {corr:.3f}'}
        # The clip cuts keep a different block set at each EV (a bright render clips
        # its highlight blocks), so compare camera and render on the SAME blocks at
        # each EV and find where their median-L difference crosses zero. Taking the
        # camera's target from one EV's set and the render's medians from others
        # clamped a frame that matched at 0 EV to -1 EV (GFX 50S II, 2026-11-30).
        evs, diffs = [-1.0, -0.5, 0.0, 0.5, 1.0], []
        for ev in evs:
            ren = ren0 if ev == 0 else render(a.render, wkg, tif, ev, extra)
            r, _ = register(cam, ren)
            c, w_, _ = blocks(cam, np.clip(r, 0, 1))
            diffs.append(np.median(oklab(w_)[:, 0]) - np.median(oklab(c)[:, 0]))
        if diffs[0] < 0 < diffs[-1]:
            ev_match = float(np.interp(0.0, diffs, evs))
        else:
            ev_match = evs[0] if diffs[0] >= 0 else evs[-1]
        ren = render(a.render, wkg, tif, ev_match, extra)
    finally:
        for p in (wkg, tif):
            if os.path.exists(p):
                os.remove(p)
    reg, corr = register(cam, ren)
    c, w, rad = blocks(cam, np.clip(reg, 0, 1))
    if len(c) < 150:
        return {'raw': raw, 'skip': f'only {len(c)} blocks'}
    oc, ow = oklab(c), oklab(w)
    d = ow - oc
    dE = np.sqrt((d ** 2).sum(1))
    Cc, Cw = np.hypot(oc[:, 1], oc[:, 2]), np.hypot(ow[:, 1], ow[:, 2])
    dh = (np.degrees(np.arctan2(ow[:, 2], ow[:, 1]) - np.arctan2(oc[:, 2], oc[:, 1]))
          + 180) % 360 - 180
    sat = Cc > 0.03
    if a.pairs_jpg:
        cv2.imwrite(os.path.join(outdir, base + '_pair.jpg'),
                    (np.concatenate([cam, np.clip(reg, 0, 1)], 1)[:, :, ::-1] * 255)
                    .astype(np.uint8))
    return {
        'raw': raw, 'group': group, 'blocks': int(len(c)), 'corr': round(float(corr), 4),
        'ev_match': round(ev_match, 3),
        'dE_mean': float(dE.mean()), 'dE_median': float(np.median(dE)),
        'dL_mean': float(np.abs(d[:, 0]).mean()), 'dL_signed': float(d[:, 0].mean()),
        'dab_mean': float(np.hypot(d[:, 1], d[:, 2]).mean()),
        'chroma_ratio_med': float(np.median(Cw[sat] / Cc[sat])) if sat.sum() > 20 else None,
        'hue_shift_med_deg': float(np.median(dh[sat])) if sat.sum() > 20 else None,
        'n_sat': int(sat.sum()),
        'pairs': np.concatenate([oc, ow, rad[:, None]], 1).round(5).tolist(),
    }


def read_list(path):
    rows = []
    for line in open(path):
        if line.strip():
            raw, group = line.rstrip('\n').split('\t')[:2]
            rows.append((raw, group))
    return rows


def cmd_measure(a, outdir=None, quiet=False):
    outdir = outdir or a.outdir
    os.makedirs(outdir, exist_ok=True)
    res = []
    for raw, group in read_list(a.list):
        try:
            r = measure_one(raw, outdir, group, a)
        except Exception as e:                      # noqa: BLE001 -- report and go on
            r = {'raw': raw, 'skip': str(e)[:300]}
        r['group'] = group
        res.append(r)
        if not quiet:
            print(json.dumps({k: v for k, v in r.items() if k != 'pairs'}), flush=True)
    json.dump(res, open(os.path.join(outdir, 'results.json'), 'w'))
    return res


def group_table(res):
    groups = {}
    for r in res:
        if 'skip' not in r:
            groups.setdefault(r['group'], []).append(r)
    out = {}
    for g, rs in groups.items():
        f = lambda k: float(np.median([r[k] for r in rs if r.get(k) is not None] or [np.nan]))
        out[g] = {'n': len(rs), 'dE': f('dE_mean'), 'dL': f('dL_mean'), 'dab': f('dab_mean'),
                  'C': f('chroma_ratio_med'), 'hue': f('hue_shift_med_deg'),
                  'EV': f('ev_match')}
    return out


def cmd_summary(a, res=None):
    res = res if res is not None else json.load(open(a.results))
    ok = [r for r in res if 'skip' not in r]
    print(f"{len(ok)} measured, {len(res) - len(ok)} skipped")
    for r in res:
        if 'skip' in r:
            print('  skip', os.path.basename(r['raw']), r['skip'][:60])
    print(f"\n{'group':24s} {'n':>3s} {'dE':>7s} {'dL':>7s} {'dab':>7s} {'C ratio':>8s} "
          f"{'hue':>6s} {'EV':>6s}")
    for g, t in group_table(res).items():
        print(f"{g:24s} {t['n']:3d} {t['dE']:7.4f} {t['dL']:7.4f} {t['dab']:7.4f} "
              f"{t['C']:8.3f} {t['hue']:6.1f} {t['EV']:6.2f}")
    if not ok:
        return
    P = np.concatenate([np.array(r['pairs']) for r in ok])
    oc, ow = P[:, 0:3], P[:, 3:6]
    Cc, Cw = np.hypot(oc[:, 1], oc[:, 2]), np.hypot(ow[:, 1], ow[:, 2])
    hc = (np.degrees(np.arctan2(oc[:, 2], oc[:, 1])) + 360) % 360
    hw = (np.degrees(np.arctan2(ow[:, 2], ow[:, 1])) + 360) % 360
    dh = (hw - hc + 180) % 360 - 180
    dE = np.linalg.norm(ow - oc, axis=1)
    print("\nPooled by camera hue (camera chroma > 0.04):")
    print(f"{'hue sector':12s} {'n':>6s} {'C ratio':>8s} {'dHue':>7s} {'dL':>8s} {'dE':>7s}")
    m = Cc > 0.04
    for lo, hi, n in [(0, 45, 'pink/red'), (45, 90, 'orange/skin'), (90, 135, 'yellow'),
                      (135, 180, 'green'), (180, 225, 'teal'), (225, 270, 'cyan/sky'),
                      (270, 315, 'blue'), (315, 360, 'violet')]:
        s = m & (hc >= lo) & (hc < hi)
        if s.sum() < 30:
            print(f"{n:12s} {s.sum():6d}")
            continue
        print(f"{n:12s} {s.sum():6d} {np.median(Cw[s] / Cc[s]):8.3f} {np.median(dh[s]):7.1f} "
              f"{np.median(ow[s, 0] - oc[s, 0]):+8.4f} {dE[s].mean():7.4f}")
    neutral = Cc < 0.02
    print(f"\nall blocks: dE {dE.mean():.4f}, chroma {np.hypot(*(ow[:, 1:] - oc[:, 1:]).T).mean():.4f}, "
          f"neutral chroma {np.hypot(*(ow[neutral, 1:] - oc[neutral, 1:]).T).mean():.4f}")


# Arguments --dumpworking must take (the input stage: a .wkg is written after it). Every
# other gc.* trial acts at the develop or output stage and goes to developrender.
DUMP_KEYS = {'gc.sc', 'gc.hl', 'gc.hlfill', 'gc.hl2', 'gc.hlff', 'temp', 'tint', 'engine'}


def split_trial_args(args):
    dump, render = [], []
    for tok in args.split():
        (dump if tok.split('=', 1)[0] in DUMP_KEYS else render).append(tok)
    return dump, render


def cmd_ab(a):
    base_dump, base_render = a.dump_args, a.render_args
    sides = {}
    for label, args in (('A', a.a), ('B', a.b)):
        dump, render = split_trial_args(args)
        a.dump_args = ' '.join(x for x in ['greycard=1'] + dump +
                               [base_dump, f'temp={a.temp}' if a.temp else ''] if x)
        a.render_args = ' '.join(x for x in (['greycard=1'] + render if render else []) +
                                 [base_render] if x)
        print(f"== {label}: --dumpworking {a.dump_args} | developrender {a.render_args}",
              flush=True)
        sides[label] = cmd_measure(a, os.path.join(a.outdir, label), quiet=True)
    ta, tb = group_table(sides['A']), group_table(sides['B'])
    print(f"\n{'group':24s} {'n':>3s} {'dE A':>7s} {'dE B':>7s} {'B-A':>8s} "
          f"{'dab A':>7s} {'dab B':>7s}")
    for g in ta:
        if g in tb:
            print(f"{g:24s} {ta[g]['n']:3d} {ta[g]['dE']:7.4f} {tb[g]['dE']:7.4f} "
                  f"{tb[g]['dE'] - ta[g]['dE']:+8.4f} {ta[g]['dab']:7.4f} {tb[g]['dab']:7.4f}")

# ---------------------------------------------------------------- formfit
# Camera Match's form question (plan 4.1.1): after a shared 3x3 + 16-knot curve, does the
# DCP's HSV LookTable (form A) fit the camera as well as greycard's RGB lattice (form B)?

KN = np.linspace(0, 1, 16)


def fit_matrix(x, y, ridge=0.02):
    A = x.T @ x + ridge * len(x) * np.eye(3)
    return np.linalg.solve(A, x.T @ y + ridge * len(x) * np.eye(3))


def hat(v, knots):
    n = len(knots)
    W = np.zeros((len(v), n))
    t = np.clip(v, 0, 1) * (n - 1)
    i = np.minimum(t.astype(int), n - 2)
    f = t - i
    W[np.arange(len(v)), i] = 1 - f
    W[np.arange(len(v)), i + 1] = f
    return W


def fit_curve(xe, ye, lam=1.0):
    W = np.vstack([hat(xe[:, c], KN) for c in range(3)])
    t = ye.T.ravel()
    D = np.diff(np.eye(16), 2, 0)
    return np.linalg.solve(W.T @ W + lam * len(t) / 100 * D.T @ D + 1e-3 * np.eye(16),
                           W.T @ t + 1e-3 * KN)


def apply_curve(xe, k):
    return np.stack([hat(xe[:, c], KN) @ k for c in range(3)], 1)


def tri_weights(coords, dims, cyclic0=False):
    n = len(coords)
    idx, w = np.zeros((n, 8), int), np.ones((n, 8))
    parts = []
    for ax in range(3):
        d = dims[ax]
        if ax == 0 and cyclic0:
            t = (coords[:, 0] % 1.0) * d
            i0 = np.floor(t).astype(int) % d
            f = t - np.floor(t)
            i1 = (i0 + 1) % d
        else:
            t = np.clip(coords[:, ax], 0, 1) * (d - 1)
            i0 = np.minimum(t.astype(int), d - 2)
            f = t - i0
            i1 = i0 + 1
        parts.append((i0, i1, f))
    k = 0
    for bits in [(x, y, z) for x in (0, 1) for y in (0, 1) for z in (0, 1)]:
        ii = [parts[ax][1] if b else parts[ax][0] for ax, b in enumerate(bits)]
        ww = [parts[ax][2] if b else 1 - parts[ax][2] for ax, b in enumerate(bits)]
        idx[:, k] = (ii[0] * dims[1] + ii[1]) * dims[2] + ii[2]
        w[:, k] = ww[0] * ww[1] * ww[2]
        k += 1
    return idx, w


def lap(dims, cyclic0=False):
    N = int(np.prod(dims))
    rows = []
    id_ = lambda i, j, k: (i * dims[1] + j) * dims[2] + k
    for i in range(dims[0]):
        for j in range(dims[1]):
            for k in range(dims[2]):
                for ax, (di, dj, dk) in enumerate([(1, 0, 0), (0, 1, 0), (0, 0, 1)]):
                    p, q = [i - di, j - dj, k - dk], [i + di, j + dj, k + dk]
                    if ax == 0 and cyclic0:
                        p[0] %= dims[0]
                        q[0] %= dims[0]
                    if min(p + q) < 0 or any(p[a] >= dims[a] or q[a] >= dims[a]
                                             for a in range(3)):
                        continue
                    r = np.zeros(N)
                    r[id_(*p)] += 1
                    r[id_(i, j, k)] -= 2
                    r[id_(*q)] += 1
                    rows.append(r)
    return np.array(rows)


def solve_lattice(idx, w, targets, N, L, lam, ridge, wt=None):
    A = np.zeros((len(idx), N))
    np.put_along_axis(A, idx, w, 1)
    if wt is not None:
        A, targets = A * wt[:, None], targets * wt[:, None]
    return np.linalg.solve(A.T @ A + lam * L.T @ L + ridge * np.eye(N), A.T @ targets)


DR, DH = (17, 17, 17), (36, 8, 8)


def rgb2hsv(e):
    mx, mn = e.max(1), e.min(1)
    d = mx - mn + 1e-9
    r, g, b = e.T
    h = np.where(mx == r, ((g - b) / d) % 6,
                 np.where(mx == g, (b - r) / d + 2, (r - g) / d + 4)) / 6
    return np.stack([h, np.where(mx > 0, d / (mx + 1e-9), 0), mx], 1)


def hsv2rgb(hsv):
    h, s, v = hsv.T
    h = (h % 1) * 6
    i = np.floor(h).astype(int) % 6
    f = h - np.floor(h)
    p, q, t = v * (1 - s), v * (1 - s * f), v * (1 - s * (1 - f))
    sel = [i == n for n in range(6)]
    return np.stack([np.select(sel, c) for c in ([v, q, p, p, t, v], [t, v, v, q, p, p],
                                                  [p, p, t, v, v, q])], 1)


def stage12(train):
    x, y = np.vstack([d[0] for d in train]), np.vstack([d[1] for d in train])
    M = fit_matrix(x, y)
    xe = enc(np.clip(x @ M, 0, 1))
    return M, fit_curve(xe, enc(y)), xe, enc(y)


def base(x, M, k):
    return np.clip(apply_curve(enc(np.clip(x @ M, 0, 1)), k), 0, 1)


def fit_rgb(xe, ye, L):
    idx, w = tri_weights(xe, DR)
    return solve_lattice(idx, w, ye - xe, int(np.prod(DR)), L, len(xe) * 0.02, len(xe) * 1e-4)


def apply_rgb(xe, T):
    idx, w = tri_weights(xe, DR)
    return np.clip(xe + (T[idx] * w[:, :, None]).sum(1), 0, 1)


def fit_hsv(xe, ye, L):
    hx, hy = rgb2hsv(xe), rgb2hsv(ye)
    dh = ((hy[:, 0] - hx[:, 0] + 0.5) % 1) - 0.5
    sr = np.log(np.clip(hy[:, 1], 1e-3, None) / np.clip(hx[:, 1], 1e-3, None))
    vr = np.log(np.clip(hy[:, 2], 1e-3, None) / np.clip(hx[:, 2], 1e-3, None))
    idx, w = tri_weights(hx, DH, True)
    N = int(np.prod(DH))
    wsat = np.clip(hx[:, 1] / 0.1, 0, 1)            # hue and sat say little at grey
    lam, ridge = len(xe) * 0.02, len(xe) * 1e-4
    return (solve_lattice(idx, w, dh[:, None], N, L, lam, ridge, wsat)[:, 0],
            solve_lattice(idx, w, sr[:, None], N, L, lam, ridge, wsat)[:, 0],
            solve_lattice(idx, w, vr[:, None], N, L, lam, ridge)[:, 0])


def apply_hsv(xe, T):
    th, ts, tv = T
    hx = rgb2hsv(xe)
    idx, w = tri_weights(hx, DH, True)
    g = lambda t: (t[idx] * w).sum(1)
    out = np.stack([hx[:, 0] + g(th), np.clip(hx[:, 1] * np.exp(g(ts)), 0, 1),
                    hx[:, 2] * np.exp(g(tv))], 1)
    return np.clip(hsv2rgb(out), 0, 1)


def cmd_formfit(a):
    res = json.load(open(a.results))
    frames = [np.array(r['pairs']) for r in res if r.get('group') == a.group and 'pairs' in r]
    if len(frames) < 4:
        sys.exit(f"formfit: {len(frames)} frames in group {a.group!r}; need 4+")
    data = [(np.clip(from_oklab(f[:, 3:6]), 0, 1), np.clip(from_oklab(f[:, 0:3]), 0, 1))
            for f in frames]                         # (winnow, camera), linear sRGB
    LR, LH = lap(DR), lap(DH, True)
    dE = lambda pe, y: np.linalg.norm(oklab(dec(pe)) - oklab(y), axis=1).mean()
    dC = lambda pe, y: np.hypot(*(oklab(dec(pe))[:, 1:] - oklab(y)[:, 1:]).T).mean()
    folds = min(5, len(data))
    rows = []
    for f in range(folds):
        test = data[f::folds]
        train = [d for j, d in enumerate(data) if j % folds != f]
        M, k, xe, ye = stage12(train)
        xc = apply_curve(xe, k)
        R, Hs = fit_rgb(xc, ye, LR), fit_hsv(xc, ye, LH)
        xt, yt = np.vstack([d[0] for d in test]), np.vstack([d[1] for d in test])
        b = base(xt, M, k)
        rows.append([g(p, yt) for p in (enc(xt), b, apply_rgb(b, R), apply_hsv(b, Hs))
                     for g in (dE, dC)])
    r = np.array(rows).mean(0).reshape(4, 2)
    print(f"{a.group}: {len(data)} frames, held out over {folds} folds -- dE / chroma")
    for n, v in zip(['Winnow default', 'matrix + curve', '+ RGB lattice (form B)',
                     '+ HSV LookTable (form A)'], r):
        print(f"  {n:26s} {v[0]:.4f} / {v[1]:.4f}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[1])
    sub = ap.add_subparsers(dest='cmd', required=True)
    for name in ('measure', 'ab'):
        p = sub.add_parser(name)
        p.add_argument('list')
        p.add_argument('outdir')
        p.add_argument('--dump-args', default='', help='extra Winnow --dumpworking args')
        p.add_argument('--render-args', default='', help='extra developrender args')
        p.add_argument('--winnow', default=WINNOW)
        p.add_argument('--render', default=RENDER)
        p.add_argument('--pairs-jpg', action='store_true', help='write side-by-side JPEGs')
        if name == 'ab':
            p.add_argument('--a', required=True, help='trial args for side A')
            p.add_argument('--b', required=True, help='trial args for side B')
            p.add_argument('--temp', type=float, default=0.0,
                           help='white balance for both sides (0 = as shot)')
    p = sub.add_parser('summary')
    p.add_argument('results')
    p = sub.add_parser('formfit')
    p.add_argument('results')
    p.add_argument('--group', required=True)
    a = ap.parse_args()
    if a.cmd == 'measure':
        cmd_summary(a, cmd_measure(a))
    elif a.cmd == 'ab':
        cmd_ab(a)
    elif a.cmd == 'summary':
        cmd_summary(a)
    else:
        cmd_formfit(a)


if __name__ == '__main__':
    main()
