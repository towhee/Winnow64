#!/usr/bin/env bash
#
# ThreadSanitizer layer for the DEVELOP interactive render.
#
# run_tsan.sh and run_soak.sh exercise the folder-load concurrency only: neither
# enters Develop, builds a mask, or triggers a proxy render. That left the whole
# interactive render path untested for races -- and it is precisely the part that
# now runs on a worker (MW::developProxyPool) while the GUI thread keeps touching
# the same caches:
#
#   DevelopStackCache   mutex-guarded, written by the worker, cleared by the GUI
#                       on image / folder / proxy / denoise-base changes
#   g_brushCache        byte-budgeted LRU, both threads
#   g_maskFoldCache     fold prefixes, both threads
#   g_spotHealMutex     LaMa / MI-GAN, now reachable from two render pools
#
# A PIXEL LAYER adds a third thread, the layer worker (MW::layerPool), which pastes,
# matches, reads, packs and bakes while the proxy worker draws. What they share:
#
#   LayerAssets         the decoded layers (byte-budgeted LRU) and the .wlayers file
#   PixelLayer::Source  a layer's halved copies, made by whoever asks first
#   the drawn layers    (PixelLayer::drawShared) with their strokes, also asked for on
#                       the GUI thread
#
# The driver is MW::runDevelopStressTest (--devtest). It simulates a brush drag on
# a multi-submask scope, taking turns with a pixel layer being moved, erased, painted,
# blurred, adjusted and sampled, while switching images, toggling the veil, re-rendering
# through the crop-style caller, and re-selecting the folder. Before that it draws a
# Lasso and a Marquee by hand, with real key and mouse events, and works Paint, Blur, Text
# and Shapes.
#
# Race detection is by LOG SCAN, not exit code: --devtest ends with std::_Exit,
# which bypasses TSan's atexit summary. Per-race WARNINGs still print live.
#
# WINNOW_DEVTEST_SERIAL=1 (THE DEFAULT) caps the global thread pool at one thread,
# so every developParallelRows / maskParallelFor / Develop::parallelFor takes its
# serial path. Do not remove it casually -- it is what makes this test readable.
# Homebrew Qt is not TSan-instrumented, so QFuture::waitForFinished()'s
# happens-before edge is INVISIBLE to the tool: a parallel-for's lambdas capture
# the caller's stack by reference, and once the caller returns and reuses that
# stack every one of those reads is reported as a race. Measured on this harness:
# 49 reports with the pool parallel, 5 with it serial -- and the 44 that vanish
# are all that artifact. It is not the worker's doing either; the same reports
# appear with the proxy render forced back onto the GUI thread, where that
# concurrency cannot exist. Serial mode leaves exactly ONE axis of concurrency,
# the GUI thread against the proxy worker, which is what this test is for.
# Set WINNOW_DEVTEST_SERIAL=0 to see the noisy full-parallel picture.
#
# Usage:   tests/tsan/run_tsan_develop.sh
# Env:     CMAKE=<cmake>            WINNOW_DEVTEST_MS=<ms>      LOG=<path>
#          WINNOW_DEVTEST_SUBMASKS=<n>   WINNOW_DEVTEST_TICK_MS=<ms>
#          WINNOW_DEVTEST_FOLDER=<dir>   COPIES=<n>   NOBUILD=1
#          WINNOW_DEVTEST_SERIAL=0       (opt OUT of serial parallel-for)
#          WINNOW_DEVTEST_LAYER=0        (leave the pixel layer out)
#          WINNOW_DEVTEST_SHOT=<folder>  (save a picture of the Lasso and the Marquee)
#          LONGEDGE=<px>                 (size of the copies; 0 = as they are)
#          PRESET=<configure preset>     BUILD=<binary dir>
#
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1   # `cmake --preset` must run from the dir with CMakePresets.json
CMAKE="${CMAKE:-/Users/roryhill/Qt/Tools/CMake/CMake.app/Contents/bin/cmake}"
# PRESET / BUILD: the configure preset and its binary dir. Overridable because
# CMakePresets.json's mac-tsan is not always usable as-is -- outside Qt Creator the
# Ninja generator finds no build program (ninja ships in Qt Creator's toolchain, not
# on PATH) and _base takes CMAKE_PREFIX_PATH from $env{QT_DIR}, which is unset, so a
# plain `--preset mac-tsan` either fails to configure or silently builds against the
# wrong Qt. A machine-local CMakeUserPresets.json preset fixes both; point this at it:
#     PRESET=mac-tsan-local tests/tsan/run_tsan_develop.sh
# BUILD is separate rather than derived from PRESET, because a local preset normally
# pins binaryDir back to build/mac-tsan so the documented paths keep working. Set it
# only if your preset really does build somewhere else.
PRESET="${PRESET:-mac-tsan}"
BUILD="${BUILD:-$ROOT/build/mac-tsan}"
APP="$BUILD/Winnow.app/Contents/MacOS/Winnow"
LOG="${LOG:-/tmp/winnow_tsan_develop.log}"
COPIES="${COPIES:-4}"
LAYER="${WINNOW_DEVTEST_LAYER:-1}"
LONGEDGE="${LONGEDGE:-400}"

