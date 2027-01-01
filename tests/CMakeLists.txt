# =============================================================================
# Winnow test suite — Qt Test + CTest
#
# Run after significant changes / before release:
#   cmake --build build/mac-debug
#   ctest --test-dir build/mac-debug --output-on-failure
#
# Unit tests link the production sources directly (no copy of the code under
# test). Because each .cpp is one translation unit, testing any Utilities
# function pulls in utilities.cpp's link closure. That closure is small and
# bounded (global.cpp includes only global.h and <algorithm>; no spiral into
# MainWindow). Expand WINNOW_CORE_TEST_SOURCES only if the linker asks for more.
# =============================================================================

set(WINNOW_CORE_TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/Utilities/utilities.cpp
    # isDataless: every file reader asks it before opening (cloud placeholders).
    ${CMAKE_SOURCE_DIR}/Utilities/cloudroots.cpp
    # Utilities::backup carries an image's sidecars via FileOps, which keeps the develop
    # preview cache in step -- so the closure now reaches both. Qt Core only (no OpenCV,
    # no MainWindow), so the closure stays bounded as the comment above requires.
    ${CMAKE_SOURCE_DIR}/Utilities/fileops.cpp
    ${CMAKE_SOURCE_DIR}/Cache/devpreviewcache.cpp
    # FileOps also keeps the THUMBNAIL index in step on a move or a delete, so the
    # closure reaches it for the same reason it reaches the develop preview cache.
    ${CMAKE_SOURCE_DIR}/Cache/thumbcache.cpp
    # The develop preview index lives in the shared local index database.
    ${CMAKE_SOURCE_DIR}/Cache/cachedb.cpp
    # The catalog is the database's second tenant, and tst_devpreview's fixtures share a
    # file with it, so the closure carries both.
    ${CMAKE_SOURCE_DIR}/Cache/catalog.cpp
    # FileOps keeps COLLECTIONS in step on a move or a delete too (they key on the path),
    # so the closure reaches the collection store. Qt Core + Sql only.
    ${CMAKE_SOURCE_DIR}/Datamodel/collectionstore.cpp
    # ...whose file is UserDb's (userdata.db, the user's own work), shared with the
    # keyword vocabulary.
    ${CMAKE_SOURCE_DIR}/Datamodel/userdb.cpp
    # The collection store and the keyword vocabulary record their edits on the app's
    # Edit > Undo stack (UndoManager::record), so the closure carries the stack.
    ${CMAKE_SOURCE_DIR}/Undo/undomanager.cpp
    # Picks carried between sessions (MW::savePicks), the file's smallest tenant.
    ${CMAKE_SOURCE_DIR}/Datamodel/savedpicks.cpp
    # ...and the okayed Library duplicates (Datamodel/duplicateok.h), kept the same way.
    ${CMAKE_SOURCE_DIR}/Datamodel/duplicateok.cpp
    # ...and the empty folders made in the Library (Datamodel/emptyfolders.h).
    ${CMAKE_SOURCE_DIR}/Datamodel/emptyfolders.cpp
    # ...and the Keywords dock's Shelf groups (Datamodel/shelfgroups.h).
    ${CMAKE_SOURCE_DIR}/Datamodel/shelfgroups.cpp
    # ...and the kept sample colors (Datamodel/keptcolors.h).
    ${CMAKE_SOURCE_DIR}/Datamodel/keptcolors.cpp
    # ...and Develop history (the History dock's undo steps), keyed on the path the same
    # way. Qt Core + Sql only; the entries are header-only EditStack JSON.
    ${CMAKE_SOURCE_DIR}/Develop/History/historystore.cpp
    # The query grammar: FilterPredicate (header-only, included everywhere) evaluates
    # query expressions, so every closure that compiles a predicate needs it.
    ${CMAKE_SOURCE_DIR}/Utilities/queryexpr.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inputdlg.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/popup.cpp
    ${CMAKE_SOURCE_DIR}/Main/global.cpp
    ${CMAKE_SOURCE_DIR}/Log/log.cpp
    ${CMAKE_SOURCE_DIR}/Log/issue.cpp
)

# Windows: utilities.cpp/inputdlg.cpp call Win::setTitleBarColor (Utilities/win.cpp).
if(WIN32)
    list(APPEND WINNOW_CORE_TEST_SOURCES ${CMAKE_SOURCE_DIR}/Utilities/win.cpp)
endif()
# Linux: global.cpp's processFootprintMB calls Linux:: (Utilities/linux.cpp).
if(UNIX AND NOT APPLE)
    list(APPEND WINNOW_CORE_TEST_SOURCES ${CMAKE_SOURCE_DIR}/Utilities/linux.cpp)
endif()

set(WINNOW_TEST_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/Utilities
    ${CMAKE_SOURCE_DIR}/FocusStack
    ${CMAKE_SOURCE_DIR}/Dialogs
    ${CMAKE_SOURCE_DIR}/Metadata
)

# .ui files live alongside their classes; mirror the app's AUTOUIC search paths
# so any production source dragged in can resolve its generated ui_*.h.
set(CMAKE_AUTOUIC_SEARCH_PATHS
    ${CMAKE_SOURCE_DIR}/Utilities
    ${CMAKE_SOURCE_DIR}/Dialogs
)

# Link OpenCV into target, the same build the app links (see the OpenCV block in the
# top-level CMakeLists). ARGN names the macOS libs; Windows has one combined "world" lib.
function(winnow_test_link_opencv target scope)
    if(APPLE AND WINNOW_MAC_STATIC_LIBS)
        # Static deps prefix (release presets): OpenCV is archives plus their 3rdparty
        # archives, so link the whole set the app links; the linker keeps what is used.
        target_include_directories(${target} ${scope}
            ${WINNOW_OPENCV_PREFIX}/include/opencv4)
        target_link_libraries(${target} ${scope} ${WINNOW_MAC_STATIC_LIBS} ZLIB::ZLIB)
    elseif(APPLE)
        target_include_directories(${target} ${scope}
            ${WINNOW_OPENCV_PREFIX}/include/opencv4)
        target_link_directories(${target} ${scope} ${WINNOW_OPENCV_PREFIX}/lib)
        target_link_libraries(${target} ${scope} ${ARGN})
    elseif(WIN32)
        target_include_directories(${target} ${scope}
            ${LIB_DIR}/opencv/windows/build/include)
        target_link_libraries(${target} ${scope}
            ${LIB_DIR}/opencv/windows/build/x64/vc16/lib/opencv_world4110.lib)
    else()
        # Linux: the distro OpenCV found by the top-level find_package (imported
        # targets named like the macOS libs)
        target_include_directories(${target} ${scope} ${OpenCV_INCLUDE_DIRS})
        target_link_libraries(${target} ${scope} ${ARGN})
    endif()
endfunction()

# Settings every test-side target shares: includes, Qt, and on macOS the app's
# `-include arm_acle.h` (some sources assume it).
function(winnow_test_common target)
    target_include_directories(${target} PUBLIC ${WINNOW_TEST_INCLUDE_DIRS})
    target_link_libraries(${target} PUBLIC
        Qt6::Core
        Qt6::Widgets
        Qt6::Concurrent
        Qt6::Test
        Qt6::Sql
    )
    if(APPLE)
        target_compile_options(${target} PUBLIC -include arm_acle.h)
    endif()
endfunction()

# The shared closures are compiled ONCE into static libraries and linked by every test,
# instead of being recompiled into each of ~70 executables. A static library contributes
# only the objects a test actually references, so linking one a test does not need costs
# nothing.
#   winnow_test_core     -- WINNOW_CORE_TEST_SOURCES, linked by every test.
#   winnow_test_color    -- the camera-profile / white-balance / output-transform closure
#                           (Qt only, no OpenCV).
#   winnow_test_develop  -- develop.cpp, which needs OpenCV; carries color + OpenCV.
add_library(winnow_test_core STATIC ${WINNOW_CORE_TEST_SOURCES})
winnow_test_common(winnow_test_core)

add_library(winnow_test_color STATIC
    ${CMAKE_SOURCE_DIR}/Develop/whitebalance.cpp
    ${CMAKE_SOURCE_DIR}/Develop/outputtransform.cpp
    ${CMAKE_SOURCE_DIR}/Develop/gamutop.cpp
    ${CMAKE_SOURCE_DIR}/Develop/cameraprofile.cpp
    ${CMAKE_SOURCE_DIR}/Develop/cameraprofilestore.cpp
    # develop.cpp's BaselineEv asks the learned per-body baselines (Qt Core only)
    ${CMAKE_SOURCE_DIR}/Develop/bodybaseline.cpp
    # the store synthesises Winnow Standard's profile from the matrix tables
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/cameramatrix.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/cameramatrixa.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/cameramodel.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Dcp/dcp.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Dcp/dcpwriter.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/tiffwalk.cpp)
winnow_test_common(winnow_test_color)
target_link_libraries(winnow_test_color PUBLIC winnow_test_core)

add_library(winnow_test_develop STATIC
    ${CMAKE_SOURCE_DIR}/Develop/develop.cpp
    # workingimagecache.cpp lays pixel layers over the stack (Qt only)
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layerdrawing.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layerstrokes.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/pixellayer.cpp)
winnow_test_common(winnow_test_develop)
target_link_libraries(winnow_test_develop PUBLIC winnow_test_color)
winnow_test_link_opencv(winnow_test_develop PUBLIC opencv_core opencv_imgproc)

# Register a Qt Test executable that links the shared production closure.
function(winnow_add_unit_test name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE winnow_test_core)
    add_test(NAME ${name} COMMAND ${name})
    # Headless: no display server required.
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        LABELS "unit"
    )
endfunction()

winnow_add_unit_test(tst_byteops   unit/tst_byteops.cpp)
# tst_tipwrap: TipWrap's narrowed tooltip stays beside the cursor (Utilities/tipwrap.h).
winnow_add_unit_test(tst_tipwrap unit/tst_tipwrap.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/tipwrap.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/tipwrap.h)
# Qt's offscreen platform on Windows finds no fonts (it looks in Qt's lib/fonts), and
# with none its metrics are too poor for TipWrap to measure: point it at the system's.
if(WIN32)
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" WINNOW_WIN_FONTDIR)
    set_property(TEST tst_tipwrap APPEND PROPERTY ENVIRONMENT
        "QT_QPA_FONTDIR=${WINNOW_WIN_FONTDIR}")
