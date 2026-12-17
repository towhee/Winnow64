# Plan: Replace Heals on the Source (Before Develop)

Status: PARKED 2026-12-16 (user). Decisions were taken (section 5) and P0 measured (section
4), then the plan was parked: the interim Inpaint cache (modelfillcache.h) cut the heal per
settle from ~1.4 s to ~0.17 s, so speed no longer justifies the change. Revisit if a mask
that still includes a removed object, or heals missing from the Detail 1:1 preview,
matter in practice. Nothing below is implemented.

## 1. Goal

Move the Replace heals (Spot, Heal, Clone, Fill, Inpaint) out of the post-develop stage
and onto the SOURCE: the demosaiced, raw-denoised, lens-corrected image, before any
Develop adjustment. Each heal is computed once and kept as a patch. Develop edits never
re-run a heal. The Inpaint retarget cache (Utilities/inference/modelfillcache.h, built
2026-12-16) is no longer needed and is removed.

Why: an Inpaint stroke made every slider tick and every settle run LaMa (4-10 s per
full-size render on a 50 MP raw). Healing before develop is also the cleaner design:

- the proxy and full-size renders show the same heal (today each size heals on its own);
- local adjustments apply evenly over a healed area, so Poisson no longer has to absorb
  the mismatch;
- the Detail 1:1 patch, cut from the full-res base, can show heals (it does not today);
- the 16-bit <-> 8-bit full-frame conversions in applySpots go away.

## 2. Where the Stage Goes

    raw decode -> PMRID -> demosaic          (base: WorkingImageCache)
      -> lensCorrectedSource                 (profile, CA, defringe; g_lensCache)
      -> HEAL STAGE  (new)                   patches laid over the source
      -> developCompositeStack: renderStack (Global, scopes) -> orientation
      -> Lens Blur -> geometry (crop/straighten/warp) -> kaleidoscope ...

It goes AFTER lens correction, not straight after denoise: distortion correction moves
pixels, and strokes are drawn on the corrected frame. It goes BEFORE crop and straighten,
as today, so heals stay attached to content. The applySpots call after orientation in
developCompositeStack is deleted.

## 3. Design

### 3.1 Coordinates
Strokes stay stored as they are (output-normalized on the oriented, pre-crop frame): NO
sidecar or preset change, no schema migration. A mapping function takes a spot's points,
brush size and "src" offset from the oriented frame to source pixels through the
inverse of `degrees` (and any mirror, to check). The lens-corrected source has the same
dimensions as the base (applyLensProfile keeps w x h), so lens correction needs no
coordinate mapping.

### 3.2 Heal domain (the main engineering risk)
The source is scene-linear float, usually still CameraNative (stage 0 has not run), with
headroom above 1.0. The engines are 8-bit display-domain: LaMa was trained on sRGB;
template matching and cv::seamlessClone take 8-bit.

- ENCODE per tile: as-shot white balance + camToWorking (from WorkingImage::cam), a tile
  exposure normalization, then a fixed display-like curve with a highlight roll-off. This
  encoding never changes with the user's develop settings, which is the whole point.
- DECODE the healed pixels back to the source space: the exact inverse, applied only
  inside the coverage + feather. Kept pixels are never round-tripped.
- BANDING RISK: an 8-bit fill decoded to float and then pushed hard by develop (+3 EV
  shadows, strong contrast) can band, which today's post-develop heal does not.
  Mitigations, in order: decode with sub-LSB dither; do the composite and grain in
  float; if the bench still shows banding, replace seamlessClone with a float Poisson
  solver (multigrid over the hole; pushPull already exists as a starting point).

### 3.3 Patch store (replaces ModelFillCache)
One patch per enabled spot: the coverage bbox + feather margin, FULL resolution, float
RGB in source space, plus its rect. Key = baseKey (decoder, denoise) + lens key + the
spot's paramsJson + the hash of the spots healed before it (heals accumulate). Adding a
spot on top re-heals only the new one; editing or deleting a spot re-heals it and those
after it. Develop edits never touch the key. Process-lifetime, byte-budgeted LRU,
mutex-guarded; heals stay serialized by g_spotHealMutex.

Heals are computed at FULL resolution only. A render of any size lays the patches over
its own source (downscaled for the proxy, cut for the Detail ROI, downscaled for an
export with maxEdge).

The pinned source-offset cache stays: when a patch must be recomputed (lens change, base
change), the clone keeps the same source.

### 3.4 The healed source
DECIDED (user, 2026-12-16): the patches go INTO the lens-corrected copy. The g_lensCache
entry is keyed on lens key + patches key and holds the healed image; no second full-size
copy. The unhealed lens output is not kept.

- Lens correction ON: lensCorrectedSource already makes a copy; the patches are laid
  into it before it is cached. A spot change re-runs the full-frame lens correction once
  (patches are cached, so no heal re-runs except the changed spots). P0 measures that
  cost at 50 MP; if it is large (over ~0.5 s), revisit.
- Lens correction OFF (JPEG, TIFF, no profile, user turned it off): lensCorrectedSource
  returns the base itself, and the base must stay clean (the mask guides, the Detail ROI
  and other consumers read it). One copy is unavoidable here: same cache, same key.
- Not in place: the cached source is a shared_ptr<const> read by the proxy and settle
  pools at once, so it is never mutated; a spot change builds a new entry.

### 3.5 Getting full-res corrected pixels for a heal
- Settle and export already hold the full lens-corrected source.
- The PROXY path corrects only the proxy. A new spot needs a full-res, lens-corrected tile
  around it: LensProfile::applyRegion handles the profile per region; CA and defringe
  must be checked for region support. Otherwise correct the full frame once (cached).