if [[ "${NOBUILD:-0}" != "1" ]]; then
    echo "==> Configuring + building the ThreadSanitizer app (mac-tsan)…"
    "$CMAKE" --preset "$PRESET" || exit $?
    "$CMAKE" --build "$BUILD" --target Winnow || exit $?
fi

# --- Test folder ------------------------------------------------------------
# ALWAYS a throwaway copy, never the source folder. The driver makes thousands of
# develop edits, and Develop flushes an image's stack to its .xmp sidecar on
# navigate-away regardless of the debounce setting -- so running this directly
# against a real photo folder would write sidecars all over it, and a .wlayers file
# beside each photo.
#
# The committed fixtures are also deliberately tiny (64x48), which makes the
# render finish before the GUI thread can collide with it. Default to copies of
# the one real camera JPEG so each tick does enough work for the worker and the
# GUI thread to actually overlap; WINNOW_DEVTEST_FOLDER sources images from
# somewhere else instead (still copied).
#
# SHRUNK to 400 px, though: overlap is what finds a race, not pixels. At the camera
# JPEG's 1363 x 2048 one serial render took 9 s under TSan, and so did a few repaints
# of the mask veil on the GUI thread, so a 45 s run got 25 ticks (measured 2026-12-23).
TREE="$(mktemp -d "${TMPDIR:-/tmp}/winnow_devtest.XXXXXX")"
cleanup() { rm -rf "$TREE"; }
trap cleanup EXIT

if [[ -n "${WINNOW_DEVTEST_FOLDER:-}" ]]; then
    n=0
    while IFS= read -r f; do
        cp "$f" "$TREE/" && n=$((n + 1))
        [[ "$n" -ge "$COPIES" ]] && break
    done < <(find "$WINNOW_DEVTEST_FOLDER" -maxdepth 1 -type f \
                  \( -iname '*.jpg' -o -iname '*.jpeg' -o -iname '*.tif' -o -iname '*.png' \) \
                  | sort)
    if [[ "$n" -eq 0 ]]; then
        echo "FAIL: no images found in $WINNOW_DEVTEST_FOLDER"
        exit 1
    fi
    echo "==> Copied $n image(s) from $WINNOW_DEVTEST_FOLDER to $TREE"
else
    SRC="$ROOT/tests/fixtures/images/sample_nikon_d700.jpg"
    if [[ ! -f "$SRC" ]]; then
        echo "FAIL: fixture $SRC not found"
        exit 1
    fi
    for ((i = 1; i <= COPIES; i++)); do
        cp "$SRC" "$TREE/dev_$(printf '%02d' "$i").jpg"
    done
    echo "==> Built a $COPIES-image tree at $TREE"
fi