endif()
winnow_add_unit_test(tst_pathutils unit/tst_pathutils.cpp)
# tst_versionkey tests Utilities/versionkey.h (header-only): the row key of a version
# (virtual copy), its source path, and its sort position after the master.
winnow_add_unit_test(tst_versionkey unit/tst_versionkey.cpp)
# tst_appupdate tests Utilities/appupdate.h (header-only): update-check version ordering
# ("3_beta" < "3.0") and parsing of GitHub's /releases/latest response.
winnow_add_unit_test(tst_appupdate unit/tst_appupdate.cpp)
# tst_helpdocs tests Utilities/helpcontents.h (header-only) and Docs/winnowhelp.html:
# every Docs page is in the Contents, and the links and search built from it work.
winnow_add_unit_test(tst_helpdocs unit/tst_helpdocs.cpp)
target_compile_definitions(tst_helpdocs PRIVATE
    WINNOW_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
# tst_exportembellish tests ExportPresets::effective: an Embellish template forces the
# size / depth / space and can supply the destination, naming and format.
winnow_add_unit_test(tst_exportembellish unit/tst_exportembellish.cpp
    ${CMAKE_SOURCE_DIR}/Export/exportpresets.cpp
    ${CMAKE_SOURCE_DIR}/Export/exportpresets.h)
winnow_add_unit_test(tst_rational  unit/tst_rational.cpp)
# tst_issuelog tests Log/issue.cpp: the issue log's one-line columns, the repeat-collapse
# key WinnowReport.txt uses, and the report's privacy pass (Issue::redactReport).
winnow_add_unit_test(tst_issuelog unit/tst_issuelog.cpp)
# tst_geo tests Utilities/geo.* (the Map module's pure math: no network, no widgets).
winnow_add_unit_test(tst_geo unit/tst_geo.cpp ${CMAKE_SOURCE_DIR}/Utilities/geo.cpp)
# tst_screenfit tests Utilities/screenfit.* (windows kept inside the usable screen area,
# clear of the Windows taskbar). Widgets on the offscreen platform.
winnow_add_unit_test(tst_screenfit unit/tst_screenfit.cpp ${CMAKE_SOURCE_DIR}/Utilities/screenfit.cpp)
# tst_colorgrade tests Develop/colorgrade.h (header-only: no OpenCV / develop.cpp needed).
winnow_add_unit_test(tst_colorgrade unit/tst_colorgrade.cpp)
# tst_calibrate tests Develop/calibrate.h (header-only, same as colorgrade).
winnow_add_unit_test(tst_calibrate unit/tst_calibrate.cpp)
# tst_pointcolor tests Develop/pointcolor.h + its EditParams / sidecar plumbing
# (header-only; Qt Core for the shared string encoding and the JSON round trip).
winnow_add_unit_test(tst_pointcolor unit/tst_pointcolor.cpp)
# tst_colormixer tests Develop/colormixer.h (the Color panel's Mix mode) + its EditParams
# / sidecar plumbing (header-only, Qt Core).
winnow_add_unit_test(tst_colormixer unit/tst_colormixer.cpp)
# tst_tonecurve tests Develop/tonecurve.h (header-only; needs Qt Core only, for the
# QString encoding the sidecar and presets share).
winnow_add_unit_test(tst_tonecurve unit/tst_tonecurve.cpp)
# tst_denoiseraw pins the tri-state EditParams::denoiseRaw ("is the raw denoise wanted?")
# through editparams.h + editstack.h -- both header-only, so Qt Core (JSON) is enough.
winnow_add_unit_test(tst_denoiseraw unit/tst_denoiseraw.cpp)
# tst_masktools pins that EditStack's load-time sanitize keeps every MaskTool (its bound
# once stopped short of Segmenter). editstack.h is header-only; Qt Core is enough.
winnow_add_unit_test(tst_masktools unit/tst_masktools.cpp)
# tst_crx decodes real Canon CR3 files -- BOTH bitstreams: level-0 "RAW" and wavelet
# "C-RAW" (the default on current bodies), which CrxCodec handles alike. Pinned by a CRC32
# over the sensor mosaic taken from the rawpy/libraw oracle, so it cross-checks the decoder
# instead of recording it. crxcodec.cpp is the WHOLE closure -- it has no Qt or project
# dependencies -- which is why the test drives the codec rather than CanonCR3Raw::UnpackCfa,
# whose base class in rawformat.cpp would drag in Develop, OpenCV, PMRID and every vendor
# decoder. Skips unless WINNOW_TEST_CR3_DIR points at a directory of .cr3 files (the
# samples are far too large to commit).
winnow_add_unit_test(tst_crx unit/tst_crx.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Canon/crxcodec.cpp
)
# tst_sharpen tests Develop/sharpen.h (header-only: no OpenCV / develop.cpp needed).
winnow_add_unit_test(tst_sharpen unit/tst_sharpen.cpp)
# tst_fillspot tests Develop/fillspot.h (header-only, Qt Core JSON): the spot-local heal
# coverage must match a full-frame raster at every pixel and stay local.
winnow_add_unit_test(tst_fillspot unit/tst_fillspot.cpp)
# tst_detailroi tests Develop/detailroi.h -- the Detail 1:1 preview's ROI mapping
# (header-only integer geometry, same closure as tst_sharpen).
winnow_add_unit_test(tst_detailroi unit/tst_detailroi.cpp)
# tst_localcontrast is the CHARACTERIZATION gate for the local-contrast family: it pins
# what Texture and Dehaze rendered before they were extracted onto the shared kernel, so
# it compiles develop.cpp (and therefore needs OpenCV) like tst_renderstack does. It also
# unit-tests the header-only Develop/localcontrast.h kernel.
# develop.cpp now reaches CameraProfile (stage 0 is replaced by a camera profile when one
# is selected), so every test that compiles it carries the profile + DCP closure.
# develop.cpp reaches OutputTransform::DisplayPosition: the tone regions are placed by
# handles drawn on the histogram, so their weights are evaluated on the display axis.
winnow_add_unit_test(tst_localcontrast unit/tst_localcontrast.cpp)
target_link_libraries(tst_localcontrast PRIVATE winnow_test_develop)
# tst_presetparams is the FIRST test of DevelopPresets::assignParam, which the docs call
# "the easiest thing in Develop to get wrong" and which had no coverage at all. The hazard
# it pins is specific to string fields: assignParam computes v.toFloat() up front and runs
# one if/else-if chain with no final else, so a string key without its own branch does not
# fail -- it silently stores nothing.
winnow_add_unit_test(tst_presetparams unit/tst_presetparams.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Presets/developpresets.cpp)
# tst_developschema tests the develop settings schema version and its migration chain
# (Develop/developschema.h, header-only) through BOTH read paths: the sidecar
# (EditStack::fromJson / fromBase64) and presets (DevelopPresets::migrate), with an
# injected test chain since no released step exists yet.
winnow_add_unit_test(tst_developschema unit/tst_developschema.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Presets/developpresets.cpp)

# tst_maskfalloff tests Develop/maskfalloff.h + the brush dab that rides it (both
# header-only: no OpenCV / develop.cpp needed).
winnow_add_unit_test(tst_maskfalloff unit/tst_maskfalloff.cpp)
# tst_beammask tests the Beam Gradient submask's shape (Develop/beammask.h, header-only):
# both sides alike, the whole-frame run, and the taper meeting at the named end.
winnow_add_unit_test(tst_beammask unit/tst_beammask.cpp)
# tst_lightmask tests the Lighting submask (Develop/lightmask.h, header-only): a synthetic
# sphere lit from every side, what Spread / Feather / Ambient / Invert promise, sky, the
# stored settings, and a photo turned together with its light. Shadows and Reach
# (Develop/lightshadow.h) on a ball in front of a wall. Plus NormalPredictor's
# clean-up of the model's answer. With WINNOW_TEST_NORMALS_MODEL set to a
# surface_shapes.onnx it also runs the model.
winnow_add_unit_test(tst_lightmask unit/tst_lightmask.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/normalpredictor.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/inferencesession.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/ortbackend.cpp)
winnow_test_link_opencv(tst_lightmask PRIVATE opencv_core opencv_imgproc)
if(APPLE AND ORT_INCLUDE_DIR AND ORT_LIB)
    target_include_directories(tst_lightmask PRIVATE ${ORT_INCLUDE_DIR})
    target_link_libraries(tst_lightmask PRIVATE ${ORT_LIB})
    target_compile_definitions(tst_lightmask PRIVATE WINNOW_HAVE_ORT)
endif()
# tst_lightvariants tests the ready-made Lighting masks (Develop/lightvariants.h,
# header-only): what each is made of, that it survives a sidecar, and its warmth.
winnow_add_unit_test(tst_lightvariants unit/tst_lightvariants.cpp)
# tst_stalethumb tests Image/stalethumb.h (header-only): recognising an embedded JPEG
# thumbnail left behind when the image's pixels were rotated, raw and cached.
winnow_add_unit_test(tst_stalethumb unit/tst_stalethumb.cpp)
# tst_previewturn tests Metadata/previewturn.h (header-only): Nikon Capture's Rotation
# found in its MakerNote edit data, and the turn split between raw decode and preview.
winnow_add_unit_test(tst_previewturn unit/tst_previewturn.cpp)
# tst_brushstamp tests the brush Auto mask's per-dab field (Develop/brushstamp.h,
# header-only): soft edges stop a dab, one textured surface fills without holes, the
# feather band never crosses an edge the core did not see.
winnow_add_unit_test(tst_brushstamp unit/tst_brushstamp.cpp)
# tst_maskedge tests Develop/maskedge.h, the grow/shrink morphology behind the Edge
# slider (header-only, and deliberately free of Qt apart from the test harness).
winnow_add_unit_test(tst_maskedge unit/tst_maskedge.cpp)
# tst_maskhalo tests Develop/maskhalo.h, the halo suppression behind the Halo slider.
# Header-only like tst_maskedge, but its Scharr/dilate/box passes are OpenCV, so it takes
# the same extra link/include as tst_localcontrast rather than widening the shared
# closure.
winnow_add_unit_test(tst_maskhalo unit/tst_maskhalo.cpp)
winnow_test_link_opencv(tst_maskhalo PRIVATE opencv_core opencv_imgproc)
# tst_skyrefine tests Utilities/skyrefine.h, the two-model sky matte behind Select Sky:
# the calibration / region-gate / agreement rules and the sky-through-gaps rules on
# synthetic input (a stand-in answers for the close-up model), and the canopy matte
# on a real photograph with the two models' real outputs (fixtures/sky/). Header-only,
# OpenCV core + imgproc like tst_maskhalo; no model runs.
winnow_add_unit_test(tst_skyrefine unit/tst_skyrefine.cpp)
winnow_test_link_opencv(tst_skyrefine PRIVATE opencv_core opencv_imgproc)
# tst_skyfill tests Paint missed sky, the brush inside a Sky submask: the engine
# (Develop/skyfill.h) on a drawn tree full of soft gaps scored against their true share of
# sky, what it must refuse, and the strokes, store and builder around it
# (Develop/skypaint.h). Header-only like tst_skyrefine; no model runs.
winnow_add_unit_test(tst_skyfill unit/tst_skyfill.cpp)
winnow_test_link_opencv(tst_skyfill PRIVATE opencv_core opencv_imgproc)
# tst_visualaudit tests Utilities/visualaudit.cpp, the scoring behind Audit Keywords,
# on synthetic embeddings with planted mistakes: a mislabel is caught with the right
# alternative, a mislabelled burst is ONE finding, ancestors are never reported missing,
# a randomly applied keyword is skipped as not visual, and dismissed/skipped findings stay
# hidden. OpenCV core for the gemm/solve.
winnow_add_unit_test(tst_visualaudit unit/tst_visualaudit.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/visualaudit.cpp)
winnow_test_link_opencv(tst_visualaudit PRIVATE opencv_core)
# tst_segmenter tests Utilities/segmenter.cpp, the Segmenter mask tool's post-processing:
# a synthetic decoder answers SAM 2's point prompts for a scene of known shapes, and the
# objects, their hierarchy, the gap rounds, the remainder and the saved outlines are
# checked against it. No model runs, but segmenter.cpp links OpenCV DNN for the real one.
winnow_add_unit_test(tst_segmenter unit/tst_segmenter.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/segmenter.cpp)
winnow_test_link_opencv(tst_segmenter PRIVATE opencv_core opencv_imgproc opencv_dnn)
# tst_maskrefine tests Develop/maskrefine.h, the Refine Brush: a painted region in which
# the folded mask is re-matted against the photo (Add / Remove / Fix Edge), on synthetic
# scenes built to provoke the failures each rule was added for. Header-only, OpenCV core +
# imgproc like tst_skyrefine (it builds on Utilities/skyrefine.h).
winnow_add_unit_test(tst_maskrefine unit/tst_maskrefine.cpp)
winnow_test_link_opencv(tst_maskrefine PRIVATE opencv_core opencv_imgproc)
# tst_edgematte tests Refine Edge around its matting model: the region and trimap
# (Develop/edgematte.h, maskrefine.h's refineRegion), blending the answer back in every
# orientation, the store, and the model's tiling (Utilities/inference/vitmatte.cpp) --
# with a stand-in solver, so no model file or ONNX Runtime is needed.
winnow_add_unit_test(tst_edgematte unit/tst_edgematte.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/vitmatte.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/inferencesession.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/ortbackend.cpp)
winnow_test_link_opencv(tst_edgematte PRIVATE opencv_core opencv_imgproc)
# tst_maskrefs tests Develop/maskrefs.h (header-only): when a photo is turned, everything
# its masks were made from is forgotten, and nothing of another photo's.
winnow_add_unit_test(tst_maskrefs unit/tst_maskrefs.cpp)
winnow_test_link_opencv(tst_maskrefs PRIVATE opencv_core opencv_imgproc)
# tst_subjectcrop tests Utilities/inference/subjectcrop.h, the closer look of Subject
# (detailed): the box it runs on, the guide's size and the check against the first look;
# and a mask stored as a crop still covering the frame (Develop/objectmask.h).
winnow_add_unit_test(tst_subjectcrop unit/tst_subjectcrop.cpp)
winnow_test_link_opencv(tst_subjectcrop PRIVATE opencv_core opencv_imgproc)
# tst_lenscorrect tests Develop/lenscorrect.h -- lateral CA correction (radial R/B scale
# estimated from the image) and defringe (edge color pulled to the two-sided linear mix)
# -- on synthetic scenes with known truth: a known shift recovered, clean color edges left
# alone, an axial fringe removed, clipped highlights untouched. OpenCV core + imgproc.
winnow_add_unit_test(tst_lenscorrect unit/tst_lenscorrect.cpp)
winnow_test_link_opencv(tst_lenscorrect PRIVATE opencv_core opencv_imgproc)
# tst_layerfringe tests Develop/Layers/layerfringe.cpp -- the same defringe on an image
# layer's pixels: coverage kept, a cutout's outline not taken for an edge, each halved copy
# corrected when it is asked for.
winnow_add_unit_test(tst_layerfringe unit/tst_layerfringe.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layeredge.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layerfringe.cpp)
target_link_libraries(tst_layerfringe PRIVATE winnow_test_develop)
# tst_layeredge tests Develop/Layers/layeredge.cpp -- the old background taken out of a
# cutout's edge: bright and dark backgrounds, coverage never raised, a thin part of another
# color left alone, the halved copies like the full one.
winnow_add_unit_test(tst_layeredge unit/tst_layeredge.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layeredge.cpp)
target_link_libraries(tst_layeredge PRIVATE winnow_test_develop)
# tst_demosaic tests ImageFormats/Raw/demosaic.cpp -- Bilinear, PPG and AHD on synthetic
# Bayer mosaics (exact constant color, PSNR ranking, no AHD maze, thread-count
# independence). demosaic.cpp needs only RawImage and OpenCV core's thread pool.
winnow_add_unit_test(tst_demosaic unit/tst_demosaic.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaic.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicrcd.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicamaze.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicmarkesteijn.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicdual.cpp)
winnow_test_link_opencv(tst_demosaic PRIVATE opencv_core)
# tst_hotpixel tests ImageFormats/Raw/hotpixel.cpp -- hot photosites found in the mosaic
# and replaced, real light (stars, speculars) kept, the share limit honoured.
winnow_add_unit_test(tst_hotpixel unit/tst_hotpixel.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/hotpixel.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaic.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicrcd.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicamaze.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicmarkesteijn.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/demosaicdual.cpp)
winnow_test_link_opencv(tst_hotpixel PRIVATE opencv_core)
# tst_fslocalalign tests FocusStack/fslocalalign.cpp -- the focus stacker's tile flow
# after the ECC fit: a parallax shift found and undone, flat/clipped frames left alone,
# fields accumulated, the warp exactly the affine when the field is empty.
winnow_add_unit_test(tst_fslocalalign unit/tst_fslocalalign.cpp
    ${CMAKE_SOURCE_DIR}/FocusStack/fslocalalign.cpp)
winnow_test_link_opencv(tst_fslocalalign PRIVATE opencv_core opencv_imgproc)
# tst_highlightrecon tests ImageFormats/Raw/highlightrecon.cpp -- partly clipped channels
# rebuilt from reliable color nearby, fully clipped ones neutral, no tint from branches,
# fringes or foliage, no step where a channel clips, unclipped pixels left exactly.
winnow_add_unit_test(tst_highlightrecon unit/tst_highlightrecon.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/highlightrecon.cpp)
winnow_test_link_opencv(tst_highlightrecon PRIVATE opencv_core)
# tst_highlightopposed pins the highlight rebuild adopted from greycard trial A2
# (ImageFormats/Raw/highlightopposed.cpp, the opposed inpaint on the mosaic): greycard's own tests for it, plus a hued clip whose
# hue must survive, a flat blown sky with no colored lines, and the headroom rescale.
winnow_add_unit_test(tst_highlightopposed unit/tst_highlightopposed.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/highlightopposed.cpp)
winnow_test_link_opencv(tst_highlightopposed PRIVATE opencv_core)
# tst_highlightfill pins A2's second part (ImageFormats/Raw/highlightfill.cpp, greycard's
# learned highlight fill): every stage against greycard's oracle fixtures
# (fixtures/highlightfill, SPEC.md's tolerances), the trained weights against the oracle,
# the mosaic clip codes, the camera path through the matrix, hl-2's gate, and the thread
# count. Links the weights resource and opposed (for its clip threshold).
winnow_add_unit_test(tst_highlightfill unit/tst_highlightfill.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/highlightfill.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/highlightopposed.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/HighlightFill/highlightfill.qrc)
winnow_test_link_opencv(tst_highlightfill PRIVATE opencv_core)
# tst_learneddenoise pins Better's raw denoise (ImageFormats/Raw/learneddenoise.cpp, ported
# from greycard: the noise estimate, the Vst, the tiling and its checks) without a model.
# With WINNOW_LEARNED_DENOISE_MODEL / WINNOW_LEARNED_DENOISE_XTRANS_MODEL naming the Bayer /
# X-Trans .onnx it also runs the network through Winnow's ORT layer, CPU against the
# accelerator. Links the ORT backend for real where the app found ONNX Runtime (macOS),
# else its stub, which skips those cases.
winnow_add_unit_test(tst_learneddenoise unit/tst_learneddenoise.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/learneddenoise.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/modelstore.cpp
    ${CMAKE_SOURCE_DIR}/Dialogs/modeldownloaddlg.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/inferencesession.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/ortbackend.cpp)
target_link_libraries(tst_learneddenoise PRIVATE Qt6::Network)
winnow_test_link_opencv(tst_learneddenoise PRIVATE opencv_core)
if(APPLE AND ORT_INCLUDE_DIR AND ORT_LIB)
    target_include_directories(tst_learneddenoise PRIVATE ${ORT_INCLUDE_DIR})
    target_link_libraries(tst_learneddenoise PRIVATE ${ORT_LIB})
    target_compile_definitions(tst_learneddenoise PRIVATE WINNOW_HAVE_ORT)
endif()
# tst_modelmasks pins the models ported from greycard, without their weights: EoMT's
# labeling and gates on synthetic logits (eomtscene.cpp); SAM 3's phrase table, crop
# square and components (sam3people.cpp); CLIP's tokenizer (cliptokenizer.cpp, against
# fixtures/clip/merges.txt); the Model mask table (Develop/modelmask.h);
# and Inpaint areas saved by the retired Fast/Best engines or the trial "remove" kind.
winnow_add_unit_test(tst_modelmasks unit/tst_modelmasks.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/eomtscene.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/sam3people.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/cliptokenizer.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/modelstore.cpp
    ${CMAKE_SOURCE_DIR}/Dialogs/modeldownloaddlg.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/inferencesession.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/inference/ortbackend.cpp)
target_link_libraries(tst_modelmasks PRIVATE Qt6::Network)
winnow_test_link_opencv(tst_modelmasks PRIVATE opencv_core opencv_imgproc)
if(APPLE AND ORT_INCLUDE_DIR AND ORT_LIB)
    target_include_directories(tst_modelmasks PRIVATE ${ORT_INCLUDE_DIR})
    target_link_libraries(tst_modelmasks PRIVATE ${ORT_LIB})
    target_compile_definitions(tst_modelmasks PRIVATE WINNOW_HAVE_ORT)
endif()
# tst_lensprofile tests Develop/lensdb.cpp + Develop/lensprofile.h -- lensfun lens profile
# correction (distortion, TCA, vignetting) -- against liblensfun's own answers
# (unit/lensprofile_oracle.h, from fixtures/lensfun_oracle.py): the database loads the
# same cameras and lenses, EXIF picks the same lens, and output pixels sample the same
# photo positions. Links the bundled database (Develop/LensDb/lensfun.qrc) and OpenCV core.
winnow_add_unit_test(tst_lensprofile unit/tst_lensprofile.cpp
    ${CMAKE_SOURCE_DIR}/Develop/lensdb.cpp
    ${CMAKE_SOURCE_DIR}/Develop/LensDb/lensfun.qrc)
winnow_test_link_opencv(tst_lensprofile PRIVATE opencv_core)
# tst_devpreview tests Cache/devpreviewcache.cpp, the on-disk cache of develop
# previews (already in the shared closure above).
winnow_add_unit_test(tst_devpreview unit/tst_devpreview.cpp)
# tst_devpreviewpolicy tests Main/devpreviewpolicy.h -- where the BACKGROUND devPreview
# build is allowed to run. Header-only apart from the volume classifier it composes, so
# volumeinfo.cpp is the only extra source (it is not in the shared closure: nothing else
# under test reaches it).
winnow_add_unit_test(tst_devpreviewpolicy unit/tst_devpreviewpolicy.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/volumeinfo.cpp)
# tst_fileops tests Utilities/fileops.cpp, the choke point every image file operation goes
# through (already in the shared closure above).
winnow_add_unit_test(tst_fileops unit/tst_fileops.cpp
    # versions ride in the sidecar; the test proves they travel with it
    ${CMAKE_SOURCE_DIR}/Metadata/versions.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)
# tst_whitebalance compiles Develop/whitebalance.cpp (depends only on workingimage.h).
winnow_add_unit_test(tst_whitebalance unit/tst_whitebalance.cpp)
target_link_libraries(tst_whitebalance PRIVATE winnow_test_color)
# tst_renderstack exercises the Develop scope compositor's interactive RESUME path, so it
# compiles the real render closure (workingimagecache + develop + whitebalance +
# outputtransform). That closure needs OpenCV (develop.cpp's blurs) -- the only unit test
# that does, hence the extra link/include below rather than widening the shared closure.
# The camera-profile closure (store + matrix + DCP reader + TIFF walk) rides along because
# the render path resolves a profile per render -- see attachProfile in workingimagecache.cpp.
winnow_add_unit_test(tst_renderstack unit/tst_renderstack.cpp
    ${CMAKE_SOURCE_DIR}/Develop/workingimagecache.cpp)
target_link_libraries(tst_renderstack PRIVATE winnow_test_develop)

# tst_layers tests pixel layers (Develop/Layers, "Layers in Develop"): placement and
# resampling, the brush strokes and their packing, text and shapes, the .wlayers file
# (damage, pruning), and the color:
# pasted pixels taken back to scene light must come out as they went in.
file(GLOB WINNOW_LCMS_SOURCES ${CMAKE_SOURCE_DIR}/Lcms2/*.c)
winnow_add_unit_test(tst_layers unit/tst_layers.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layerassets.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Jxl/jxlframe.cpp
    ${CMAKE_SOURCE_DIR}/Develop/inputtransform.cpp
    ${CMAKE_SOURCE_DIR}/Develop/workingimagecache.cpp
    ${WINNOW_LCMS_SOURCES})
target_link_libraries(tst_layers PRIVATE winnow_test_develop)
# Its text needs a font, as tst_tipwrap does.
if(WIN32)
    set_property(TEST tst_layers APPEND PROPERTY ENVIRONMENT
        "QT_QPA_FONTDIR=${WINNOW_WIN_FONTDIR}")
endif()
# tst_layertool drives the Move and Eraser tools (LayerTool) and their geometry
# (LayerTransform) as ImageView does, through a made-up canvas.
winnow_add_unit_test(tst_layertool unit/tst_layertool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layertool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layertool.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/shapetool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/shapetool.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/texttool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/texttool.h)
target_link_libraries(tst_layertool PRIVATE winnow_test_develop)
# tst_shapetool draws, sizes and turns shapes through LayerTool, and covers the arithmetic
# the panel shares with it (Develop/Layers/shapeedit.h).
winnow_add_unit_test(tst_shapetool unit/tst_shapetool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layertool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layertool.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/shapetool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/shapetool.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/texttool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/texttool.h)
target_link_libraries(tst_shapetool PRIVATE winnow_test_develop)
# tst_itempicker selects texts, shapes and strokes of paint on the photo with no tool in hand.
winnow_add_unit_test(tst_itempicker unit/tst_itempicker.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/itempicker.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/itempicker.h)
target_link_libraries(tst_itempicker PRIVATE winnow_test_develop)
if(WIN32)
    set_property(TEST tst_itempicker APPEND PROPERTY ENVIRONMENT
        "QT_QPA_FONTDIR=${WINNOW_WIN_FONTDIR}")
endif()
# tst_annotationstyle: what texts, shapes and paint look like, in develop presets and
# Copy / Paste Settings (Develop/Layers/annotationstyle.h), and the checklist's greyed
# rows.
winnow_add_unit_test(tst_annotationstyle unit/tst_annotationstyle.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Presets/developpresets.cpp
    ${CMAKE_SOURCE_DIR}/Dialogs/savedeveloppresetdlg.cpp
    ${CMAKE_SOURCE_DIR}/Dialogs/savedeveloppresetdlg.h
    ${CMAKE_SOURCE_DIR}/Utilities/msgbox.cpp)
target_link_libraries(tst_annotationstyle PRIVATE winnow_test_develop)
if(WIN32)
    set_property(TEST tst_annotationstyle APPEND PROPERTY ENVIRONMENT
        "QT_QPA_FONTDIR=${WINNOW_WIN_FONTDIR}")
endif()
# tst_texttool covers typing on the photo: whose key it is (Utilities/textentry.h), the box
# that takes the words, and the caret on the canvas. It reads Develop's keys from the
# source, so a new one is covered as soon as it is bound.
winnow_add_unit_test(tst_texttool unit/tst_texttool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layertool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layertool.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/textbox.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/textbox.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/shapetool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/shapetool.h
    ${CMAKE_SOURCE_DIR}/Develop/Layers/texttool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/texttool.h)
target_link_libraries(tst_texttool PRIVATE winnow_test_develop)
target_compile_definitions(tst_texttool PRIVATE WINNOW_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(WIN32)
    set_property(TEST tst_texttool APPEND PROPERTY ENVIRONMENT
        "QT_QPA_FONTDIR=${WINNOW_WIN_FONTDIR}")
endif()
# tst_selection covers the Lasso and Marquee: their coverage (Develop/selectionmask.h),
# rotation, and the canvas tool that draws them (SelectionTool), as tst_layertool does.
winnow_add_unit_test(tst_selection unit/tst_selection.cpp
    ${CMAKE_SOURCE_DIR}/Develop/selectiontool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/selectiontool.h)
target_link_libraries(tst_selection PRIVATE winnow_test_develop)

# tst_lighttool drives the Lighting submask's sun (Develop/lighttool.h) with no window: the
# drag, the panel's sliders, the keys, and a straightened photo.
winnow_add_unit_test(tst_lighttool unit/tst_lighttool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/lighttool.cpp
    ${CMAKE_SOURCE_DIR}/Develop/lighttool.h)
target_link_libraries(tst_lighttool PRIVATE winnow_test_develop)

# tst_clipboardimage: Copy Pixels' formats, encoded and read back (Utilities/clipboardimage).
winnow_add_unit_test(tst_clipboardimage unit/tst_clipboardimage.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/clipboardimage.cpp)

# tst_autotone drives the Basic panel's Auto through the real render closure (it
# measures proxies rendered by WorkingImageCache::render), so it links like tst_renderstack.
# tst_displaycolor pins the sRGB -> display conversion of the Develop loupe
# (Utilities/displaycolor.cpp): a no-op without a wide-gamut profile, desaturating with
# one, identical across every pixel layout. Profiles are synthesised with lcms itself.
file(GLOB WINNOW_LCMS_SOURCES ${CMAKE_SOURCE_DIR}/Lcms2/*.c)
winnow_add_unit_test(tst_displaycolor unit/tst_displaycolor.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/displaycolor.cpp
    ${WINNOW_LCMS_SOURCES})
winnow_test_link_opencv(tst_displaycolor PRIVATE opencv_core)

# tst_softproof guards soft proofing (Develop/softproof.h): the output stage's gamut
# warning against each matrix space, and the printer chain's lcms GAMUTCHECK marking
# exactly the colors outside the proof profile (profiles synthesised with lcms).
winnow_add_unit_test(tst_softproof unit/tst_softproof.cpp
    ${CMAKE_SOURCE_DIR}/Develop/softproof.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/displaycolor.cpp
    ${WINNOW_LCMS_SOURCES})
target_link_libraries(tst_softproof PRIVATE winnow_test_color)
winnow_test_link_opencv(tst_softproof PRIVATE opencv_core)

# tst_inputtransform pins the non-raw Develop input: a file is read through its EMBEDDED
# profile (Adobe RGB keeps its gamut), unusable profiles fall back to sRGB.
winnow_add_unit_test(tst_inputtransform unit/tst_inputtransform.cpp
    ${CMAKE_SOURCE_DIR}/Develop/inputtransform.cpp
    ${WINNOW_LCMS_SOURCES})
target_link_libraries(tst_inputtransform PRIVATE winnow_test_color)
winnow_test_link_opencv(tst_inputtransform PRIVATE opencv_core)

# tst_icc pins ICC::transform, on every decoded image's path: the cached fast kernel and
# the lcms fallback both reproduce a fresh lcms transform; sRGB displays cost nothing.
winnow_add_unit_test(tst_icc unit/tst_icc.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/icc.cpp
    ${WINNOW_LCMS_SOURCES})
winnow_test_link_opencv(tst_icc PRIVATE opencv_core)

# tst_colorspaces pins the color space lookup table (Metadata/colorspaces.h): published
# ids, profiles identified by colorants (synthetic and macOS's own), sRGB needing its
# curve, and the EXIF / HEIC nclx fallbacks.
winnow_add_unit_test(tst_colorspaces unit/tst_colorspaces.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/colorspaces.cpp
    ${WINNOW_LCMS_SOURCES})

winnow_add_unit_test(tst_autotone unit/tst_autotone.cpp
    ${CMAKE_SOURCE_DIR}/Develop/autotone.cpp
    ${CMAKE_SOURCE_DIR}/Develop/workingimagecache.cpp)
target_link_libraries(tst_autotone PRIVATE winnow_test_develop)

# tst_inputprofile guards Develop's stage 0 -- the camera-native -> working-space
# conversion that RawColor stopped doing. Its central assertion is that the transform
# folded into PointCoeffs::preMat equals applying the stages one at a time, since the
# pipeline picks between those two routes depending on whether Denoise is active.
# Same OpenCV wiring as tst_renderstack: it links develop.cpp, which uses cv::.
winnow_add_unit_test(tst_inputprofile unit/tst_inputprofile.cpp)
target_link_libraries(tst_inputprofile PRIVATE winnow_test_develop)

# tst_gaintablemap guards the DNG ProfileGainTableMap (iPhone ProRAW's local tone map):
# the tag parser in gaintablemap.h, and Develop applying it exactly once at stage 0,
# even for an identity edit, relative to the full frame for a Detail patch.
winnow_add_unit_test(tst_gaintablemap unit/tst_gaintablemap.cpp)
target_link_libraries(tst_gaintablemap PRIVATE winnow_test_develop)

# tst_outputtransform guards the 8-bit pack's transfer LUT -- an APPROXIMATION of the
# per-pixel pow it replaced (see the TRANSFER LUT note in outputtransform.cpp), so the
# accuracy bound it was accepted under has to be asserted somewhere. outputtransform.cpp
# depends only on Qt, so no OpenCV closure is needed.
winnow_add_unit_test(tst_outputtransform unit/tst_outputtransform.cpp)
target_link_libraries(tst_outputtransform PRIVATE winnow_test_color)

# tonecurvedump is a CALIBRATION TOOL, not a test -- it asserts nothing and is deliberately
# NOT registered with ctest (winnow_add_unit_test only builds the target; add_test is
# separate). It dumps Winnow's tone operators as display-level curves so they can be fitted
# against Lightroom's without a manual export per iteration. tst_toneregions is what
# actually guards this behaviour.
winnow_add_unit_test(tonecurvedump unit/tonecurvedump.cpp)
target_link_libraries(tonecurvedump PRIVATE winnow_test_develop)

# developrender is a CALIBRATION TOOL like tonecurvedump: it renders a calibration dump
# (a .wkg a Develop export writes when WINNOW_DUMP_WORKING is set) through Develop::Apply
# with any params, for fitting tone operators against Lightroom. Built, not run by ctest.
# It also runs the Basic panel's Auto tone (autotone), hence tst_autotone's two sources.
add_executable(developrender unit/developrender.cpp
    ${CMAKE_SOURCE_DIR}/Develop/autotone.cpp
    ${CMAKE_SOURCE_DIR}/Develop/workingimagecache.cpp)
target_link_libraries(developrender PRIVATE winnow_test_develop)

# tst_toneregions is the characterization gate for the Basic panel's four tone controls
# (blacks | shadows | highlights | whites). It pins the KIND of operator each one is --
# endpoint moves for whites/blacks, disjoint regions for shadows/highlights, a monotone
# composed curve, and a region that does not slide when contrast changes -- not the
# constants those are tuned to, which are measured against Lightroom separately.
# It renders through Develop::Apply + OutputTransform::ToImage, so it carries the same
# develop.cpp + OpenCV closure as tst_inputprofile.
winnow_add_unit_test(tst_toneregions unit/tst_toneregions.cpp)
target_link_libraries(tst_toneregions PRIVATE winnow_test_develop)

# tst_exiftags also compiles Metadata/exif.cpp (its only dependency is exif.h).
winnow_add_unit_test(tst_exiftags  unit/tst_exiftags.cpp ${CMAKE_SOURCE_DIR}/Metadata/exif.cpp)
# tst_tiffwalk compiles ImageFormats/Raw/tiffwalk.cpp (Qt Core only -- it reads a QFile).
# It pins TIFF type decoding in Reader::reals(), where an unnamed type falls to a silent
# integer default: that is how DNG NoiseProfile (DOUBLE) reached PMRID as ~1e9.
winnow_add_unit_test(tst_tiffwalk  unit/tst_tiffwalk.cpp)
target_link_libraries(tst_tiffwalk PRIVATE winnow_test_color)
# tst_dcp compiles the DNG camera profile reader plus the TIFF walk it is built on (Qt
# Core only). A DCP is a bag of optional tags and every way of misreading one is silent --
# a table read with the wrong dims shears the hue axis, a swapped matrix family renders a
# plausible cast -- so the parse is pinned against a synthetic profile built byte by byte.
winnow_add_unit_test(tst_dcp  unit/tst_dcp.cpp)
target_link_libraries(tst_dcp PRIVATE winnow_test_color)
# tst_cameraprofile compiles the profile -> matrix step plus the DCP reader it consumes
# and the white balance it shares an illuminant definition with. It pins the mired (not
# kelvin) interpolation, the warm-first ordering, and the exposure anchor -- a camera
# neutral must render to exactly (1,1,1), or selecting a profile moves every raw's
# brightness as well as its color.
# tst_huesatmap pins the profile's 3-D HSV table: its STORAGE ORDER (value, hue,
# saturation -- established empirically against 279 installed tables, pinned here by
# construction), that the value axis is indexed clamped but scaled UNCLAMPED so
# scene-referred highlight headroom survives, and that a real profile still leaves a
# neutral neutral once the ProPhoto round trip is wrapped around it.
# tst_cameraprofilestore pins the synthesised "Camera Base": that every curve-bearing
# profile of a camera generation really does share one colorimetric base (the claim the
# whole entry rests on), that a base carries none of the three creative pieces, and that
# two generations get two distinctly-named rows. Opportunistic -- it asserts against the
# profiles actually installed and skips when there are none.
winnow_add_unit_test(tst_cameraprofilestore  unit/tst_cameraprofilestore.cpp)
target_link_libraries(tst_cameraprofilestore PRIVATE winnow_test_color)

# tst_cameramodel pins canonicalCameraModel -- the ONE model string both the generated
# matrix table and a DCP's UniqueCameraModel are keyed on. Olympus, Fujifilm and
# Panasonic put neither the maker nor the spacing in EXIF tag 272, so those makers used
# to miss BOTH lookups in silence (an unmatched matrix falls back to identity; an
# unmatched profile shows an empty dropdown). Beyond the string cases it RESOLVES each
# sample body end to end: against the compiled-in matrix table always, and against the
# installed profiles when there are any -- which is the only form the original defect
# would have shown up in. Hence the profile-store + DCP closure.
winnow_add_unit_test(tst_cameramodel  unit/tst_cameramodel.cpp)
target_link_libraries(tst_cameramodel PRIVATE winnow_test_color)

winnow_add_unit_test(tst_huesatmap  unit/tst_huesatmap.cpp)
target_link_libraries(tst_huesatmap PRIVATE winnow_test_color)

winnow_add_unit_test(tst_cameraprofile  unit/tst_cameraprofile.cpp)
target_link_libraries(tst_cameraprofile PRIVATE winnow_test_color)

# tst_winnowstandard pins Winnow Standard as a dual-illuminant profile
# (CameraProfileStore::winnowStandard): every user gets it; the StdA table pairs only
# with the D65 row the render uses; the as-shot neutral still renders to (1,1,1); dual ==
# single at D65; a DNG keeps only its ColorMatrix pair; the profile WB solves round-trip.
winnow_add_unit_test(tst_winnowstandard  unit/tst_winnowstandard.cpp)
target_link_libraries(tst_winnowstandard PRIVATE winnow_test_color)
# tst_gamutop pins the Oklab gamut op (Develop/gamutop.h, ported from greycard): the
# original's own property tests with its bounds, run on the port; an in-gamut scene
# color renders the same bytes through it as through the plain matrix.
winnow_add_unit_test(tst_gamutop  unit/tst_gamutop.cpp)
target_link_libraries(tst_gamutop PRIVATE winnow_test_color)
# tst_cameramatch pins Camera Match (Develop/CameraMatch/cameramatch.h): synthetic
# frames rendered through a known style; the fit renders them, held out, far closer than
# Winnow Standard; ForwardMatrix rows hold D50; identity look keeps the input matrix; .dcp
# round trip; monochrome; Auto takes a Camera Match profile's curve.
winnow_add_unit_test(tst_cameramatch  unit/tst_cameramatch.cpp
    ${CMAKE_SOURCE_DIR}/Develop/CameraMatch/cameramatch.cpp)
target_link_libraries(tst_cameramatch PRIVATE winnow_test_develop)
# tst_hdrmerge: Tools > Image Merge > HDR (ImageMerge/): the measured exposure, the
# merge's weights and its all-clipped fill on synthetic brackets, a camera's real clip,
# alignment of a moved frame, and the Linear DNG writer (uncompressed and lossless JPEG XL
# tiles) read back through TiffWalk and DngJxl.
winnow_add_unit_test(tst_hdrmerge unit/tst_hdrmerge.cpp
    ${CMAKE_SOURCE_DIR}/ImageMerge/hdrmerge.cpp
    ${CMAKE_SOURCE_DIR}/ImageMerge/mergealign.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Dng/dngwriter.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Dng/dngjxl.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/tiffwalk.cpp)
winnow_test_link_opencv(tst_hdrmerge PRIVATE opencv_core opencv_imgproc opencv_video)
# tst_panorama: Tools > Merge > Panorama (ImageMerge/pano*): projections, the camera
# solve (SIFT features, RANSAC homographies, bundle adjustment, straightening) on
# pinhole views of a synthetic world of known rotation and focal, the field of view and
# the auto projection rule.
winnow_add_unit_test(tst_panorama unit/tst_panorama.cpp
    ${CMAKE_SOURCE_DIR}/ImageMerge/panocompose.cpp
    ${CMAKE_SOURCE_DIR}/ImageMerge/panogeometry.cpp)
winnow_test_link_opencv(tst_panorama PRIVATE opencv_core opencv_imgproc opencv_features2d
    opencv_flann)
# tst_layermatch: where a pasted pixel layer goes on the photo (Develop/Layers/layermatch):
# a cut piece found again to the pixel, scaled and turned ones, and other photos refused.
winnow_add_unit_test(tst_layermatch unit/tst_layermatch.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Layers/layermatch.cpp
    ${CMAKE_SOURCE_DIR}/ImageMerge/panogeometry.cpp)
winnow_test_link_opencv(tst_layermatch PRIVATE opencv_core opencv_imgproc opencv_features2d
    opencv_flann)
# tst_heicboxes compiles the HEIC container walk plus the closure it reads Exif with
# (ifd + exif + gps + metareport). It pins the two box-header defects that made every
# iPhone HEIC look unreadable: a largesize (size == 1) mdat treated as "rest of file",
# which hid the meta box behind it, and a file with no Exif item being failed outright
# instead of falling back to the container's own ispe. Fixtures are built byte by byte in
# the test -- nothing here decodes a pixel.
winnow_add_unit_test(tst_heicboxes unit/tst_heicboxes.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Heic/heic.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/colorspaces.cpp
    ${WINNOW_LCMS_SOURCES}
    ${CMAKE_SOURCE_DIR}/Metadata/ifd.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/exif.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/gps.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/metareport.cpp)
# On Windows Heic.cpp also carries the libheif decode path (Q_OS_WIN), so it links libheif
# as the app does; the DLL beside the test is the one the app's post-build step copies.
if(WIN32)
    target_link_libraries(tst_heicboxes PRIVATE
        $<IF:$<CONFIG:Debug>,
            ${LIB_DIR}/libheif/debug/libheif.lib,
            ${LIB_DIR}/libheif/release/libheif.lib>)
endif()
# tst_jxl: standalone JPEG XL (ImageFormats/Jxl). The box walk and the Exif block are
# pinned byte by byte without libjxl; the decodes, the thumbnail sources, Brotli (brob)
# boxes and Jxl::ParseMetadata read the tiny encoder-written files in fixtures/jxl
# (makefixtures.cpp there), linking the libjxl the app found (CMakeLists.txt). Without
# one the libjxl cases QSKIP and the stubs are checked to fail.
winnow_add_unit_test(tst_jxl unit/tst_jxl.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Jxl/jxl.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Jxl/jxlmetadata.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/colorspaces.cpp
    ${WINNOW_LCMS_SOURCES}
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/ifd.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/exif.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/gps.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/metareport.cpp)
# libjxl, where the app has it: tst_jxl's standalone files, tst_hdrmerge's JPEG XL DNG
# tiles (ImageFormats/Dng/dngjxl.cpp) and tst_layers' baked layers (jxlframe.cpp).
foreach(_jt tst_jxl tst_hdrmerge tst_layers)
    if(APPLE AND JXL_INCLUDE_DIR AND JXL_LIB)
        target_link_libraries(${_jt} PRIVATE ${JXL_LIB} ${_jxl_extra_libs})
        target_include_directories(${_jt} PRIVATE ${JXL_INCLUDE_DIR})
        target_compile_definitions(${_jt} PRIVATE WINNOW_HAVE_JXL)
    elseif(WIN32 AND EXISTS ${LIB_DIR}/libjxl/lib/jxl.lib)
        target_link_libraries(${_jt} PRIVATE ${LIB_DIR}/libjxl/lib/jxl.lib)
        target_include_directories(${_jt} PRIVATE ${LIB_DIR}/libjxl/include)
        target_compile_definitions(${_jt} PRIVATE WINNOW_HAVE_JXL)
    elseif(UNIX AND NOT APPLE AND TARGET PkgConfig::JXL)
        target_link_libraries(${_jt} PRIVATE PkgConfig::JXL)
        target_compile_definitions(${_jt} PRIVATE WINNOW_HAVE_JXL)
    endif()
endforeach()
# tst_ifd compiles Metadata/ifd.cpp + metareport.cpp (ifd's link closure).
winnow_add_unit_test(tst_ifd       unit/tst_ifd.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/ifd.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/metareport.cpp)
# tst_xmpkeywords compiles Metadata/xmp.cpp. It pins the keyword read that every raw
# format used to miss: dc:subject reached only the JPEG/PNG parsers, and Lightroom's
# lr:hierarchicalSubject was not in the vocabulary at all. Also covers the shared
# Metadata/xmpapply.h that replaced eight copies of the same XMP block.
winnow_add_unit_test(tst_xmpkeywords unit/tst_xmpkeywords.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)
# tst_editrotate is header-only (Develop/editrotate.h): a Develop recipe's masks, spots,
# crop and perspective quad follow the photo through Cmd+[ / Cmd+] rotation.
winnow_add_unit_test(tst_editrotate unit/tst_editrotate.cpp)
# tst_kaleidoscope tests Effects > Kaleidoscope's fold (CropTransform::applyKaleidoscope
# and the masked variant, after the crop): mirror seams, the untouched first wedge, the
# point form, zoom, opacity, 16-bit depth, and the settings' JSON / sanitize / rotation.
winnow_add_unit_test(tst_kaleidoscope unit/tst_kaleidoscope.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Transform/croptransform.cpp)
winnow_test_link_opencv(tst_kaleidoscope PRIVATE opencv_core opencv_imgproc)
# tst_cropaspect tests a crop made at a chosen ratio (Geometry::cropAspect) keeping it
# to the export: CropTransform::cropPixelRect, ExportSettings::outputSize's short side
# from the ratio (16 x 9 at 3840 is always 2160), and the JSON round trip / sanitize.
winnow_add_unit_test(tst_cropaspect unit/tst_cropaspect.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Transform/croptransform.cpp)
winnow_test_link_opencv(tst_cropaspect PRIVATE opencv_core opencv_imgproc)
# tst_artblur tests Effects > Blur's and Effects > Orton's kernels (header-only
# Develop/artblur.h): what each artistic blur keeps and smears, Orton's normal blend,
# resolution independence (proxy vs full), a padded Detail patch matching the full frame,
# and the timings for the record.
winnow_add_unit_test(tst_artblur unit/tst_artblur.cpp)
winnow_test_link_opencv(tst_artblur PRIVATE opencv_core opencv_imgproc)
# tst_filllevel tests the level match of an Inpaint fill that runs off the frame
# (header-only Utilities/inference/filllevel.h).
winnow_add_unit_test(tst_filllevel unit/tst_filllevel.cpp)
winnow_test_link_opencv(tst_filllevel PRIVATE opencv_core opencv_imgproc)
# tst_modelfillcache tests the Inpaint cache (header-only
# Utilities/inference/modelfillcache.h): an unchanged input reuses a LaMa fill untouched,
# a tone change maps it, moved content is refused, grain does not refuse, and the store
# keeps its byte budget.
winnow_add_unit_test(tst_modelfillcache unit/tst_modelfillcache.cpp)
winnow_test_link_opencv(tst_modelfillcache PRIVATE opencv_core opencv_imgproc)
# tst_lensblur tests Lens > Lens Blur (header-only Develop/lensblur.h): an in-focus
# subject stays sharp and does not bleed, a blurred foreground spreads, a flat field stays
# flat, the CoC map / refine / kernels / boost, and the timings for the record.
winnow_add_unit_test(tst_lensblur unit/tst_lensblur.cpp)
winnow_test_link_opencv(tst_lensblur PRIVATE opencv_core opencv_imgproc)
# tst_xmpembed pins the container writers behind "Permit image file modification":
# splicing the XMP packet into JPEG (APP1), PNG (iTXt) and TIFF/DNG (IFD0 tag 700)
# without disturbing anything else in the file, and the XMP shapes Lightroom reads
# (dc:title as a language alternative, dc:creator as a sequence).
winnow_add_unit_test(tst_xmpembed unit/tst_xmpembed.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmpembed.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)
# tst_tiffthumbembed pins the other writer into TIFFs: the thumbnail a .tif without one
# is given while "Permit image file modification" is on (ImageFormats/Tiff/
# tiffthumbembed.h). Every old byte kept but the chain's last link, read back the way
# Tiff::parse reads one, never a second, and a thumbnail of the wrong shape refused.
winnow_add_unit_test(tst_tiffthumbembed unit/tst_tiffthumbembed.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Tiff/tiffthumbembed.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Raw/tiffwalk.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmpembed.cpp)
# tst_searchterms is header-only (Utilities/searchterms.h, Qt Core). It pins the ONE
# grammar behind both search scopes: Folders over the datamodel and Catalog over the index are
# paired as "Folders"/"Catalog", and used to disagree -- "heron OR eagle" was a literal
# string to QString::contains.
winnow_add_unit_test(tst_searchterms unit/tst_searchterms.cpp)
# tst_metatext is header-only (Metadata/metatext.h). It pins the guard that discards a
# binary title/creator/... -- a DNG's own bytes read as its title hung the Filters sort.
winnow_add_unit_test(tst_metatext unit/tst_metatext.cpp)
# tst_createddate is header-only (Metadata/createddate.h). It pins the Metadata panel's
# Created* edit: a partial date is the start of its period ("1997-10" is 1997-10-01
# 00:00:00), and an XMP date keeps its wall-clock digits rather than converting a zone.
winnow_add_unit_test(tst_createddate unit/tst_createddate.cpp)
# tst_catalog covers the catalog tables in the shared index database (schema 4).
# Catalog.cpp is already in WINNOW_CORE_TEST_SOURCES; Main/catalogenumerate.cpp is added
# for the scope walk and the gap classifier behind Catalog Diagnostics.
# Several cases test the BOUNDARY with the devPreview tenant: the migration must not
# disturb devpreview rows, and clearing one tenant must not clear the other. It also
# builds a version 3 file by hand and migrates it, because an existing catalog must merge
# its duplicate keyword rows in place rather than be rebuilt.
winnow_add_unit_test(tst_catalog unit/tst_catalog.cpp
    ${CMAKE_SOURCE_DIR}/Main/catalogenumerate.cpp)
# tst_duplicates pins the Library duplicates rule (Cache/duplicateclassify.h, pure), the
# index queries behind it (candidates, fingerprints cleared when content changes, the
# hooks) and MOV::durationMs, the video fingerprint, on in-memory mvhd boxes.
winnow_add_unit_test(tst_duplicates unit/tst_duplicates.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Video/mov.cpp
    ${CMAKE_SOURCE_DIR}/ImageFormats/Video/mov.h)

# tst_collections pins the store behind the Collections panel -- the user's own work,
# which nothing can rebuild: a delete takes exactly its subtree, a drag cannot nest a
# collection inside itself, a move Winnow makes carries membership with the image, a
# file from a newer build is left alone -- and the two lookups the Filters Collections
# category's column is built from (store key -> ids, catalog key -> row path).
winnow_add_unit_test(tst_collections unit/tst_collections.cpp)
# tst_historystore pins Develop history across restarts (index.db table develop_history)
# and DevelopHistory::seed's rule: restore only when the saved history ends at the
# sidecar's recipe. develophistory.h is listed so AUTOMOC sees its Q_OBJECT.
winnow_add_unit_test(tst_historystore unit/tst_historystore.cpp
    ${CMAKE_SOURCE_DIR}/Develop/History/develophistory.h
)

# tst_queryexpr pins the query grammar behind the Search row, the Query Builder and the
# Queries panel: plain words keep their old meaning, text and JSON round-trip (a saved
# Query is a published format), and every operator compares the way its column stores
# the value (dates as text, blank ratings as 0, keywords with every ancestor).
winnow_add_unit_test(tst_queryexpr unit/tst_queryexpr.cpp)
# tst_burstgroups pins the burst rule (Utilities/burstgroups.h) the Bursts filter and the
# Focus Stack command's Auto Group share: a 2 s gap splits, cameras never mix, one frame
# is not a burst, and the capture-date parser is exact across month and year ends.
winnow_add_unit_test(tst_burstgroups unit/tst_burstgroups.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/burstgroups.cpp)
# tst_undo pins Undo/undomanager.h (the app-wide Edit > Undo stack): a recorded edit is
# not re-applied on push, nothing records while a command is applied, macros group.
winnow_add_unit_test(tst_undo unit/tst_undo.cpp)

# tst_querybuilder opens the Query Builder headless, in both modes, and loads nested
# queries into it -- the first build crashed on exactly that (a completer freed twice).
winnow_add_unit_test(tst_querybuilder unit/tst_querybuilder.cpp
    ${CMAKE_SOURCE_DIR}/Dialogs/querybuilder.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/waitcursor.cpp
    ${CMAKE_SOURCE_DIR}/Main/widgetcss.cpp)

# tst_keywordvocab covers the AUTHORED vocabulary's tree surgery, and above all the MERGE
# -- the one operation that walks two trees at once and destroys part of one of them.
# A library keyworded by two applications holds the same place twice ("Canada|BC|..."
# beside "Location|Canada|BC|..."), and folding one into the other is the only way out
# that keeps the tails. The cases pin that the tails survive at every depth, that a
# colliding child merges rather than duplicating, and that exactly ONE pathChanged comes
# out -- that signal retags every image carrying the path, and one per node moved would
# rewrite the same files once per keyword in the branch.
winnow_add_unit_test(tst_keywordvocab unit/tst_keywordvocab.cpp
    ${CMAKE_SOURCE_DIR}/Datamodel/keywordvocab.cpp)

# tst_modelstore pins the on-demand ONNX download store (Utilities/modelstore.h). The
# property under test is the NEGATIVE one: a model file that is not exactly the bytes this
# build was compiled against must never be handed to a predictor -- a superseded SAM 2
# decoder fails OpenCV DNN's parser outright, and silently running wrong weights would be
# worse. The catalog's hashes belong to real 130-210 MB models, so the Ready case cannot be
# fabricated here; everything around it (Missing / Stale / Corrupt / orphans / removal, and
# that ensure() never reaches the network from a test) is pinned. QStandardPaths test mode
# keeps it out of the user's real Models folder. Pulls in the download dialog because
# ensure() links against it, hence Qt6::Network.
winnow_add_unit_test(tst_modelstore unit/tst_modelstore.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/modelstore.cpp
    ${CMAKE_SOURCE_DIR}/Dialogs/modeldownloaddlg.cpp)
target_link_libraries(tst_modelstore PRIVATE Qt6::Network)

# tst_lrkeywords pins the Lightroom keyword file against TWO real exports, trimmed into
# tests/fixtures/lightroom_keywords.csv and .txt -- Lightroom writes both a five-column
# CSV and the tab-indented .txt everyone describes, and the reader accepted only the
# first, so importing the second added nothing and said so cheerfully. The fixtures are
# evidence rather than mocks; the indented cases go after the depth arithmetic, where a
# branch backing out several levels at once re-parents the rest of the file in silence.
winnow_add_unit_test(tst_lrkeywords unit/tst_lrkeywords.cpp)

# tst_keywordwrite pins the write-back CONTRACT: reading a written file must reproduce
# exactly the keyword paths that were assigned. The failure modes are silent -- a leaf no
# path claims becomes a spurious root on the next read, and a second write that is not
# byte-identical makes every unrelated edit rewrite the user's keyword block.
winnow_add_unit_test(tst_keywordwrite unit/tst_keywordwrite.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)
# tst_versions pins the storage contract of versions (virtual copies) in
# Metadata/versions.cpp: the winnow:Versions round trip, ids never reused, and a
# read-modify-write that leaves the master's recipe, rating and keywords untouched.
winnow_add_unit_test(tst_versions unit/tst_versions.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/versions.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)
# tst_stacks pins the storage contract of stacks in Metadata/stacks.cpp: the
# winnow:Stack round trip, a write that leaves the rest of the sidecar untouched, and
# leaving a stack removing the attribute.
winnow_add_unit_test(tst_stacks unit/tst_stacks.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/stacks.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)

# tst_colorsamples pins the color samples (Develop/Samples): numbering, the
# winnow:Samples round trip, readings that agree between a proxy and the full render,
# and a sidecar write that leaves the recipe alone.
winnow_add_unit_test(tst_colorsamples unit/tst_colorsamples.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Samples/colorsamples.cpp
    ${CMAKE_SOURCE_DIR}/Develop/Samples/colorsamples.h
    ${CMAKE_SOURCE_DIR}/Develop/Samples/samplestore.cpp
    ${CMAKE_SOURCE_DIR}/Metadata/xmp.cpp)

# tst_keywordpaths pins the path algebra in Metadata/keywordpaths.h -- leaf
# consumption, prefix expansion and the descendant test. It is header-only and shared by
# the datamodel and the catalog, which is the point: if the two split a path differently
# the category list and the search disagree about the same picture.
winnow_add_unit_test(tst_keywordpaths unit/tst_keywordpaths.cpp)

# tst_filters pins the NESTED Keywords category. Every other category is one level deep,
# and that assumption was written into a dozen childCount loops and into save()'s
# {parent, label} key -- all of which fail SILENTLY on a tree: a dropped filter is not a
# crash, it is the user's filter quietly coming back empty after a folder change.
# htmlwindow (and its findbar) comes in for Filters::howThisWorks alone -- one help button.
winnow_add_unit_test(tst_filters unit/tst_filters.cpp
    ${CMAKE_SOURCE_DIR}/Datamodel/filters.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/findbar.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/htmlwindow.cpp
    ${CMAKE_SOURCE_DIR}/Main/widgetcss.cpp)

# tst_rowfields pins Datamodel/rowfields.h -- the single declaration of an image's
# fields -- against the catalog's image table. The table exists so the model's
# columns, the SQL schema and categorySql cannot drift apart; a table nothing
# checks would drift exactly as the four hand-written lists it replaces did.
winnow_add_unit_test(tst_rowfields unit/tst_rowfields.cpp)

# tst_rowscratch pins Datamodel/rowscratch.h -- the row-keyed side table the ~24
# in-flight columns moved to. The case that matters is UNSET: an unwritten field
# must read back invalid, exactly as the QStandardItem it replaces did, because
# the field's zero is a legal offset and the failure would be silent.
winnow_add_unit_test(tst_rowscratch unit/tst_rowscratch.cpp ../Datamodel/rowscratch.cpp)

# tst_imagerow pins what DataModel::verifyRowStore() used to prove and no longer
# can: the store is the only copy of its columns now, so "unset is not zero" and
# "text is not number" have to be checked here instead. It also pins the row
# splicing that replaced the rebuild-from-items.
winnow_add_unit_test(tst_imagerow unit/tst_imagerow.cpp ../Datamodel/imagerow.cpp)

# Pipeline sync (Documentation 4.4.10, 4.4.11). tst_deferredrows pins how ImageCache
# keeps a row it cannot decode yet without blocking its thread, and the bounded idle
# backstop. tst_rowwatch pins the one-shot watch behind DataModel::rowsChanged,
# including a two-thread run of the protocol that must never lose a wake.
# tst_loupeshown pins what the loupe believes is on screen: A shown, B missed, back to
# A must load A.
winnow_add_unit_test(tst_deferredrows unit/tst_deferredrows.cpp)
winnow_add_unit_test(tst_rowwatch unit/tst_rowwatch.cpp)
winnow_add_unit_test(tst_loupeshown unit/tst_loupeshown.cpp)
# tst_decodeverdict pins what ImageCache does with a finished decode (stale, superseded
# by a reload or an invalidate, accepted, deferred, retried, failed) -- the order is the
# point. tst_cachedata pins the locked decoded-image hash, including a reader racing a
# writer that must never see a null hit (Documentation 4.4.13).
winnow_add_unit_test(tst_decodeverdict unit/tst_decodeverdict.cpp)
winnow_add_unit_test(tst_cachedata unit/tst_cachedata.cpp ../Cache/cachedata.cpp)
# tst_modelsync pins what workers read of the model: metadata flags published in one
# swap (a reader racing the writer must never see attempted-without-loaded), and the
# structure generation that says whether a snapshot and RowSync describe the same
# rows (Documentation 4.4.15).
winnow_add_unit_test(tst_modelsync unit/tst_modelsync.cpp)
# tst_zchunkdevice: the chunked zlib stream the library snapshot is written through --
# round trip across chunk boundaries, the end mark, truncation and corruption refused.
winnow_add_unit_test(tst_zchunkdevice unit/tst_zchunkdevice.cpp ../Utilities/zchunkdevice.cpp)

# tst_variantless pins SortFilter's sort keys to Qt's own order: the proxy compares
# stored keys with a COPY of Qt's private isVariantLessThan, and this sorts the same
# values both ways -- stock QSortFilterProxyModel, and the copy -- and requires the
# same rows in the same order.
winnow_add_unit_test(tst_variantless unit/tst_variantless.cpp)

# tst_filterpredicate pins the filter SEMANTICS that compiling the Filters tree
# was not allowed to move. The temporary shadow that proved it (both
# implementations over 1,600 randomised check-state combinations on real
# folders) went with the old implementation; this is what is left.
winnow_add_unit_test(tst_filterpredicate unit/tst_filterpredicate.cpp)

# tst_foldertree pins Utilities/foldertree.h -- the hierarchy rules the Source panel's
# LibTree and the Filters panel's Folders category are both built from, so the two
# trees cannot disagree about a parent, a top-level row or a label.
winnow_add_unit_test(tst_foldertree unit/tst_foldertree.cpp)

# tst_fsroots pins File/fsroots.h: the proxy that puts the cloud drives at the top of
# the Folders tree beside "/", over a real QFileSystemModel watched by
# QAbstractItemModelTester. tst_cloudroots pins their names and providerOf
# (Utilities/cloudroots.h, in the shared closure).
winnow_add_unit_test(tst_fsroots unit/tst_fsroots.cpp
    ${CMAKE_SOURCE_DIR}/File/fsroots.cpp
    ${CMAKE_SOURCE_DIR}/File/fsroots.h)
winnow_add_unit_test(tst_cloudroots unit/tst_cloudroots.cpp)
# tst_netservers pins the parsers of Utilities/netservers.h: how a mount, a gvfs folder,
# avahi and DNS-SD name a network computer. The file alone -- no browsing, no mounting.
winnow_add_unit_test(tst_netservers unit/tst_netservers.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/netserversparse.cpp)
target_link_libraries(tst_netservers PRIVATE Qt6::Network)
# tst_netdrives pins Utilities/netdrives.h: the network drives added to Folders, which
# mounted share is which, what is hidden, and the slow / fast verdict. No network.
winnow_add_unit_test(tst_netdrives unit/tst_netdrives.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/netdrives.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/netdrives.h
    ${CMAKE_SOURCE_DIR}/Utilities/netserversparse.cpp)
target_link_libraries(tst_netdrives PRIVATE Qt6::Network)
# tst_dirlisting pins Utilities/dirlisting.h, the one-call folder listing a network
# folder loads from: the same files as QDir::Files, the same facts as QFileInfo.
winnow_add_unit_test(tst_dirlisting unit/tst_dirlisting.cpp
    ${CMAKE_SOURCE_DIR}/Utilities/dirlisting.cpp)

# tst_rowselection pins Datamodel/rowselection.h (header-only): RowSelection::Rows and
# Count agree with Qt's selectedRows() on whole-row selections -- overlapping, adjacent,
# out-of-order and holed ranges -- and stay linear on a fragmented 150,000-row selection.
winnow_add_unit_test(tst_rowselection unit/tst_rowselection.cpp)

# tst_thumbsizesteps pins Views/thumbsizesteps.h (header-only): the discrete thumbnail
# sizes [ ] and the status bar slider share. Every wrapping step fills the row with a
# cell between ICON_MIN and maxIconSize, and the filmstrip ladder round-trips.
winnow_add_unit_test(tst_thumbsizesteps unit/tst_thumbsizesteps.cpp)

# tst_thumbcache covers the thumbnail index -- the layer that makes scrolling an
# unvisited region of a 250k catalog a database read rather than a file open per
# row. The cases are the ones where a cache can be WRONG rather than empty: a
# source edited outside Winnow, a sweep that deletes instead of demoting, and
# eviction that ignores the demoted flag.
winnow_add_unit_test(tst_thumbcache unit/tst_thumbcache.cpp)

# -----------------------------------------------------------------------------
# Smoke test — launch the real app against the fixture folder via the --selftest
# flag (main.cpp). Exits 0 only if the folder loaded images without crashing.
# CTest does NOT build the app first, so build it before running:
#   cmake --build build/<preset> --target Winnow
#   ctest --test-dir build/<preset> --output-on-failure
# -----------------------------------------------------------------------------
if(TARGET Winnow)
    # -------------------------------------------------------------------------
    # model_contract — the same fixture load with QAbstractItemModelTester
    # attached to the datamodel and the proxy. DataModel is a hand-written
    # QAbstractTableModel, so index/parent consistency and the begin/end pairing
    # around every insert and remove are its own responsibility now. Fatal mode:
    # a violation aborts and the test fails.
    # -------------------------------------------------------------------------
    # -------------------------------------------------------------------------
    # shortcut_coverage — every action carrying a key sequence must be reachable
    # from the menu bar, and no two actions may claim the same key (Qt fires
    # NEITHER of an ambiguous pair). Nothing enforced this, and six shortcuts had
    # drifted out of the menus entirely while still working: an action created
    # with a bare addAction(this) and never added to a menu is invisible and
    # perfectly functional. Runs against the built menus, so it needs no images.
    # -------------------------------------------------------------------------
    add_test(
        NAME shortcut_coverage
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(shortcut_coverage PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_SHORTCUTS=1"
        FAIL_REGULAR_EXPRESSION "SHORTCUT COVERAGE FAIL"
        LABELS "smoke"
        TIMEOUT 120
    )

    add_test(
        NAME model_contract
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(model_contract PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_MODELTEST=1"
        LABELS "smoke"
        TIMEOUT 120
    )

    # -------------------------------------------------------------------------
    # model_mutation — on-the-fly insert / replace / delete / refresh against a
    # TEMPORARY copy of the fixture folder (MW::selfTestModelMutation). Each step
    # checks DataModel::verifyIntegrity, presence, sort order, metadata loaded and
    # the proxy mirroring source order. Runs with the model-contract tester too,
    # so a nested or unbalanced begin/end insert/remove aborts the run.
    # -------------------------------------------------------------------------
    add_test(
        NAME model_mutation
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(model_mutation PROPERTIES
        # 200 s: the mutation steps start at half of this and must finish before the
        # generic self-test's own timer fires at the whole of it (MW::runSelfTest).
        # The steps take ~65 s on the Windows VM (timed 2026-10-29), so 120 s (60 s
        # for the steps) failed there intermittently. The run exits as soon as the
        # steps finish rather than idling to 200 s, which on the emulated x86_64
        # Linux VM had overrun TIMEOUT (3_beta7).
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_MUTATION=1;WINNOW_SELFTEST_MODELTEST=1;WINNOW_SELFTEST_MS=200000"
        PASS_REGULAR_EXPRESSION "SELFTEST: MUTATION PASS"
        FAIL_REGULAR_EXPRESSION "MUTATION FAIL|MODELINTEGRITY|ROWLOSS"
        LABELS "smoke"
        TIMEOUT 240
    )

    # -------------------------------------------------------------------------
    # park_restore -- Library -> Folders -> Library (MW::selfTestParkLibrary). The
    # second Library must be the PARKED model handed back (DataModel::parkScope /
    # restoreScope): same rows, same current image, verifyIntegrity clean, and a
    # restore counted rather than a reload, which would pass everything else.
    # -------------------------------------------------------------------------
    # RESOURCE_LOCK winnow_test_catalog: park_restore, rotate_stamp, library_snapshot,
    # catalog_capture, catalog_load and catalog_scan share the test-mode catalog and
    # Library snapshot file, so under ctest -j one test's Library could open another's
    # rows. The lock runs them one at a time; everything else still runs alongside.
    add_test(
        NAME park_restore
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(park_restore PROPERTIES
        RESOURCE_LOCK winnow_test_catalog
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_PARK=1;WINNOW_SELFTEST_MODELTEST=1;WINNOW_SELFTEST_MS=120000"
        PASS_REGULAR_EXPRESSION "SELFTEST: PARK PASS"
        FAIL_REGULAR_EXPRESSION "PARK FAIL|MODELINTEGRITY|ROWLOSS"
        LABELS "smoke"
        TIMEOUT 180
    )

    # -------------------------------------------------------------------------
    # rotate_stamp -- a rotation in the Library is not an outside edit
    # (MW::selfTestRotateStamp, finding C18). On a copy of the fixture: rotate with
    # the sidecar written, then with the image file written; after each the catalog's
    # stamps must equal the file's, and past the own-write grace a whole-set
    # ScrollVerify must report nothing stale.
    # -------------------------------------------------------------------------
    add_test(
        NAME rotate_stamp
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(rotate_stamp PROPERTIES
        RESOURCE_LOCK winnow_test_catalog
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_ROTATE=1;WINNOW_SELFTEST_MS=120000"
        PASS_REGULAR_EXPRESSION "SELFTEST: ROTATE PASS"
        FAIL_REGULAR_EXPRESSION "ROTATE FAIL|MODELINTEGRITY|ROWLOSS"
        LABELS "smoke"
        TIMEOUT 180
    )

    # -------------------------------------------------------------------------
    # library_snapshot -- the Library restored from its snapshot FILE
    # (MW::selfTestLibrarySnapshot), as the first Library of a session is: written as
    # quit writes it, the parked copy dropped, one index row rewritten in between. The
    # restore must be counted, report exactly that one row changed, and give back the
    # same rows and current image.
    # -------------------------------------------------------------------------
    add_test(
        NAME library_snapshot
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(library_snapshot PROPERTIES
        RESOURCE_LOCK winnow_test_catalog
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_SNAPSHOT=1;WINNOW_SELFTEST_MODELTEST=1;WINNOW_SELFTEST_MS=120000"
        PASS_REGULAR_EXPRESSION "SELFTEST: SNAPSHOT PASS"
        FAIL_REGULAR_EXPRESSION "SNAPSHOT FAIL|MODELINTEGRITY|ROWLOSS"
        LABELS "smoke"
        TIMEOUT 180
    )

    # -------------------------------------------------------------------------
    # catalog_capture — a folder load must actually reach the catalog. This had
    # no coverage and was silently broken: folderChangeCompleted read
    # catalogRows() inline, that skips rows not yet MetaLoaded, and the status
    # writes arrive as queued events -- so the list was often empty and the
    # folder was never indexed, on timing alone.
    # -------------------------------------------------------------------------
    add_test(
        NAME catalog_capture
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(catalog_capture PROPERTIES
        RESOURCE_LOCK winnow_test_catalog
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_CATALOG=1"
        LABELS "smoke"
        TIMEOUT 180
    )

    # -------------------------------------------------------------------------
    # catalog_load — the OTHER load path. --selftest loads a FOLDER;
    # MW::loadCatalogResults (images from any number of folders as one browsable
    # set) was reachable only by a person typing in the Filter dock, so it had no
    # coverage at all. This loads the fixture folder, lets it reach the catalog,
    # then runs a catalog search and loads the result -- failing if the search
    # matches nothing or the model ends up empty.
    # -------------------------------------------------------------------------
    add_test(
        NAME catalog_load
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(catalog_load PROPERTIES
        RESOURCE_LOCK winnow_test_catalog
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_CATALOG_QUERY=;WINNOW_SELFTEST_MS=40000"
        LABELS "smoke"
        TIMEOUT 240
    )

    # -------------------------------------------------------------------------
    # catalog_scan — the background scanner, the "index my library" path. It had
    # NO coverage (CatalogScanner appeared in tests/ only inside a comment) and
    # MW::startCatalogScan has a single call site behind a preferences
    # sub-dialog button, so nothing headless ever reached it. It crashed on its
    # first line for every user: catalogView was declared without an
    # initialiser, createCatalogDock returns early under G::useFilterPanel, and an
    # uninitialised pointer passes `if (p)`. The scan was never queued, so only
    # folders the user had browsed ever reached the catalog.
    #
    # Asserts scanned > 0, not indexed > 0: the scanner skips work already done,
    # and the folder load above has just catalogued this same fixture, so a
    # correct scan legitimately indexes nothing.
    # -------------------------------------------------------------------------
    add_test(
        NAME catalog_scan
        COMMAND $<TARGET_FILE:Winnow> --selftest
                ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    # Built as a list so the root path does not force a very long line; ENVIRONMENT
    # takes a ;-separated list, which is exactly what "${catalogScanEnv}" expands to.
    set(catalogScanEnv
        "QT_QPA_PLATFORM=offscreen"
        "WINNOW_SELFTEST_CATALOG_SCAN=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images"
        "WINNOW_SELFTEST_MS=30000")
    set_tests_properties(catalog_scan PROPERTIES
        RESOURCE_LOCK winnow_test_catalog
        ENVIRONMENT "${catalogScanEnv}"
        LABELS "smoke"
        TIMEOUT 180
    )

    # -------------------------------------------------------------------------
    # selftest_nav — click through the loaded rows and check that each click reaches
    # the ImageCache and the loupe (MW::selfTestNavigate). Every other self-test stops
    # once the folder has loaded; this is the browse itself.
    # -------------------------------------------------------------------------
    add_test(
        NAME selftest_nav
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(selftest_nav PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WINNOW_SELFTEST_NAV=1;WINNOW_SELFTEST_CLICK_MS=2500;WINNOW_SELFTEST_MS=40000"
        PASS_REGULAR_EXPRESSION "SELFTEST: NAV PASS"
        FAIL_REGULAR_EXPRESSION "NAV FAIL|MODELINTEGRITY"
        LABELS "smoke"
        TIMEOUT 120
    )

    add_test(
        NAME smoke_launch
        COMMAND $<TARGET_FILE:Winnow> --selftest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
    )
    set_tests_properties(smoke_launch PROPERTIES
        TIMEOUT 90
        ENVIRONMENT "WINNOW_SELFTEST_MS=4000"
        LABELS "smoke"
    )

    # End-to-end metadata read: the full Metadata pipeline parses a committed real
    # camera JPEG via the --metatest flag. Expected make/model are passed by env so
    # the fixture's identity lives here, not in app code. Exits 0 on a match.
    add_test(
        NAME metadata_read
        COMMAND $<TARGET_FILE:Winnow> --metatest
                ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images/sample_nikon_d700.jpg
    )
    set_tests_properties(metadata_read PROPERTIES
        TIMEOUT 60
        ENVIRONMENT "WINNOW_METATEST_MAKE=NIKON;WINNOW_METATEST_MODEL=D700"
        LABELS "metadata"
    )

    # Soak smoke — a few seconds of the bounce harness (--soaktest) over the
    # fixture folder, to verify the load/navigate loop runs and exits cleanly.
    # This is NOT the leak/race hunt (that's tests/soak/run_soak.sh under the
    # sanitizers); it just keeps the harness itself from rotting. Fast-exit
    # avoids teardown flakiness in the quick check.
    #
    # Opt-in (OFF by default) so the normal `ctest` run stays fast:
    #   cmake -DWINNOW_BUILD_SOAK_SMOKE=ON ... && ctest -L soak
    option(WINNOW_BUILD_SOAK_SMOKE "Register the short soak smoke CTest" OFF)
    if(WINNOW_BUILD_SOAK_SMOKE)
        add_test(
            NAME soak_smoke
            COMMAND $<TARGET_FILE:Winnow> --soaktest ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/images
        )
        set_tests_properties(soak_smoke PROPERTIES
            TIMEOUT 60
            ENVIRONMENT "WINNOW_SOAK_MS=5000;WINNOW_SOAK_IMG_MS=20;WINNOW_SOAK_FAST_EXIT=1"
            LABELS "soak"
        )
    endif()
endif()

# -----------------------------------------------------------------------------
# Linux: every test runs headless. The app-launching tests that do not set
# QT_QPA_PLATFORM themselves (smoke_launch, metadata_read, soak_smoke) find a display
# on the Mac, but a Linux run is usually an SSH session or CI with none, where Qt aborts
# with "no Qt platform plugin could be initialized".
# -----------------------------------------------------------------------------
if(UNIX AND NOT APPLE)
    get_directory_property(_winnowLinuxTests TESTS)
    set_property(TEST ${_winnowLinuxTests} APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "QT_QPA_PLATFORM=set:offscreen")
endif()

# -----------------------------------------------------------------------------
# Windows: let every test find its DLLs and Qt plugins. Windows has no rpath, and the
# app's deploy step (windeployqt + third-party DLLs) fills only the Winnow.exe folder
# (build/<preset>/app; app/<cfg> under a multi-config generator), with the plugins the APP
# needs -- not Qt6Test, and not the offscreen platform the
# headless tests ask for. So rather than copying runtimes beside each test, point the
# tests at Qt's own bin/ and plugins/, and at the app dir for OpenCV, libheif, etc.
# -----------------------------------------------------------------------------
if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.22)
    get_target_property(_qtCoreDll Qt6::Core IMPORTED_LOCATION_RELEASE)
    get_filename_component(_qtBin "${_qtCoreDll}" DIRECTORY)
    get_filename_component(_qtPlugins "${_qtBin}/../plugins" ABSOLUTE)
    get_directory_property(_winnowTests TESTS)
    set_property(TEST ${_winnowTests} APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:Winnow>"
        "PATH=path_list_prepend:${_qtBin}"
        "QT_PLUGIN_PATH=set:${_qtPlugins}")
endif()