### 3.6 Masks see the heals
The model masks (Subject, Sky, Depth, Object/SAM, Model, Segmenter) and the range-mask
reference are built from a GUIDE: downscaled(work) to 1024, lens-corrected
(correctGuideForLens), developed with Global, then inferred. Their per-path caches are
already dropped when the lens geometry changes (noteLensGeometry). Heals join that path:
the patches are laid over the guide after correctGuideForLens, and the patches key joins
the mask keys, so a removed object leaves the Subject mask, a removed branch leaves the
Sky mask, and the depth map behind a removed object is the background's.

No cycle: heals run before develop and never read a mask.

Cost: a spot change now re-runs every model mask the image uses (U2Net ~0.2-0.4 s; Sky
and Depth more), under their existing popups. Rebuilds happen on a COMMITTED spot change
(click, Enter, source move, delete, History step), never per brush tick, since spots only
reach the recipe on commit. A user's own brush/gradient submasks are not affected; only
the model's coverage can shift, and only near the healed area.

### 3.7 Render-cache keys
DevelopStackCache's baseKey must include the patches key, or a cached developed prefix
survives a new spot. tst_renderstack's resumed == cold check must be extended to a stack
with spots. devPreview / thumbnail / History keys already carry the recipe (spots
included).

## 4. Phases

P0 Measure (small). Use the new "Inpaint timing" split on 0040.arw to confirm where the
   4-10 s goes. Time lensCorrectedSource full-frame and per-region (decides 3.4 and 3.5),
   and each model mask's build (decides how 3.6's rebuilds feel).
   Probes added 2026-12-16 (issue log, Info): "Inpaint timing" (with the model split),
   "Lens timing" (full-size corrections only) and "Mask timing" (per build). To collect:
   open 0040.arw in Develop, let it settle, drag a slider and let it settle twice, then
   build a Subject and a Sky mask. Paste the matching lines here with the conclusions.

   P0 RESULTS (2026-12-16 18:58, 0040.arw, 5784x8672, one Inpaint stroke):
   - First full-size render: 1414 ms in applySpots, of which LaMa 1187 ms (1 run).
   - Later settles, with the interim Inpaint cache: 157-195 ms, 1 cached, 0 refused
     (four settles across slider changes). So the cache cut the heal per settle ~8x and
     never refused. The ~160 ms left is the non-model work: most likely the full-frame
     16-bit <-> 8-bit conversions (not split yet), plus Poisson, grain and composite.
   - The earlier 4-10 s log lines for the same image were NOT reproduced (1.4 s now
     with nothing cached). Unexplained: build type, or the CoreML session, at the time?
   - Masks: Subject 601 ms (guide 13 ms, model 476 ms); Model Foliage (EoMT) 445 ms.
     Sky not measured.
   - No "Lens timing" line: lens correction is not active on this image, so the cost
     behind decision 4 is still unmeasured.

   CONCLUSION: the speed problem that motivated this plan is mostly solved by the
   interim cache. Going ahead now rests on the non-speed benefits (masks see heals,
   Detail ROI shows heals, proxy == full-size). User PARKED the plan (2026-12-16); next
   was splitting the remaining ~160 ms.

P1 Pure pieces, header-only + unit tests (tst_healstage):
   - orientation mapping of strokes and src offsets, all four orientations (+ mirror);
   - encode/decode round trip (float error bound, highlights above 1.0 preserved);
   - patch overlay: full res and proxy-downscaled versions agree; ROI cut equals a crop
     of the full overlay.

P2 Heal stage: HealStage::patchesFor(...) runs the existing engines (cloneHealOne,
   healOne, MI-GAN) on encoded tiles and decodes. Patch store. A temporary flag
   G::healOnSource (isRory-only toggle) keeps the old path for A/B.

P3 Wiring: the three lensCorrectedSource callers (proxy ~16527, settle ~17702, export
   ~20329) + the Detail ROI + DevelopStackCache keys + the mask guides and keys (3.6:
   ensureRangeRef, ensureSubjectMask, Sky, Depth, Object, Segmenter, Model). ReplaceAnnouncer moves with the heal
   ("Processing Inpaint" past 3 s, as now). Run tsan run_tsan_develop.sh.

P4 Quality gate (ground-truth bench, per the heal-work rule): synthetic strokes over clean
   backgrounds on real raws; old vs new heal at neutral, +3 EV shadows, strong contrast
   and a color grade. Measure RMSE and banding; decide on the float Poisson (3.2).
   Ask the user for an in-app look at a few real edited images.

P5 Removal + docs: delete the post-develop applySpots stage, its 16-bit write-back,
   modelfillcache.h + tst_modelfillcache, the flag. Update Documentation.md 11.18.1,
   11.18.5, 11.18.8 (becomes "Heals on the Source") and the pipeline overview.

## 5. Decisions for the User

All taken 2026-12-16:

1. YES: heals are full-res only; a new spot appears after its full-res heal (announced
   past 3 s as now).
2. YES: existing edited images may look slightly different; developed previews are
   rebuilt (P5: find or add the render-version bump that does it).
3. Masks DO see the heals (3.6). The first draft scoped this out on a wrong premise (it
   said the masks were built from the un-lens-corrected base; their guide is
   lens-corrected).
4. Patches go into the lens-corrected copy (3.4), pending P0's lens-correction timing.

## 6. Risks

- Banding from the 8-bit engines (3.2): the reason for the P4 gate.
- LaMa quality on an encoded neutral render instead of the user's look: should be no
  worse (closer to its training data), but bench it.
- Region lens correction (3.5) may not exist for CA / defringe.
- Mask rebuild cost on spot commits (3.6), for images with several model masks.
- Every render path builds its source differently; missing one leaves an unhealed
  export or thumbnail. P3 must cover all three callers and the ROI, plus anything that
  renders through developCompositeStack.