if [[ "$LONGEDGE" -gt 0 ]]; then
    for f in "$TREE"/*; do sips -Z "$LONGEDGE" "$f" >/dev/null || exit 1; done
fi

echo "==> Running --devtest under ThreadSanitizer (log: $LOG)…"
# report_thread_leaks=0: --devtest ends with std::_Exit, so worker threads are
# never joined -- an expected "leak", not a concurrency bug.
# 90 s, of which working the tools by hand takes about 50: with 75 the drag had too few
# ticks left (2026-12-23).
# caffeinate: a Mac that goes to sleep mid-run stops the drag, and the few ticks left
# look like a stalled app (it happened, 2026-12-23).
TSAN_OPTIONS="suppressions=$ROOT/tsan.supp halt_on_error=0 history_size=7 report_thread_leaks=0" \
WINNOW_DEVTEST_SERIAL="${WINNOW_DEVTEST_SERIAL:-1}" \
WINNOW_DEVTEST_LAYER="$LAYER" \
WINNOW_DEVTEST_MS="${WINNOW_DEVTEST_MS:-90000}" \
WINNOW_DEVTEST_SUBMASKS="${WINNOW_DEVTEST_SUBMASKS:-8}" \
WINNOW_DEVTEST_TICK_MS="${WINNOW_DEVTEST_TICK_MS:-10}" \
WINNOW_DEVTEST_LOAD_MS="${WINNOW_DEVTEST_LOAD_MS:-6000}" \
    caffeinate -di "$APP" --devtest "$TREE" > "$LOG" 2>&1
echo "    app exit=$? (ignored; race detection is by log scan)"

# A crash is not a race report and would otherwise slip through the scan below --
# the first run of this test SEGV'd in buildMaskBuffer and still "passed".
if grep -qE "ThreadSanitizer: SEGV|DEADLYSIGNAL|ThreadSanitizer: (heap-use-after-free|SIGSEGV)" "$LOG"; then
    echo "FAIL: the app crashed under ThreadSanitizer — see $LOG"
    grep -nE "ThreadSanitizer: SEGV|SUMMARY: ThreadSanitizer: SEGV" "$LOG" | head -5
    exit 1
fi

# --- Triage ------------------------------------------------------------------
# Scoped, like run_tsan_proxy.sh: a race is THIS test's failure only if its stack
# names the Develop render. The folder-load / metadata-reader family
# (DataModel, MetaRead, Reader, ImageMetadata queued-signal copies) is a known,
# separate concern -- see notes/Documentation.txt "Thread-safety" -- and the
# driver's folder churn surfaces it. Reporting those as failures here would keep
# this test permanently red for something it is not testing, so they are counted
# and printed as a warning instead.
DEV_RE='Develop|buildMaskBuffer|BrushStamp|WorkingImageCache|renderDevelopPreview|updateMaskOverlayTint|brushCache|maskFold|applySpots|ScaledPixmapItem'
DEV_RE="$DEV_RE|SelectionMask|SelectionTool|lassoRaster|PixelLayer|LayerStrokes|LayerAssets|LayerMatch|LayerTool|LayerPlanes|layersReady|placeLayer|copyToLayer|copyPixels|cutOut|JxlFrame|JxlRunner|bakeLayers|readHiddenLayers|floorOf|ClipboardImage|scopeCoverage|packStrokes|usePackedStrokes|layerPhoto|layerThumbOf|LayerDrawing|TextTool|TextBox|DrawingPanel|ShapeTool|ShapeEdit|ShapePanel"

# Where a THREAD WAS CREATED does not count, only what raced and where its memory came
# from: the first thread of the global pool is started from MW::createDevelopDock, so
# everything that ever ran on it "named Develop" (2026-12-23: DevPreviewReady::flush,
# which is the grid's, and only a lambda being handed to the pool: a false alarm when the
# thread was still busy, since the pool's lock is inside Qt, which is not instrumented. A
# ten-line program that does nothing else gives the same report). It is still printed below.
#
# The same false alarm can carry a name of ours: MW::layersReady's job (2026-12-23). So a
# report is that hand-over, and not a race, when BOTH hold: the pool's thread was in the
# runnable itself, directly under QThreadPoolThread::run, and the other side was still
# making it, inside QRunnable::create. A job that shares something it should not is caught
# in its own code, or was written to by something else, and still fails.
RACE_AWK='BEGIN{RS="=================="}
    function handover(r) {
        return r ~ /of size [0-9]+ at [^\n]* by thread [^\n]*:\n    #0 [^\n]*QGenericRunnable[^\n]*impl[^\n]*\n    #1 QThreadPoolThread::run/ &&
               r ~ /Previous write of size [^\n]*\n(    #[^\n]*\n)*    #[0-9]+ [^\n]*QRunnable(::create|6create)/
    }
    /WARNING: ThreadSanitizer/ {
        r = $0
        if (handover(r)) { if (want == 2) { ++n; if (show) print } next }
        gsub(/\n  Thread T[0-9]+ [^\n]*created by[^\n]*(\n    #[^\n]*)*/, "", r)
        if ((r ~ re) == want) { ++n; if (show) print }
    }
    END{if (!show) print n+0}'
races() { awk -v re="$DEV_RE" -v want="$1" -v show="$2" "$RACE_AWK" "$LOG"; }
DEV_RACES="$(races 1 0)"
OTHER_RACES="$(races 0 0)"
HANDOVERS="$(races 2 0)"

if [[ "$DEV_RACES" -gt 0 ]]; then
    echo "FAIL: $DEV_RACES data race(s) in the Develop render path — see $LOG"
    races 1 1 | grep "^SUMMARY" | head -10
    exit 1
fi
if [[ "$OTHER_RACES" -gt 0 ]]; then
    echo "WARN: $OTHER_RACES race(s) OUTSIDE the Develop render path (folder load /"
    echo "      metadata reader — a separate, known concern; not this test's subject):"
    races 0 1 | grep "^SUMMARY" \
        | sed 's/(Winnow.*//' | sort | uniq -c | head -10
fi

if [[ "$HANDOVERS" -gt 0 ]]; then
    echo "    $HANDOVERS job hand-over(s) to Qt's thread pool reported, a known false alarm"
fi

# A run that never reached the drag proves nothing, and would otherwise "pass".
if ! grep -q "DEVTEST: done" "$LOG"; then
    echo "FAIL: the develop stress driver did not complete — see $LOG"
    tail -20 "$LOG"
    exit 1
fi
TICKS="$(sed -n 's/.*DEVTEST: done ticks=\([0-9]*\).*/\1/p' "$LOG" | tail -1)"
if [[ -z "$TICKS" || "$TICKS" -lt 50 ]]; then
    echo "FAIL: only ${TICKS:-0} drag ticks ran — the driver is not exercising the render"
    exit 1
fi

# Nor does a run whose layer never arrived, or whose strokes were never packed.
reached() { sed -n "s/.*DEVTEST: done .*$1=\([0-9]*\).*/\1/p" "$LOG" | tail -1; }
RENDERS="$(grep -c '\[DevTime\] proxy' "$LOG")"
if [[ "$LAYER" == "1" ]]; then
    if [[ "$(reached layer)" -lt 50 || "$(reached pasted)" -lt 1 || "$(reached packs)" -lt 1 ]]; then
        echo "FAIL: the pixel layer was not exercised: $(reached layer) layer ticks," \
             "$(reached pasted) pasted, strokes packed $(reached packs) times — see $LOG"
        exit 1
    fi
    PAINTED="$(sed -n 's/^DEVTEST: painted=\([0-9]*\) layers=.*/\1/p' "$LOG" | tail -1)"
    PAINT_LAYERS="$(sed -n 's/^DEVTEST: painted=.* layers=//p' "$LOG" | tail -1)"
    if [[ "${PAINTED:-0}" -lt 10 || "${PAINT_LAYERS:-0}" -lt 1 ]]; then
        echo "FAIL: Paint was not exercised: ${PAINTED:-0} ticks, ${PAINT_LAYERS:-0} layers" \
             "made by it — see $LOG"
        exit 1
    fi
    BLURRED="$(sed -n 's/^DEVTEST: blur=.* ticks=//p' "$LOG" | tail -1)"
    if [[ "${BLURRED:-0}" -lt 10 ]]; then
        echo "FAIL: Blur was not exercised on a layer: ${BLURRED:-0} ticks — see $LOG"
        exit 1
    fi
    echo "    pixel layer: $(reached layer) ticks, on $(reached pasted) images," \
         "strokes packed $(reached packs) times; $PAINTED ticks of paint," \
         "$PAINT_LAYERS paint layers, $BLURRED ticks of blur"
fi
if ! grep -q "DEVTEST: selections=2 ok" "$LOG"; then
    echo "FAIL: the Lasso, the Marquee, Paint, Blur, Text, Shape or Bake Layers did not work by hand:" \
         "$(sed -n 's/^DEVTEST: selections=//p' "$LOG" | tail -1) — see $LOG"
    exit 1
fi
if ! grep -q "DEVTEST: copies=2" "$LOG"; then
    echo "FAIL: the pixels the Lasso and the Marquee select were not both copied — see $LOG"
    exit 1
fi
echo "    Lasso and Marquee: drawn by hand and copied to a layer and the clipboard, ok" \
     "($(sed -n 's/^DEVTEST: copies=2 worst=//p' "$LOG" | tail -1) of 255 off at worst)"
if ! grep -q "DEVTEST: paint=2" "$LOG"; then
    echo "FAIL: Paint was not worked by hand to its end — see $LOG"
    exit 1
fi
echo "    Paint: a layer made, painted, sampled, erased and undone by hand, ok" \
     "(the color shown is $(sed -n 's/^DEVTEST: paint=2 worst=//p' "$LOG" | tail -1) of 255 off)"
if ! grep -q "DEVTEST: blur=5" "$LOG"; then
    echo "FAIL: Blur was not worked by hand to its end — see $LOG"
    exit 1
fi
echo "    Blur: a mask on the photo and a stroke on a layer, made and undone by hand, ok" \
     "($(sed -n 's/^DEVTEST: blur=5 changed=\([0-9]*\) past=\([0-9]*\).*/\1 of 255 under the stroke, \2 far from it/p' "$LOG" | tail -1))"
if ! grep -q "DEVTEST: text=5" "$LOG"; then
    echo "FAIL: Text was not worked by hand to its end — see $LOG"
    exit 1
fi
echo "    Text: two typed on a layer, undone, picked up again and taken to another photo, ok" \
     "($(sed -n 's/^DEVTEST: text=5 changed=\([0-9]*\) past=\([0-9]*\).*/\1 of 255 where it is, \2 far from it/p' "$LOG" | tail -1))"
if ! grep -q "DEVTEST: shape=4" "$LOG"; then
    echo "FAIL: Shapes were not worked by hand to their end — see $LOG"
    exit 1
fi
echo "    Shapes: drawn alone and three on a layer, sized, deleted, picked up and undone, ok" \
     "($(sed -n 's/^DEVTEST: shape=4 changed=\([0-9]*\) past=\([0-9]*\) shadow=\([0-9]*\).*/\1 of 255 where they are, \2 far from them, \3 darker in the shadow/p' "$LOG" | tail -1))"
if ! grep -q "DEVTEST: regroup=6" "$LOG"; then
    echo "FAIL: Move to New Layer and Merge were not worked to their end — see $LOG"
    exit 1
fi
echo "    Move to New Layer and Merge: a shape and a text, there and back, ok" \
     "($(sed -n 's/^DEVTEST: regroup=6 worst=\([0-9]*\).*/\1 of 255 off at worst/p' "$LOG" | tail -1))"
if ! grep -q "DEVTEST: baked=8" "$LOG"; then
    echo "FAIL: Bake Layers did not run to its end — see $LOG"
    exit 1
fi
if grep -q "DEVTEST: baked=.*under=0" "$LOG"; then
    echo "FAIL: nothing was baked under the layer while it was dragged — see $LOG"
    exit 1
fi
echo "    Bake Layers: made, aged, made again and lost, ok" \
     "($(sed -n 's/^DEVTEST: baked=8 worst=\([0-9]*\).*/\1/p' "$LOG" | tail -1) of 255 off at" \
     "worst); $(sed -n 's/^DEVTEST: baked=8 .*under=//p' "$LOG" | tail -1) more during the drag"
echo "    mask brush: $(reached brush) ticks; $RENDERS proxy renders"

echo "PASS: no Develop-path data races over $TICKS drag ticks (${OTHER_RACES} unrelated)"
exit 0
