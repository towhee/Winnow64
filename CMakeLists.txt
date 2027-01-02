cmake_minimum_required(VERSION 3.21)

# Pin the macOS deployment target (must be set before project()). If left unset
# CMake defaults it to the host OS — e.g. minos 15.6 — which makes the app link
# as a current-OS binary, so system frameworks take their newest code paths. One
# such path (ShareKit's share-sheet image-preview writer) SIGBUSes. Matching
# Qt's own build (minos 11.0) / the legacy qmake build avoids it. The CMake
# preset sets the same value; this is the fallback for non-preset configures.
if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
endif()

project(Winnow VERSION 3.0 LANGUAGES C CXX)

# Single source of truth for the app version. project(VERSION ...) above feeds:
#   - Main/winnow_version.h (generated below) -> the in-app version string
#   - the macOS bundle CFBundleShortVersionString (set in bundle properties)
#   - the deploy scripts, which read the version back from the built artifact
# Bump the version in the project() line above and nowhere else.
#
# WINNOW_VERSION_LABEL is the user-facing version (About, update check, DMG /
# installer name) and may carry a pre-release tag such as "3_beta". The numeric
# PROJECT_VERSION stays in the fields Apple and Windows require to be numeric
# (CFBundleShortVersionString, rc FILEVERSION). Leave the label empty for a plain
# release and it falls back to PROJECT_VERSION.
set(WINNOW_VERSION_LABEL "3.05")
if(NOT WINNOW_VERSION_LABEL)
    set(WINNOW_VERSION_LABEL "${PROJECT_VERSION}")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/winnow_version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Main/winnow_version.h"
    @ONLY)

# Emit build/<preset>/compile_commands.json on every configure so clangd (the
# editor language server) can resolve project includes and Qt headers without
# relying on Qt Creator's .qtc_clangd database. See the project-root .clangd.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(APPLE)
    enable_language(OBJCXX)
endif()

# -----------------------------------------------------------------------------
# SDK sanity guard (macOS)
#   Warn (never fail) when building against a macOS SDK newer than this Mac's
#   OS. A too-new SDK makes Apple frameworks take newer "linked-on-or-after"
#   code paths at runtime, which can misbehave on the older OS. This catches
#   the common version-skew of a newer Xcode (one SDK only) on an older macOS.
# -----------------------------------------------------------------------------
if(APPLE)
    if(CMAKE_OSX_SYSROOT)
        set(_winnow_sdk_arg "${CMAKE_OSX_SYSROOT}")
    else()
        set(_winnow_sdk_arg "macosx")
    endif()
    execute_process(COMMAND xcrun --sdk "${_winnow_sdk_arg}" --show-sdk-version
        OUTPUT_VARIABLE _winnow_sdk_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND sw_vers -productVersion
        OUTPUT_VARIABLE _winnow_os_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_winnow_sdk_version AND _winnow_os_version)
        string(REGEX MATCH "^[0-9]+" _winnow_sdk_major "${_winnow_sdk_version}")
        string(REGEX MATCH "^[0-9]+" _winnow_os_major  "${_winnow_os_version}")
        if(_winnow_sdk_major GREATER _winnow_os_major)
            message(WARNING
                "macOS SDK ${_winnow_sdk_version} is newer than this Mac's OS "
                "${_winnow_os_version}. System frameworks may take newer code paths at "
                "runtime (this previously crashed ShareKit). To build against an SDK "
                "matching the OS, switch the active toolchain "
                "(`sudo xcode-select --switch /Library/Developer/CommandLineTools`) or set "
                "-DCMAKE_OSX_SYSROOT=/Library/Developer/CommandLineTools/SDKs/MacOSX${_winnow_os_major}.sdk")
        endif()
    endif()
endif()

# -----------------------------------------------------------------------------
# Standards / Qt tooling
# -----------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Windows build-wide definitions (apply to every translation unit and all
# targets below, including tests/):
#   NOMINMAX               - stop <windows.h> (via win.h) defining min()/max()
#                            macros, which collide with std::min/std::max in Qt
#                            headers such as QtConcurrent (qtconcurrentreducekernel.h).
#   _CRT_SECURE_NO_WARNINGS- allow standard C functions (e.g. std::strerror) that
#                            MSVC deprecates; /sdl otherwise promotes the C4996
#                            warning to a build error.
if(WIN32)
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# Work around Qt's FindWrapOpenGL.cmake (Qt 6.x) unconditionally adding
# `-framework AGL` on macOS. AGL was removed from macOS years ago and the
# stub framework has no binary, so the linker fails. Pre-creating the
# WrapOpenGL::WrapOpenGL target makes Qt's find module short-circuit
# (see lines 6-9 of FindWrapOpenGL.cmake).
if(APPLE AND NOT TARGET WrapOpenGL::WrapOpenGL)
    add_library(WrapOpenGL::WrapOpenGL INTERFACE IMPORTED GLOBAL)
    target_link_libraries(WrapOpenGL::WrapOpenGL INTERFACE "-framework OpenGL")
endif()

# Sql: the local index database (Cache/cachedb.cpp) behind the develop preview cache
# and the catalog, via the QSQLITE driver. macdeployqt/windeployqt copy the sqldrivers plugin themselves.
find_package(Qt6 REQUIRED COMPONENTS
    Core Widgets Multimedia MultimediaWidgets Concurrent Svg Test Network Sql
)

qt_standard_project_setup()

# -----------------------------------------------------------------------------
# Sources (cross-platform)
# -----------------------------------------------------------------------------
set(WINNOW_SOURCES
    # Cache
    Cache/cachedata.cpp
    Cache/cachedb.cpp
    Cache/catalog.cpp
    Cache/catalogprobe.cpp
    Cache/duplicates.cpp
    Cache/devpreviewcache.cpp
    Cache/thumbcache.cpp
    Cache/framedecoder.cpp
    Cache/imagecache.cpp
    Cache/imagedecoder.cpp
    Cache/metaread.cpp
    Cache/reader.cpp
    Cache/scrollverify.cpp

    # Datamodel
    Datamodel/buildfilters.cpp
    Datamodel/datamodel.cpp
    Datamodel/collectionstore.cpp
    Datamodel/userdb.cpp
    Datamodel/filters.cpp
    Datamodel/selection.cpp

    # Develop
    Develop/cameraprofile.cpp
    Develop/cameraprofilestore.cpp
    Develop/bodybaseline.cpp
    Develop/bodybaselinelearner.cpp
    Develop/lensdb.cpp
    Develop/develop.cpp
    Develop/inputtransform.cpp
    Develop/outputtransform.cpp
    Develop/softproof.cpp
    Develop/softproof.h
    Develop/decodecompare.cpp
    Develop/decodecompare.h
    Develop/gamutop.cpp
    Develop/gamutop.h
    Develop/CameraMatch/cameramatch.cpp
    Develop/CameraMatch/cameramatchrunner.cpp
    Develop/CameraMatch/cameramatchsheet.cpp
    Develop/whitebalance.cpp
    Develop/autotone.cpp
    Develop/workingimagecache.cpp
    Develop/rawrender.cpp
    Develop/rawrender.h
    Develop/Properties/developproperties.cpp
    Develop/Properties/huesatwheel.cpp
    Develop/Properties/primarywheel.cpp
    Develop/Properties/colorgradewheel.cpp
    Develop/Properties/pointcolorwidget.cpp
    Develop/Properties/colorrangewheel.cpp
    Develop/Properties/curveeditor.cpp
    Develop/Properties/detailpreview.cpp
    Develop/Properties/scopeheader.cpp
    Develop/Properties/rawpanel.cpp
    Develop/Properties/maskpanel.cpp
    Develop/Properties/submasklist.cpp
    Develop/Properties/maskeditor.cpp
    Develop/Properties/paneleditor.cpp
    Develop/Scopes/histogramview.cpp
    Develop/Scopes/vectorscopeview.cpp
    Develop/Scopes/waveformview.cpp
    Develop/Scopes/toneregionslider.cpp
    Develop/Scopes/scopesview.cpp
    Develop/Transform/transformpanel.cpp
    Develop/Transform/croptransform.cpp
    Develop/Layers/developlayers.cpp
    Develop/Layers/colorswatch.cpp
    Develop/Samples/chipstrip.cpp
    Develop/Samples/colorpopup.cpp
    Develop/Samples/colorsamples.cpp
    Develop/Samples/samplestore.cpp
    Develop/Samples/sampledetails.cpp
    Develop/Samples/samplewheel.cpp
    Develop/Layers/developbake.cpp
    Develop/Layers/developregroup.cpp
    Develop/Layers/developselect.cpp
    Develop/Layers/developshapes.cpp
    Develop/Layers/developedge.cpp
    Develop/Layers/developstrokes.cpp
    Develop/Layers/developstyle.cpp
    Develop/Layers/developtext.cpp
    Develop/Layers/drawingpanel.cpp
    Develop/Layers/layerassets.cpp
    Develop/Layers/layeredge.cpp
    Develop/Layers/layerfringe.cpp
    Develop/Layers/layernotice.cpp
    Develop/Layers/layermatch.cpp
    Develop/Layers/layerpanel.cpp
    Develop/Layers/layerrowdelegate.cpp
    Develop/Layers/layertool.cpp
    Develop/Layers/itempicker.cpp
    Develop/Layers/textbox.cpp
    Develop/Layers/shapepanel.cpp
    Develop/Layers/shapetool.cpp
    Develop/Layers/texttool.cpp
    Develop/selectiontool.cpp
    Develop/lighttool.cpp
    Develop/Layers/layerdrawing.cpp
    Develop/Layers/layerstrokes.cpp
    Develop/Layers/pixellayer.cpp
    Develop/Replace/replacepanel.cpp
    Develop/History/historypanel.cpp
    Develop/History/historystore.cpp
    Develop/History/historyview.cpp
    Develop/Presets/developpresets.cpp
    Develop/Presets/presetsview.cpp

    # Dialogs
    Dialogs/aboutdlg.cpp
    Dialogs/addnetworkdrivedlg.cpp
    Dialogs/addthumbnailsdlg.cpp
    Dialogs/appdlg.cpp
    Dialogs/catalogrootsdlg.cpp
    Dialogs/copystyledlg.cpp
    Dialogs/editlistdlg.cpp
    Dialogs/savedeveloppresetdlg.cpp
    Dialogs/erasememcardimagesdlg.cpp
    Dialogs/findduplicatesdlg.cpp
    Dialogs/imagedlg.cpp
    Dialogs/ingestdlg.cpp
    Dialogs/ingesterrors.cpp
    Dialogs/loadusbdlg.cpp
    Dialogs/loupeinfodlg.cpp
    Dialogs/managegraphicsdlg.cpp
    Dialogs/manageimagesdlg.cpp
    Dialogs/managetilesdlg.cpp
    Dialogs/patterndlg.cpp
    Dialogs/preferencesdlg.cpp
    Dialogs/exportdlg.cpp
    Dialogs/renamedlg.cpp
    Dialogs/selectionorpicksdlg.cpp
    Dialogs/testaligndlg.cpp
    Dialogs/tokendlg.cpp
    Dialogs/updateAppDlg.cpp
    Dialogs/whatsnewdlg.cpp
    Dialogs/workspacedlg.cpp
    Dialogs/zoomdlg.cpp

    # Effects / Embellish
    Effects/effects.cpp
    Effects/graphicseffect.cpp
    Effects/graphicsitemeventfilter.cpp
    Embellish/embel.cpp
    Embellish/embelcompose.cpp
    Embellish/embelexport.cpp
    Embellish/Properties/embelproperties.cpp

    # Export
    Export/exportpresets.cpp
    Export/imageexporter.cpp

    # File
    File/bookmarks.cpp
    File/fstree.cpp
    File/fsroots.cpp
    File/clouddownload.cpp
    File/hoverdelegate.cpp
    File/ingest.cpp

    # FocusStack
    FocusStack/fs.cpp
    FocusStack/fsalign.cpp
    FocusStack/fsdepth.cpp
    FocusStack/fsfocus.cpp
    FocusStack/fsfusion.cpp
    FocusStack/fsfusiondmap.cpp
    FocusStack/fsfusionpmax.cpp
    FocusStack/fsfusionreassign.cpp
    FocusStack/fsfusionwavelet.cpp
    FocusStack/fsloader.cpp
    FocusStack/fslocalalign.cpp
    FocusStack/fsmerge.cpp
    FocusStack/fsphotometric.cpp
    FocusStack/fsutilities.cpp
    FocusStack/fusionpyr.cpp
    FocusStack/generateFocusStack.cpp

    # Image
    Image/imagealign.cpp
    Image/pixmap.cpp
    Image/slidepreview.cpp
    Image/stack.cpp
    Image/thumb.cpp

    # ImageMerge (Tools > Merge)
    ImageMerge/hdrmerge.cpp
    ImageMerge/hdrmergedlg.cpp
    ImageMerge/hdrmergejob.cpp
    ImageMerge/mergealign.cpp
    ImageMerge/mergeframe.cpp
    ImageMerge/panocompose.cpp
    ImageMerge/panofill.cpp
    ImageMerge/panogeometry.cpp
    ImageMerge/panomerge.cpp
    ImageMerge/panomergedlg.cpp

    # ImageFormats
    ImageFormats/Canon/canon.cpp
    ImageFormats/Canon/canoncr3.cpp
    ImageFormats/Canon/crx.cpp
    ImageFormats/Canon/crxcodec.cpp
    ImageFormats/Dcp/dcp.cpp
    ImageFormats/Dcp/dcpwriter.cpp
    ImageFormats/Dng/dng.cpp
    ImageFormats/Dng/dngjxl.cpp
    ImageFormats/Dng/dngwriter.cpp
    ImageFormats/Fuji/fuji.cpp
    ImageFormats/Fuji/fujicompressed.cpp
    ImageFormats/Heic/heic.cpp
    ImageFormats/Jpeg/jpeg.cpp
    ImageFormats/Jxl/jxl.cpp
    ImageFormats/Jxl/jxlframe.cpp
    ImageFormats/Jxl/jxlmetadata.cpp
    ImageFormats/Nikon/nikon.cpp
    ImageFormats/Olympus/olympus.cpp
    ImageFormats/Panasonic/panasonic.cpp
    ImageFormats/Png/png.cpp
    ImageFormats/Raw/cameramatrix.cpp
    ImageFormats/Raw/cameramatrixa.cpp
    ImageFormats/Raw/cameramodel.cpp
    ImageFormats/Raw/demosaic.cpp
    ImageFormats/Raw/demosaicrcd.cpp
    ImageFormats/Raw/demosaicamaze.cpp
    ImageFormats/Raw/demosaicmarkesteijn.cpp
    ImageFormats/Raw/demosaicdual.cpp
    ImageFormats/Raw/hotpixel.cpp
    ImageFormats/Raw/highlightrecon.cpp
    ImageFormats/Raw/highlightopposed.cpp
    ImageFormats/Raw/highlightfill.cpp
    ImageFormats/Raw/learneddenoise.cpp
    ImageFormats/Raw/losslessjpeg.cpp
    ImageFormats/Raw/rawcolor.cpp
    ImageFormats/Raw/pmrid.cpp
    ImageFormats/Raw/pmridcache.cpp
    ImageFormats/Raw/rawformat.cpp
    ImageFormats/Raw/tiffwalk.cpp
    ImageFormats/Sony/sony.cpp
    ImageFormats/Tiff/rorytiff.cpp
    ImageFormats/Tiff/tiff.cpp
    ImageFormats/Tiff/tiffthumbembed.cpp
    ImageFormats/Tiff/tiffthumbembedder.cpp
    ImageFormats/Video/mov.cpp
    ImageFormats/Video/mp4.cpp

    # ImageStack
    ImageStack/focushalo.cpp
    ImageStack/focusstackutilities.cpp
    ImageStack/focuswavelet.cpp
    ImageStack/stack_depth_map.cpp
    ImageStack/stack_focus_measure.cpp
    ImageStack/stackaligner.cpp
    ImageStack/stackcontroller.cpp
    ImageStack/stackfusion.cpp

    # Lcms2 (C)
    Lcms2/cmsalpha.c
    Lcms2/cmscam02.c
    Lcms2/cmscgats.c
    Lcms2/cmscnvrt.c
    Lcms2/cmserr.c
    Lcms2/cmsgamma.c
    Lcms2/cmsgmt.c
    Lcms2/cmshalf.c
    Lcms2/cmsintrp.c
    Lcms2/cmsio0.c
    Lcms2/cmsio1.c
    Lcms2/cmslut.c
    Lcms2/cmsmd5.c
    Lcms2/cmsmtrx.c
    Lcms2/cmsnamed.c
    Lcms2/cmsopt.c
    Lcms2/cmspack.c
    Lcms2/cmspcs.c
    Lcms2/cmsplugin.c
    Lcms2/cmsps2.c
    Lcms2/cmssamp.c
    Lcms2/cmssm.c
    Lcms2/cmstypes.c
    Lcms2/cmsvirt.c
    Lcms2/cmswtpnt.c
    Lcms2/cmsxform.c

    # Log
    Log/issue.cpp
    Log/log.cpp

    # Main
    Main/catalogenumerate.cpp
    Main/catalogscanner.cpp
    Main/devpreviewbuilder.cpp
    Main/autodevpreviews.cpp
    Main/selftestmutation.cpp
    Main/selftestpark.cpp
    Main/diagnostics.cpp
    Main/dockwidget.cpp
    Main/showhidebar.cpp
    Main/thumbsizecontrol.cpp
    Main/draganddrop.cpp
    Main/externalapp.cpp
    Main/fileoperations.cpp
    Main/global.cpp
    Main/initialize.cpp
    Main/main.cpp
    Main/mainwindow.cpp
    Main/menusandactions.cpp
    Main/navigate.cpp
    Main/mwversions.cpp
    Main/mwlayers.cpp
    Main/mwsamples.cpp
    Main/mwundo.cpp
    Main/mwfileundo.cpp
    Main/mwstalethumbs.cpp
    Main/mwimagemerge.cpp
    Main/mwcollections.cpp
    Main/mwplaces.cpp
    Main/mwduplicates.cpp
    Main/mwbursts.cpp
    Main/mwstacks.cpp
    Main/mwgeotag.cpp
    Main/selftestnav.cpp
    Main/pick.cpp
    Main/qtlocalpeer.cpp
    # qtlockedfile.cpp is #included by qtlocalpeer.cpp — do not compile standalone
    Main/qtsingleapplication.cpp
    Main/setandupdate.cpp
    Main/settings.cpp
    Main/slideshow.cpp
    Main/sortandfilter.cpp
    Main/keywordedit.cpp
    Utilities/flowlayout.cpp
    Utilities/flowlayout.h
    Utilities/gradientheader.h
    Utilities/resizegrip.h
    Utilities/panelbuttonbar.h
    Datamodel/keywordvocab.cpp
    Datamodel/keywordvocab.h
    Views/keywordtree.cpp
    Views/keywordtree.h
    Views/keywordtags.cpp
    Views/keywordtags.h
    Views/keywordshelf.cpp
    Views/keywordshelf.h
    Views/keywordspanelmenu.cpp
    Views/keywordspanelmenu.h
    Utilities/modelstore.cpp
    Utilities/modelstore.h
    Dialogs/modeldownloaddlg.cpp
    Dialogs/modeldownloaddlg.h
    Dialogs/managemodelsdlg.cpp
    Dialogs/managemodelsdlg.h
    Dialogs/keyworddropdlg.cpp
    Dialogs/keyworddropdlg.h
    Dialogs/keywordmergedlg.cpp
    Dialogs/keywordmergedlg.h
    Dialogs/applecamerasdlg.cpp
    Dialogs/applecamerasdlg.h
    Dialogs/versioncollectionsdlg.cpp
    Dialogs/versioncollectionsdlg.h
    Dialogs/keywordtidydlg.cpp
    Dialogs/keywordtidydlg.h
    Dialogs/keywordauditdlg.cpp
    Dialogs/keywordauditdlg.h
    Main/keywordauditjob.cpp
    Main/keywordauditjob.h
    Main/keywordsuggester.cpp
    Main/keywordsuggester.h
    Main/keywordauditprobe.cpp
    Main/keywordauditprobe.h
    Datamodel/keywordauditstore.cpp
    Datamodel/keywordauditstore.h
    Datamodel/savedpicks.cpp
    Datamodel/savedpicks.h
    Datamodel/duplicateok.cpp
    Datamodel/duplicateok.h
    Datamodel/emptyfolders.cpp
    Datamodel/emptyfolders.h
    Datamodel/shelfgroups.cpp
    Datamodel/shelfgroups.h
    Datamodel/keptcolors.cpp
    Datamodel/keptcolors.h
    Datamodel/rowselection.h
    Utilities/visualaudit.cpp
    Utilities/visualaudit.h
    Utilities/screensampler.cpp
    Utilities/screensampler.h
    Cache/embeddingstore.cpp
    Cache/embeddingstore.h
    Main/status.cpp
    Main/test.cpp
    Main/viewmodes.cpp
    Main/widgetcss.cpp
    Main/workspaces.cpp

    # Metadata
    Metadata/colorspaces.cpp
    Metadata/exif.cpp
    Metadata/ExifTool.cpp
    Metadata/gps.cpp
    Metadata/ifd.cpp
    Metadata/iptc.cpp
    Metadata/irb.cpp
    Metadata/metadata.cpp
    Metadata/metareport.cpp
    Metadata/versions.cpp
    Metadata/stacks.cpp
    Metadata/xmp.cpp
    Metadata/xmpembed.cpp

    # PropertyEditor
    PropertyEditor/preferences.cpp
    PropertyEditor/propertydelegate.cpp
    PropertyEditor/propertyeditor.cpp
    PropertyEditor/propertywidgets.cpp

    # Utilities
    Utilities/bit.cpp
    Utilities/classificationlabel.cpp
    Utilities/clipboardimage.cpp
    Utilities/coloranalysis.cpp
    Utilities/dirwatcher.cpp
    Utilities/dropshadowlabel.cpp
    Utilities/focuspointtrainer.cpp
    Utilities/focuspredictor.cpp
    Utilities/inference/inferencesession.cpp
    Utilities/inference/ortbackend.cpp
    Utilities/inference/miganfill.cpp
    Utilities/inference/lamafill.cpp
    Utilities/inference/birefnet.cpp
    Utilities/inference/vitmatte.cpp
    Utilities/inference/eomtscene.cpp
    Utilities/inference/sam21predictor.cpp
    Utilities/inference/sam3people.cpp
    Utilities/inference/cliptokenizer.cpp
    Utilities/inference/imageembedder.cpp
    Utilities/subjectpredictor.cpp
    Utilities/objectmaskpredictor.cpp
    Utilities/segmenter.cpp
    Utilities/skypredictor.cpp
    Utilities/depthpredictor.cpp
    Utilities/normalpredictor.cpp
    Utilities/foldercompressor.cpp
    Utilities/displaycolor.cpp
    Utilities/findbar.cpp
    Utilities/htmlwindow.cpp
    Utilities/icc.cpp
    Utilities/ingestprobe.cpp
    Utilities/panelprobe.cpp
    Utilities/rowtrail.cpp
    Utilities/inputdlg.cpp
    Utilities/msgbox.cpp
    Utilities/performance.cpp
    Utilities/editprogress.cpp
    Utilities/crashhandler.cpp
    Utilities/hardexit.cpp
    Utilities/popup.cpp
    Utilities/zchunkdevice.cpp
    Utilities/progress.cpp
    Utilities/renamefile.cpp
    Utilities/reportdialog.cpp
    Utilities/showhelp.cpp
    Utilities/stresstest.cpp
    Utilities/tokenfilename.cpp
    Utilities/titlebar.cpp
    Utilities/collapsiblesections.cpp
    Utilities/screenfit.cpp
    Utilities/startuptrace.cpp
    Utilities/startupwindow.cpp
    Utilities/tipwrap.cpp
    Utilities/usbutil.cpp
    Utilities/volumemonitor.cpp
    Utilities/appinstaller.cpp
    Utilities/volumeinfo.cpp
    Utilities/dirlisting.cpp
    File/netfetch.cpp
    Utilities/cloudroots.cpp
    Utilities/cloudthumbs.cpp
    Utilities/netdrives.cpp
    Utilities/netservers.cpp
    Utilities/netserversparse.cpp
    Utilities/fileops.cpp
    Utilities/utilities.cpp
    Utilities/waitcursor.cpp
    Utilities/winnets.cpp
    Undo/undomanager.cpp

    # Views
    Views/compareImages.cpp
    Views/compareview.cpp
    Views/iconview.cpp
    Views/iconviewdelegate.cpp
    Views/imageview.cpp
    Views/infostring.cpp
    Views/catalogview.cpp
    Datamodel/imagerow.cpp
    Datamodel/librarysnapshot.cpp
    Datamodel/rowscratch.cpp
    Datamodel/devpreviewready.cpp
    Views/libtree.cpp
    Views/collectiontree.cpp
    Utilities/queryexpr.cpp
    Utilities/burstgroups.cpp
    Dialogs/querybuilder.cpp
    Views/filterpanel.cpp
    Views/infoview.cpp
    Views/tableview.cpp
    Views/videoview.cpp
    Views/videowidget.cpp
    Utilities/geo.cpp
    Views/Map/maptilesource.cpp
    Views/Map/mapview.cpp
    Views/Map/placelist.cpp
    Dialogs/placedlg.cpp
)

# -----------------------------------------------------------------------------
# Headers (cross-platform). Listed so they show up in IDEs and trigger AUTOMOC.
# -----------------------------------------------------------------------------
set(WINNOW_HEADERS
    Cache/cachedata.h
    Cache/catalog.h
    Cache/catalogprobe.h
    Cache/duplicateclassify.h
    Cache/duplicates.h
    Cache/devpreviewcache.h
    Cache/thumbcache.h
    Cache/mountsnapshot.h
    Cache/framedecoder.h
    Cache/imagecache.h
    Cache/deferredrows.h
    Cache/decodeverdict.h
    Cache/pipelinecounters.h
    Cache/imagedecoder.h
    Cache/metaread.h
    Cache/scrollverify.h
    Cache/reader.h

    Datamodel/buildfilters.h
    Datamodel/datamodel.h
    Datamodel/collectionstore.h
    Datamodel/userdb.h
    Datamodel/filters.h
    Datamodel/filtersnapshot.h
    Datamodel/modelsync.h
    Datamodel/rowwatch.h
    Datamodel/rowfields.h
    Datamodel/iconstore.h
    Datamodel/imagerow.h
    Datamodel/rowscratch.h
    Datamodel/devpreviewready.h
    Datamodel/filterpredicate.h
    Views/libtree.h
    Views/collectiontree.h
    Utilities/queryexpr.h
    Utilities/burstgroups.h
    Dialogs/querybuilder.h
    Views/loadcurtain.h
    Datamodel/selection.h

    Develop/baselineexposure.h
    Develop/baselineexposuredata.h
    Develop/bodybaseline.h
    Develop/bodybaselinelearner.h
    Develop/cameracurve.h
    Develop/cameracurvedata.h
    Develop/cameraprofile.h
    Develop/cameraprofilestore.h
    Develop/profilewb.h
    Develop/CameraMatch/cameramatch.h
    Develop/CameraMatch/cameramatchrunner.h
    Develop/CameraMatch/cameramatchsheet.h
    Develop/lensdb.h
    Develop/lensprofile.h
    Develop/develop.h
    Develop/outputlook.h
    Develop/huesatmap.h
    Develop/gaintablemap.h
    Develop/calibrate.h
    Develop/colorgrade.h
    Develop/colormixer.h
    Develop/pointcolor.h
    Develop/colorspace.h
    Develop/tonecurve.h
    Develop/editparams.h
    Develop/developschema.h
    Develop/developrevision.h
    Develop/inputtransform.h
    Develop/beammask.h
    Develop/lightmask.h
    Develop/maskrefs.h
    Develop/lightshadow.h
    Develop/lightvariants.h
    Develop/selectionmask.h
    Develop/selectiontool.h
    Develop/lighttool.h
    Develop/toolcanvas.h
    Develop/maskfalloff.h
    Develop/outputtransform.h
    Develop/rangemask.h
    Develop/whitebalance.h
    Develop/autotone.h
    Develop/areashrink.h
    Develop/workingimage.h
    Develop/Properties/developproperties.h
    Develop/Properties/huesatwheel.h
    Develop/Properties/primarywheel.h
    Develop/Properties/colorgradewheel.h
    Develop/Properties/pointcolorwidget.h
    Develop/Properties/colorrangewheel.h
    Develop/Properties/curveeditor.h
    Develop/Properties/scopeheader.h
    Develop/Properties/detailpreview.h
    Develop/Properties/rawpanel.h
    Develop/Properties/maskpanel.h
    Develop/Properties/submasklist.h
    Develop/Properties/maskeditor.h
    Develop/Properties/paneleditor.h
    Develop/Scopes/scopedata.h
    Develop/Scopes/histogramview.h
    Develop/Scopes/vectorscopeview.h
    Develop/Scopes/waveformview.h
    Develop/Scopes/toneregionslider.h
    Develop/Scopes/scopesview.h
    Develop/Transform/transformpanel.h
    Develop/Transform/croptransform.h
    Develop/Layers/layerassets.h
    Develop/Layers/layeredge.h
    Develop/Layers/layerfringe.h
    Develop/Layers/layernotice.h
    Develop/Layers/layermatch.h
    Develop/Layers/layerpanel.h
    Develop/Layers/layerrowdelegate.h
    Develop/Layers/layertool.h
    Develop/Layers/itempicker.h
    Develop/Layers/annotationstyle.h
    Develop/Layers/colorswatch.h
    Develop/Samples/chipstrip.h
    Develop/Samples/colorpopup.h
    Develop/Samples/colorsample.h
    Develop/Samples/colorsamples.h
    Develop/Samples/samplestore.h
    Develop/Samples/sampledetails.h
    Develop/Samples/samplewheel.h
    Develop/Layers/drawingpanel.h
    Develop/Layers/textbox.h
    Develop/Layers/panelparts.h
    Develop/Properties/finishrow.h
    Develop/Layers/shapeedit.h
    Develop/Layers/shapepanel.h
    Develop/Layers/shapetool.h
    Develop/Layers/texttool.h
    Develop/Layers/itemhandles.h
    Develop/Layers/layertransform.h
    Develop/Layers/layeritems.h
    Develop/Layers/strokeitems.h
    Develop/Layers/layerrows.h
    Develop/Layers/layerdrawing.h
    Develop/Layers/layersoft.h
    Develop/Layers/shadowedit.h
    Develop/Layers/layerstrokes.h
    Develop/Layers/layerutil.h
    Develop/Layers/pixellayer.h
    Develop/Replace/replacepanel.h
    Develop/History/develophistory.h
    Develop/History/historyentry.h
    Develop/History/historystore.h
    Develop/History/historypanel.h
    Develop/History/historyview.h
    Develop/Presets/developpresets.h
    Develop/Presets/presetsview.h

    Dialogs/aboutdlg.h
    Dialogs/addnetworkdrivedlg.h
    Dialogs/addthumbnailsdlg.h
    Dialogs/appdlg.h
    Dialogs/catalogrootsdlg.h
    Dialogs/copystyledlg.h
    Dialogs/editlistdlg.h
    Dialogs/savedeveloppresetdlg.h
    Dialogs/erasememcardimagesdlg.h
    Dialogs/findduplicatesdlg.h
    Dialogs/imagedlg.h
    Dialogs/ingestdlg.h
    Dialogs/ingesterrors.h
    Dialogs/loadusbdlg.h
    Dialogs/loupeinfodlg.h
    Dialogs/managegraphicsdlg.h
    Dialogs/manageimagesdlg.h
    Dialogs/managetilesdlg.h
    Dialogs/patterndlg.h
    Dialogs/preferencesdlg.h
    Dialogs/exportdlg.h
    Dialogs/renamedlg.h
    Dialogs/selectionorpicksdlg.h
    Dialogs/testaligndlg.h
    Dialogs/tokendlg.h
    Dialogs/updateAppDlg.h
    Dialogs/whatsnewdlg.h
    Dialogs/workspacedlg.h
    Dialogs/zoomdlg.h

    Effects/effects.h
    Effects/graphicseffect.h
    Effects/graphicsitemeventfilter.h
    Effects/interpolate.h
    Effects/REF_imageblitz_effects.h

    Embellish/embel.h
    Embellish/embelcompose.h
    Embellish/embelexport.h
    Embellish/Properties/embelproperties.h

    Export/exportpresets.h
    Export/exportsettings.h
    Export/imageexporter.h

    File/bookmarks.h
    File/fstree.h
    File/fsroots.h
    File/clouddownload.h
    File/hoverdelegate.h
    File/ingest.h

    FocusStack/FSFusionWaveletTemplates.h
    FocusStack/fs.h
    FocusStack/fsalign.h
    FocusStack/fsalign_types.h
    FocusStack/fsdepth.h
    FocusStack/fsfocus.h
    FocusStack/fsfusion.h
    FocusStack/fsfusiondmap.h
    FocusStack/fsfusionpmax.h
    FocusStack/fsfusionreassign.h
    FocusStack/fsfusionwavelet.h
    FocusStack/fsloader.h
    FocusStack/fslocalalign.h
    FocusStack/fsmerge.h
    FocusStack/fsphotometric.h
    FocusStack/fsutilities.h
    FocusStack/fusionpyr.h

    Image/decodereason.h
    Image/imagealign.h
    Image/pixmap.h
    Image/slidepreview.h
    Image/stack.h
    Image/thumb.h
    Image/stalethumb.h

    ImageMerge/hdrmerge.h
    ImageMerge/hdrmergedlg.h
    ImageMerge/hdrmergejob.h
    ImageMerge/mergealign.h
    ImageMerge/mergeframe.h
    ImageMerge/panocompose.h
    ImageMerge/panofill.h
    ImageMerge/panogeometry.h
    ImageMerge/panomerge.h
    ImageMerge/panomergedlg.h
    ImageMerge/panomergejob.h
    ImageMerge/panoprojection.h
    ImageMerge/panorectangle.h

    ImageFormats/Canon/canon.h
    ImageFormats/Canon/crxcodec.h
    ImageFormats/Canon/canoncr3.h
    ImageFormats/Dcp/dcp.h
    ImageFormats/Dcp/dcpwriter.h
    ImageFormats/Dng/dng.h
    ImageFormats/Dng/dngjxl.h
    ImageFormats/Dng/dngfloat.h
    ImageFormats/Dng/dngdeflate.h
    ImageFormats/Dng/dngwriter.h
    ImageFormats/Fuji/fuji.h
    ImageFormats/Fuji/fujicompressed.h
    ImageFormats/Heic/heic.h
    ImageFormats/Heic/heif.h
    ImageFormats/Jpeg/jpeg.h
    ImageFormats/Jxl/jxl.h
    ImageFormats/Jxl/jxlboxes.h
    ImageFormats/Jxl/jxlframe.h
    ImageFormats/Jxl/jxlrunner.h
    ImageFormats/Nikon/nikon.h
    ImageFormats/Olympus/olympus.h
    ImageFormats/Panasonic/panasonic.h
    ImageFormats/Png/png.h
    ImageFormats/Raw/applerawdecode.h
    ImageFormats/Raw/cameramatrix.h
    ImageFormats/Raw/cameramodel.h
    ImageFormats/Raw/demosaic.h
    ImageFormats/Raw/demosaicfloat.h
    ImageFormats/Raw/hotpixel.h
    ImageFormats/Raw/highlightrecon.h
    ImageFormats/Raw/highlightopposed.h
    ImageFormats/Raw/highlightfill.h
    ImageFormats/Raw/learneddenoise.h
    ImageFormats/Raw/losslessjpeg.h
    ImageFormats/Raw/rawcolor.h
    ImageFormats/Raw/pmrid.h
    ImageFormats/Raw/pmridcache.h
    ImageFormats/Raw/rawformat.h
    ImageFormats/Raw/tiffwalk.h
    ImageFormats/Raw/rawimage.h
    ImageFormats/Raw/decoderrevision.h
    ImageFormats/Sony/sony.h
    ImageFormats/Tiff/rorytiff.h
    ImageFormats/Tiff/tiff.h
    ImageFormats/Tiff/tiffthumbembed.h
    ImageFormats/Tiff/tiffthumbembedder.h
    ImageFormats/Video/mov.h
    ImageFormats/Video/mp4.h

    ImageStack/FocusStackConstants.h
    ImageStack/focushalo.h
    ImageStack/focusstackutilities.h
    ImageStack/focuswavelet.h
    ImageStack/stack_depth_map.h
    ImageStack/stack_focus_measure.h
    ImageStack/stackaligner.h
    ImageStack/stackcontroller.h
    ImageStack/stackfusion.h

    Lcms2/lcms2.h
    Lcms2/lcms2_plugin.h

    Log/issue.h
    Log/log.h

    Main/dockwidget.h
    Main/showhidebar.h
    Main/thumbsizecontrol.h
    Main/rightedgepin.h
    Main/global.h
    Main/catalogenumerate.h
    Main/catalogscanner.h
    Main/catalogscope.h
    Main/devpreviewpolicy.h
    Main/guardedjob.h
    Main/mainwindow.h
    Main/qtlocalpeer.h
    Main/qtlockedfile.h
    Main/qtsingleapplication.h
    Main/widgetcss.h

    Metadata/colorspaces.h
    Metadata/exif.h
    Metadata/ExifTool.h
    Metadata/gps.h
    Metadata/ifd.h
    Metadata/imagemetadata.h
    Metadata/indexmetadata.h
    Metadata/keywordpaths.h
    Metadata/rawsensorinfo.h
    Metadata/iptc.h
    Metadata/irb.h
    Metadata/metadata.h
    Metadata/metareport.h
    Metadata/metatext.h
    Metadata/previewturn.h
    Metadata/rapidxml.h
    Metadata/rapidxml_print_rgh.h
    Metadata/versions.h
    Metadata/stacks.h
    Metadata/xmp.h
    Metadata/xmpapply.h
    Metadata/xmpembed.h

    PropertyEditor/preferences.h
    PropertyEditor/propertydelegate.h
    PropertyEditor/propertyeditor.h
    PropertyEditor/propertywidgets.h
    PropertyEditor/sliderramp.h

    Utilities/bit.h
    Utilities/classificationlabel.h
    Utilities/clipboardimage.h
    Utilities/coloranalysis.h
    Utilities/dirwatcher.h
    Utilities/dropshadowlabel.h
    Utilities/focuspointtrainer.h
    Utilities/focuspredictor.h
    Utilities/inference/inferencebackend.h
    Utilities/inference/inferencesession.h
    Utilities/inference/ortbackend.h
    Utilities/inference/miganfill.h
    Utilities/inference/lamafill.h
    Utilities/inference/filllevel.h
    Utilities/inference/modelfillcache.h
    Utilities/inference/imageembedder.h
    Utilities/subjectpredictor.h
    Utilities/objectmaskpredictor.h
    Utilities/segmenter.h
    Utilities/skypredictor.h
    Utilities/depthpredictor.h
    Utilities/normalpredictor.h
    Utilities/foldercompressor.h
    Utilities/displaycolor.h
    Utilities/helpcontents.h
    Utilities/findbar.h
    Utilities/textentry.h
    Utilities/htmlwindow.h
    Utilities/icc.h
    Utilities/ingestprobe.h
    Utilities/panelprobe.h
    Utilities/rowtrail.h
    Utilities/inputdlg.h
    Utilities/msgbox.h
    Utilities/movingavg.h
    Utilities/performance.h
    Utilities/editprogress.h
    Utilities/crashhandler.h
    Utilities/hardexit.h
    Utilities/popup.h
    Utilities/titlebar.h
    Utilities/collapsiblesections.h
    Utilities/screenfit.h
    Utilities/startuptrace.h
    Utilities/startupwindow.h
    Utilities/tipwrap.h
    Utilities/progress.h
    Utilities/renamefile.h
    Utilities/reportdialog.h
    Utilities/showhelp.h
    Utilities/stresstest.h
    Utilities/tokenfilename.h
    Utilities/usbutil.h
    Utilities/volumemonitor.h
    Utilities/appinstaller.h
    Utilities/appupdate.h
    Utilities/volumeinfo.h
    Utilities/dirlisting.h
    File/netfetch.h
    Utilities/cloudroots.h
    Utilities/cloudthumbs.h
    Utilities/netdrives.h
    Utilities/netservers.h
    Utilities/backgroundpriority.h
    Utilities/dragintent.h
    Utilities/fileops.h
    Utilities/foldertree.h
    Utilities/pinnedcolumns.h
    Utilities/searchterms.h
    Utilities/utilities.h
    Utilities/versionkey.h
    Utilities/waitcursor.h
    Undo/undomanager.h
    Undo/undocommands.h
    Undo/fileundo.h
    Undo/keywordundo.h
    Utilities/winnets.h

    Views/compareImages.h
    Views/compareview.h
    Views/iconview.h
    Views/thumbsizesteps.h
    Views/iconviewdelegate.h
    Views/imageview.h
    Views/loupeshown.h
    Views/infostring.h
    Views/catalogview.h
    Views/filterpanel.h
    Views/infoview.h
    Views/tableview.h
    Views/videoview.h
    Views/videowidget.h
    Utilities/geo.h
    Views/Map/maptilesource.h
    Views/Map/mapview.h
    Views/Map/placelist.h
    Dialogs/placedlg.h
)

# -----------------------------------------------------------------------------
# UI forms
# -----------------------------------------------------------------------------
set(WINNOW_FORMS
    Dialogs/aboutdlg.ui
    Dialogs/addthumbnailsdlg.ui
    Dialogs/aligndlg.ui
    Dialogs/appdlg.ui
    Dialogs/copystyledlg.ui
    Dialogs/editlistdlg.ui
    Dialogs/erasememcardimagesdlg.ui
    Dialogs/findduplicatesdlg.ui
    Dialogs/imagedlg.ui
    Dialogs/ingestdlg.ui
    Dialogs/ingesterrors.ui
    Dialogs/loadusbdlg.ui
    Dialogs/loupeinfodlg.ui
    Dialogs/managegraphicsdlg.ui
    Dialogs/manageimagesdlg.ui
    Dialogs/managetilesdlg.ui
    Dialogs/patterndlg.ui
    Dialogs/renamedlg.ui
    Dialogs/renamefiledlg.ui
    Dialogs/selectionorpicksdlg.ui
    Dialogs/test1.ui
    Dialogs/test12.ui
    Dialogs/testaligndlg.ui
    Dialogs/testdlg.ui
    Dialogs/tokendlg.ui
    Dialogs/updateAppDlg.ui
    Dialogs/zoomdlg.ui
    Embellish/embelCoord.ui
    Help/message.ui
    Help/shortcutsform.ui
    Help/welcome.ui
    Metadata/metadatareport.ui
    Utilities/inputdlg.ui
)

# Gather all .ui files into a single flat "UI" node in the IDE tree (like
# qmake's Forms node) instead of scattering them across their source folders.
# Display-only; no TREE = flat list. Mirrors the `notes` source_group below.
source_group("UI" FILES ${WINNOW_FORMS})

# lensfun's lens database (Develop/LensDb, CC BY-SA), compiled in as :/lensfun/*.xml.
# LICENSE, THIRD_PARTY_NOTICES.md and licenses/*, compiled in as :/licenses/* so the
# About dialog can show them and every build carries its license texts.
# greycard's learned highlight fill weights (ImageFormats/Raw/HighlightFill, 232 KB,
# GPL-3.0-or-later), compiled in as :/highlightfill/hl-1.bin.
set(WINNOW_RESOURCES winnow.qrc Develop/LensDb/lensfun.qrc licenses/licenses.qrc
    ImageFormats/Raw/HighlightFill/highlightfill.qrc)

# -----------------------------------------------------------------------------
# Notes folder — listed so it shows up in the IDE project tree.
# Not compiled, not processed by AUTOMOC/AUTOUIC/AUTORCC.
# -----------------------------------------------------------------------------
file(GLOB_RECURSE WINNOW_NOTES
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    CONFIGURE_DEPENDS
    "notes/*")
set_source_files_properties(${WINNOW_NOTES} PROPERTIES
    HEADER_FILE_ONLY TRUE
    SKIP_AUTOGEN TRUE)
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/notes PREFIX "notes" FILES ${WINNOW_NOTES})

# -----------------------------------------------------------------------------
# Platform-specific sources / headers
# -----------------------------------------------------------------------------
if(APPLE)
    list(APPEND WINNOW_SOURCES
        Cache/framedecoder_mac.mm
        ImageFormats/Raw/applerawdecode.mm
        Image/thumb_mac.mm
        ImageFormats/Jpeg/jpeg2.cpp
        ImageFormats/Jpeg/jpegturbo.cpp
        ImageFormats/Jpeg/jpgdecoder.cpp
        ImageFormats/Tiff/libtiff.cpp
        # qtlockedfile_unix.cpp is #included by qtlocalpeer.cpp — do not compile standalone
        Utilities/mac.mm
        Utilities/cloudthumbs_mac.mm
        Utilities/netservers_mac.mm
    )
    list(APPEND WINNOW_HEADERS
        ImageFormats/Jpeg/decoderJpg.h
        ImageFormats/Jpeg/jpeg2.h
        ImageFormats/Jpeg/jpgdecoder.h
        ImageFormats/Jpeg/jpegturbo.h
        ImageFormats/Tiff/libtiff.h
        Utilities/mac.h
    )
elseif(WIN32)
    list(APPEND WINNOW_SOURCES
        # qtlockedfile_win.cpp is #included by qtlocalpeer.cpp — do not compile standalone
        Main/winnativeeventfilter.cpp
        Utilities/win.cpp
    )
    list(APPEND WINNOW_HEADERS
        ImageFormats/Heic/de265.h
        Main/winnativeeventfilter.h
        Utilities/win.h
    )
elseif(UNIX)
    list(APPEND WINNOW_SOURCES
        Utilities/linux.cpp
    )
    list(APPEND WINNOW_HEADERS
        Utilities/linux.h
    )
endif()

# -----------------------------------------------------------------------------
# Target
# -----------------------------------------------------------------------------
qt_add_executable(Winnow
    MACOSX_BUNDLE
    WIN32                       # ignored on non-Windows
    ${WINNOW_SOURCES}
    ${WINNOW_HEADERS}
    ${WINNOW_FORMS}
    ${WINNOW_RESOURCES}
    ${WINNOW_NOTES}
    Main/help.cpp

)

# "What's new" (Dialogs/whatsnewdlg.*): this version's release notes, compiled in so they
# read offline. release.sh prepare requires packaging/changes/<label>.md, so a release
# build always has them; a dev build with no file for its label gets an empty one.
set(_winnow_whatsnew_src "${CMAKE_CURRENT_SOURCE_DIR}/packaging/changes/${WINNOW_VERSION_LABEL}.md")
set(_winnow_whatsnew "${CMAKE_CURRENT_BINARY_DIR}/whatsnew/whatsnew.md")
if(EXISTS "${_winnow_whatsnew_src}")
    configure_file("${_winnow_whatsnew_src}" "${_winnow_whatsnew}" COPYONLY)
else()
    file(WRITE "${_winnow_whatsnew}" "")
endif()
qt_add_resources(Winnow "whatsnew"
    PREFIX "/whatsnew"
    BASE "${CMAKE_CURRENT_BINARY_DIR}/whatsnew"
    FILES "${_winnow_whatsnew}"
)

target_compile_definitions(Winnow PRIVATE
    QT_DISABLE_DEPRECATED_BEFORE=0x051500
    # Rory only: "Set Default from Current Layout" writes Workspaces/defaults.json back
    # into the source tree so the captured layout ships (see MW::captureWorkflowDefault).
    WINNOW_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_include_directories(Winnow PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}      # generated Main/winnow_version.h
    Dialogs
    Utilities
    FocusStack
)

# qmake puts all generated ui_*.h headers in a single UI_DIR, so any source
# can include any of them. CMake AUTOUIC by default only searches alongside
# the .h that includes ui_*.h. Add every directory containing .ui files.
set_target_properties(Winnow PROPERTIES
    AUTOUIC_SEARCH_PATHS
        "${CMAKE_CURRENT_SOURCE_DIR}/Dialogs;${CMAKE_CURRENT_SOURCE_DIR}/Embellish;${CMAKE_CURRENT_SOURCE_DIR}/Help;${CMAKE_CURRENT_SOURCE_DIR}/Metadata;${CMAKE_CURRENT_SOURCE_DIR}/Utilities"
)

target_link_libraries(Winnow PRIVATE
    Qt6::Core
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::MultimediaWidgets
    Qt6::Concurrent
    Qt6::Svg
    Qt6::Test
    Qt6::Network
    Qt6::Sql
)

# Mirrors `macx-clang: QMAKE_CXXFLAGS += -include arm_acle.h`. ARM-only header: it
# #errors on an x86_64 (Intel) build.
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
    target_compile_options(Winnow PRIVATE -include arm_acle.h)
endif()

# Release hardening (mirrors the .pro)
target_compile_options(Winnow PRIVATE
    "$<$<AND:$<CONFIG:Release>,$<PLATFORM_ID:Darwin>>:-fstack-protector-strong>"
    "$<$<AND:$<CONFIG:Release>,$<PLATFORM_ID:Darwin>>:-D_FORTIFY_SOURCE=2>"
    "$<$<AND:$<CONFIG:Release>,$<CXX_COMPILER_ID:MSVC>>:/sdl>"
)

# Suppress MSVC warning C4138 ("*/ found outside of comment") to match the .pro
if(MSVC)
    # /bigobj: mainwindow.cpp has more sections than a plain .obj can hold (C1128).
    target_compile_options(Winnow PRIVATE /wd4138 /Zc:__cplusplus /bigobj)
endif()

# =============================================================================
# ONNX Runtime (unified neural-inference layer: raw denoise + future models).
# Opt-in until the runtime is vendored on both platforms: OFF leaves the app
# building exactly as before, with Utilities/inference compiled as a no-op stub
# (IsLoaded() == false) so neural features silently disable. Turning it ON and
# pointing it at an ORT install with the platform EP (CoreML on macOS -> ANE,
# DirectML on Windows) defines WINNOW_HAVE_ORT and links/bundles the runtime.
# See notes/Documentation.md "Model Inference".
# =============================================================================
option(WINNOW_ENABLE_ORT "Link ONNX Runtime for neural inference (raw denoise, ...)" OFF)
# Release presets REQUIRE it: a missing runtime only warned, and v3_beta5 shipped on
# macOS with raw denoise greyed out ("Not available in this build"). ON turns the
# not-found warnings below into a failed configure.
option(WINNOW_REQUIRE_ORT "Fail the configure if WINNOW_ENABLE_ORT cannot find ORT" OFF)
if(WINNOW_REQUIRE_ORT)
    set(WINNOW_ORT_MISSING FATAL_ERROR)
else()
    set(WINNOW_ORT_MISSING WARNING)
endif()

# =============================================================================
# macOS dependencies + bundle resources
# =============================================================================
if(APPLE)
    set(HOMEBREW_PREFIX "/opt/homebrew" CACHE PATH "Homebrew prefix")

    # System frameworks
    target_link_libraries(Winnow PRIVATE
        "-framework ApplicationServices"
        "-framework AppKit"
        "-framework CoreFoundation"
        "-framework Foundation"
        "-framework ImageIO"
        "-framework CoreGraphics"
        "-framework CoreImage"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework QuickLookThumbnailing"
        "-framework NetFS"
    )

    # Self-built STATIC deps (OpenCV, libtiff, libjpeg-turbo, libjxl) instead of Homebrew,
    # for BOTH release presets. Homebrew builds every bottle for the HOST macOS and dyld
    # refuses a newer-built library, so v3_beta5's Apple Silicon app (~140 Homebrew dylibs
    # built for macOS 26-27) started on nothing older than 27; Homebrew is also arm64-only
    # here. The prefix is produced by packaging/macos/build_mac_deps.sh <arch> (deployment
    # target 13.4). Static, so the bundle carries no OpenCV/tiff/jpeg/jxl dylibs -- only
    # Qt's frameworks and ONNX Runtime. Dev builds (empty prefix) keep using Homebrew.
    set(WINNOW_MAC_DEPS_PREFIX "" CACHE PATH
        "Prefix of self-built static OpenCV/libtiff/libjpeg-turbo (empty = Homebrew)")
    if(WINNOW_MAC_DEPS_PREFIX)
    set(OPENCV_PREFIX "${WINNOW_MAC_DEPS_PREFIX}")
    if(NOT EXISTS "${OPENCV_PREFIX}/include/opencv4/opencv2/core.hpp")
        message(FATAL_ERROR "OpenCV not found at ${OPENCV_PREFIX} "
            "(run packaging/macos/build_mac_deps.sh <arch>)")
    endif()
    set(WINNOW_OPENCV_PREFIX "${OPENCV_PREFIX}" CACHE INTERNAL "OpenCV prefix for tests")
    message(STATUS "OpenCV prefix (static deps): ${OPENCV_PREFIX}")
    # ld64 resolves across all archives regardless of order, so a glob is safe.
    file(GLOB _winnow_static_deps
        "${WINNOW_MAC_DEPS_PREFIX}/lib/libopencv_*.a"
        "${WINNOW_MAC_DEPS_PREFIX}/lib/opencv4/3rdparty/*.a")
    target_link_libraries(Winnow PRIVATE
        ${_winnow_static_deps}
        ${WINNOW_MAC_DEPS_PREFIX}/lib/libtiff.a
        ${WINNOW_MAC_DEPS_PREFIX}/lib/libturbojpeg.a
        ${WINNOW_MAC_DEPS_PREFIX}/lib/libjpeg.a)
    # The tests link OpenCV too, and a static OpenCV is its 3rdparty archives as well.
    set(WINNOW_MAC_STATIC_LIBS ${_winnow_static_deps}
        ${WINNOW_MAC_DEPS_PREFIX}/lib/libtiff.a
        ${WINNOW_MAC_DEPS_PREFIX}/lib/libturbojpeg.a
        ${WINNOW_MAC_DEPS_PREFIX}/lib/libjpeg.a
        CACHE INTERNAL "Static OpenCV + deps for the tests")
    target_include_directories(Winnow PRIVATE
        ${OPENCV_PREFIX}/include/opencv4
        ${WINNOW_MAC_DEPS_PREFIX}/include)
    else()
    set(WINNOW_MAC_STATIC_LIBS "" CACHE INTERNAL "Static OpenCV + deps for the tests")
    # OpenCV (Homebrew). Linked directly to avoid OpenCV's CMake config pulling
    # in transitive deps like -framework AGL (Apple's removed OpenGL framework).
    # Mirrors the explicit LIBS approach in winnow64.pro.
    # Version-AGNOSTIC names (libopencv_core.dylib -> current) so a Homebrew opencv bump
    # (e.g. 4.11 -> 4.14) doesn't need a CMake edit and can't strand a hardcoded soname.
    #
    # PREFER THE KEG-ONLY opencv@4 FORMULA. Homebrew's plain `opencv` is now OpenCV 5, and
    # an already-installed 4.x keg is built against whatever protobuf/abseil were current
    # THEN -- so a later brew upgrade (installing onnxruntime pulls protobuf 35 + abseil
    # 2608) unlinks the versioned dylibs opencv_dnn hardcodes and the app dies at launch
    # with "Library not loaded: libprotobuf.29.3.0.dylib". opencv@4 tracks the CURRENT
    # protobuf/abseil -- the same ones onnxruntime links -- so the two coexist. Being
    # keg-only it is NOT in ${HOMEBREW_PREFIX}/lib, hence the explicit prefix below.
    # Falls back to plain `opencv` when opencv@4 is absent (a machine still on 4.x).
    # Probe the CELLAR, not opt/opencv@4: "opencv@4" is also a legacy ALIAS of the plain
    # opencv formula, so that symlink can exist and point straight back at the OpenCV 5 (or
    # stale 4.x) keg -- its presence proves nothing. Only Cellar/opencv@4 means the real
    # keg-only formula is installed, and opt/opencv@4 then points at it.
    if(EXISTS "${HOMEBREW_PREFIX}/Cellar/opencv@4")
        set(OPENCV_PREFIX "${HOMEBREW_PREFIX}/opt/opencv@4")
    else()
        set(OPENCV_PREFIX "${HOMEBREW_PREFIX}/opt/opencv")
    endif()
    # Fail HERE, not 500 files into the build with "'opencv2/core.hpp' file not found":
    # nothing else in the configure touches OpenCV, so an absent/renamed keg sails through
    # and surfaces as a missing header in the first .cpp that includes it.
    if(NOT EXISTS "${OPENCV_PREFIX}/include/opencv4/opencv2/core.hpp")
        message(FATAL_ERROR
            "OpenCV not found at ${OPENCV_PREFIX}.\n"
            "Install the keg-only OpenCV 4 formula:  brew install opencv@4\n"
            "(Homebrew's plain `opencv` formula is now OpenCV 5 -- see the notes above.)")
    endif()
    set(WINNOW_OPENCV_PREFIX "${OPENCV_PREFIX}" CACHE INTERNAL "OpenCV prefix for tests")
    message(STATUS "OpenCV prefix: ${OPENCV_PREFIX}")
    target_link_directories(Winnow PRIVATE ${OPENCV_PREFIX}/lib)
    target_link_libraries(Winnow PRIVATE
        opencv_core
        opencv_imgproc
        opencv_imgcodecs
        opencv_video
        opencv_dnn
        opencv_photo        # cv::seamlessClone (LamaFill Poisson heal correction)
        opencv_features2d   # cv::SIFT (Tools > Merge > Panorama features)
        opencv_flann        # features2d's dependency
    )
    target_include_directories(Winnow PRIVATE
        ${OPENCV_PREFIX}/include/opencv4)

    # libtiff (Homebrew keg-only)
    find_library(TIFF_LIB tiff
        PATHS ${HOMEBREW_PREFIX}/opt/libtiff/lib NO_DEFAULT_PATH REQUIRED)
    target_link_libraries(Winnow PRIVATE ${TIFF_LIB})
    target_include_directories(Winnow PRIVATE
        ${HOMEBREW_PREFIX}/opt/libtiff/include)

    # libjpeg-turbo (Homebrew keg-only)
    find_library(TURBOJPEG_LIB turbojpeg
        PATHS ${HOMEBREW_PREFIX}/opt/jpeg-turbo/lib NO_DEFAULT_PATH REQUIRED)
    target_link_libraries(Winnow PRIVATE ${TURBOJPEG_LIB})
    target_include_directories(Winnow PRIVATE
        ${HOMEBREW_PREFIX}/opt/jpeg-turbo/include)
    endif()

    # zlib (system)
    find_package(ZLIB REQUIRED)
    target_link_libraries(Winnow PRIVATE ZLIB::ZLIB)

    # libjxl: JPEG XL tiles in DNG 1.7 (Lightroom pano/HDR merges). Optional -- without
    # it those DNGs show their embedded preview via ImageIO. Homebrew `jpeg-xl`, or a
    # static libjxl.a (+ brotli, hwy) in WINNOW_MAC_DEPS_PREFIX for the release builds.
    # The prefix branches search afresh on every configure: a build dir first configured
    # against Homebrew has the Homebrew paths cached, and find_* never searches again
    # while its variable is set -- the static prefix would be silently ignored.
    if(WINNOW_MAC_DEPS_PREFIX)
        foreach(_v JXL_INCLUDE_DIR JXL_LIB _jxl_dep_jxl_cms _jxl_dep_hwy
                   _jxl_dep_brotlienc _jxl_dep_brotlidec _jxl_dep_brotlicommon ORT_INCLUDE_DIR ORT_LIB)
            unset(${_v} CACHE)
        endforeach()
        find_path(JXL_INCLUDE_DIR jxl/decode.h
            PATHS ${WINNOW_MAC_DEPS_PREFIX}/include NO_DEFAULT_PATH)
        find_library(JXL_LIB NAMES libjxl.a
            PATHS ${WINNOW_MAC_DEPS_PREFIX}/lib NO_DEFAULT_PATH)
        set(_jxl_extra_libs)
        # brotlienc: the JPEG XL export encoder (Jxl::Encode) pulls it in
        foreach(_l jxl_cms hwy brotlienc brotlidec brotlicommon)
            find_library(_jxl_dep_${_l} NAMES lib${_l}.a
                PATHS ${WINNOW_MAC_DEPS_PREFIX}/lib NO_DEFAULT_PATH)
            if(_jxl_dep_${_l})
                list(APPEND _jxl_extra_libs ${_jxl_dep_${_l}})
            endif()
        endforeach()
    else()
        find_path(JXL_INCLUDE_DIR jxl/decode.h
            PATHS ${HOMEBREW_PREFIX}/opt/jpeg-xl/include NO_DEFAULT_PATH)
        find_library(JXL_LIB jxl
            PATHS ${HOMEBREW_PREFIX}/opt/jpeg-xl/lib NO_DEFAULT_PATH)
        set(_jxl_extra_libs)
    endif()
    if(JXL_INCLUDE_DIR AND JXL_LIB)
        target_link_libraries(Winnow PRIVATE ${JXL_LIB} ${_jxl_extra_libs})
        target_include_directories(Winnow PRIVATE ${JXL_INCLUDE_DIR})
        target_compile_definitions(Winnow PRIVATE WINNOW_HAVE_JXL)
        message(STATUS "libjxl enabled (macOS): ${JXL_LIB}")
    else()
        message(WARNING "libjxl not found (brew install jpeg-xl, or build_mac_deps.sh "
                        "<arch> jxl): JPEG XL DNGs will "
                        "show their embedded preview only.")
    endif()

    # ONNX Runtime (Homebrew `onnxruntime`, built with the CoreML EP -> ANE). The
    # CoreML provider header ships in the same include dir. Opt-in via WINNOW_ENABLE_ORT.
    # The release builds take Microsoft's prebuilt dylib from the static-deps prefix
    # instead (Homebrew's is built for the host macOS; see build_mac_deps.sh).
    if(WINNOW_ENABLE_ORT AND WINNOW_MAC_DEPS_PREFIX)
        find_path(ORT_INCLUDE_DIR onnxruntime_cxx_api.h
            PATHS ${WINNOW_MAC_DEPS_PREFIX}/include/onnxruntime NO_DEFAULT_PATH)
        find_library(ORT_LIB onnxruntime
            PATHS ${WINNOW_MAC_DEPS_PREFIX}/lib NO_DEFAULT_PATH)
    elseif(WINNOW_ENABLE_ORT)
        find_path(ORT_INCLUDE_DIR onnxruntime_cxx_api.h
            PATHS ${HOMEBREW_PREFIX}/include/onnxruntime
                  ${HOMEBREW_PREFIX}/opt/onnxruntime/include)
        find_library(ORT_LIB onnxruntime
            PATHS ${HOMEBREW_PREFIX}/lib ${HOMEBREW_PREFIX}/opt/onnxruntime/lib)
    endif()
    if(WINNOW_ENABLE_ORT)
        if(ORT_INCLUDE_DIR AND ORT_LIB)
            target_include_directories(Winnow PRIVATE ${ORT_INCLUDE_DIR})
            target_link_libraries(Winnow PRIVATE ${ORT_LIB})
            target_compile_definitions(Winnow PRIVATE WINNOW_HAVE_ORT)
            message(STATUS "ONNX Runtime enabled (macOS/CoreML): ${ORT_LIB}")
        else()
            message(${WINNOW_ORT_MISSING} "WINNOW_ENABLE_ORT is ON but onnxruntime was not found "
                            "(brew install onnxruntime; release builds: "
                            "build_mac_deps.sh <arch> ort); "
                            "neural inference stays disabled.")
        endif()
    endif()

    # ---- Bundle settings ----
    set_target_properties(Winnow PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME           "Winnow"
        MACOSX_BUNDLE_GUI_IDENTIFIER        "com.winnow.Winnow"
        MACOSX_BUNDLE_ICON_FILE             "winnow.icns"
        # Version from project(VERSION ...) so the bundle Info.plist no longer
        # defaults to 1.0. The deploy script reads CFBundleShortVersionString
        # back from the built bundle to name the DMG/archive.
        MACOSX_BUNDLE_SHORT_VERSION_STRING  "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION        "${PROJECT_VERSION}"
    )

    # App icon -> Contents/Resources/winnow.icns
    target_sources(Winnow PRIVATE images/winnow.icns)
    set_source_files_properties(images/winnow.icns PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources")

    # ---- Bundle data: copy ReleaseExtras into the .app ----
    # Mirrors QMAKE_BUNDLE_DATA in the .pro.
    function(winnow_bundle_tree src_dir dest_subdir)
        file(GLOB_RECURSE _files
            RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
            "${src_dir}/*")
        foreach(f IN LISTS _files)
            # Strip the leading "ReleaseExtras/" so the layout under
            # MacOS/ matches the .pro's behaviour.
            file(RELATIVE_PATH rel "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseExtras" "${CMAKE_CURRENT_SOURCE_DIR}/${f}")
            get_filename_component(rel_dir "${rel}" DIRECTORY)
            target_sources(Winnow PRIVATE "${f}")
            set_source_files_properties("${f}" PROPERTIES
                MACOSX_PACKAGE_LOCATION "MacOS/${rel_dir}"
                HEADER_FILE_ONLY TRUE
                SKIP_AUTOGEN TRUE)
        endforeach()
        # Keep these bundle files under one IDE tree node instead of letting
        # CMake scatter them into "Resources"/"Header Files" by file extension.
        # Display-only; mirrors the `notes` source_group above.
        source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/${src_dir}
            PREFIX "${src_dir}" FILES ${_files})
    endfunction()

    winnow_bundle_tree("ReleaseExtras/ExifTool" "ExifTool")

    # The exiftool_wrapper shell script lives one level up from the ExifTool tree
    # (ReleaseExtras/exiftool_wrapper), so winnow_bundle_tree's recursive glob of
    # ReleaseExtras/ExifTool/* misses it. Bundle it explicitly into Contents/MacOS/
    # next to the ExifTool/ dir it execs — that is the path ExifTool::ExifTool()
    # launches (applicationDirPath()/exiftool_wrapper).
    target_sources(Winnow PRIVATE ReleaseExtras/exiftool_wrapper)
    set_source_files_properties(ReleaseExtras/exiftool_wrapper PROPERTIES
        MACOSX_PACKAGE_LOCATION "MacOS"
        HEADER_FILE_ONLY TRUE
        SKIP_AUTOGEN TRUE)

    # Winnets are no longer bundled from a hand-committed tree. The master
    # droplet + a version-correct QtCore are staged fresh into the bundle by the
    # Winnet target's POST_BUILD step below (search "Winnet — the Embellish").

    # ONNX models bundled into the .app (Contents/MacOS). ONLY the two small ones ship
    # inside the app: focus_point_model.onnx loads eagerly in ImageView's constructor
    # (an on-demand model there would mean a download prompt at launch) and pmrid.onnx is
    # 4 MB. The other eight -- u2net, skyseg, sky_segformer, depth_anything, migan, lama,
    # sam2_encoder, sam2_decoder, ~1 GB together -- are DOWNLOADED ON DEMAND from
    # https://winnow.ca/winnow/models/ the first time a feature needs one. See
    # Utilities/modelstore.h, and tools/gen_model_catalog.sh for the release step.
    foreach(_m focus_point_model pmrid)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseExtras/${_m}.onnx")
            target_sources(Winnow PRIVATE ReleaseExtras/${_m}.onnx)
            set_source_files_properties(ReleaseExtras/${_m}.onnx PROPERTIES
                MACOSX_PACKAGE_LOCATION "MacOS"
                HEADER_FILE_ONLY TRUE
                SKIP_AUTOGEN TRUE)
        else()
            message(FATAL_ERROR "ReleaseExtras/${_m}.onnx is missing -- it is a BUNDLED "
                                "model and must ship inside the app.")
        endif()
    endforeach()
endif()

# =============================================================================
# Winnet — the Embellish droplet "master"
#   A tiny Qt Core-only forwarder (tools/Winnet/main.cpp). Winnow's
#   syncWinnets() copies & renames it once per Embellish template into
#   <AppData>/Winnow/Winnets/. Exporting images onto a copy (e.g. a Lightroom
#   export action) runs it; it relaunches Winnow with the template name (from
#   its own filename) plus the image paths.
#
#   Built here as a second target so it ALWAYS links the same Qt as Winnow. The
#   droplets load a shared QtCore from a sibling Frameworks/ via rpath; if that
#   QtCore is older than the Qt the droplet was built with, it crashes in dyld
#   before main() runs. A hand-committed 6.4.0 QtCore caused exactly that, which
#   is why the master + a version-correct QtCore are now staged at build time.
# =============================================================================
add_executable(Winnet tools/Winnet/main.cpp)
target_link_libraries(Winnet PRIVATE Qt6::Core)
# Building Winnow always builds (and so re-stages) Winnet. This also covers
# "build/run just Winnow" in the IDE. The staging itself hangs off Winnet's own
# POST_BUILD (below) so that editing only tools/Winnet/main.cpp re-stages too —
# a custom command on Winnow would be skipped when Winnow doesn't relink.
add_dependencies(Winnow Winnet)

if(APPLE)
    # Bare Mach-O (no .app bundle) that finds QtCore in a sibling Frameworks/.
    # This rpath resolves both inside the Winnow bundle's MacOS/Winnets/ and in
    # <AppData>/Winnow/Winnets/ once syncWinnets() copies the droplet there.
    set_target_properties(Winnet PROPERTIES
        MACOSX_BUNDLE OFF
        INSTALL_RPATH "@executable_path/Frameworks"
        BUILD_WITH_INSTALL_RPATH TRUE)

    # Locate the active Qt's QtCore.framework (the same Qt that links Winnow).
    get_target_property(_winnow_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_winnow_qt_bin  "${_winnow_qmake}" DIRECTORY)
    get_filename_component(_winnow_qt_root "${_winnow_qt_bin}" DIRECTORY)
    set(_winnow_qt_core_fw "${_winnow_qt_root}/lib/QtCore.framework")

    # Homebrew's /opt/homebrew/lib/QtCore.framework is a keg-link farm: its
    # Headers/QtCore/Resources entries are symlinks to ../../Cellar/..., which
    # dangle once copied into the bundle. That yields a malformed framework that
    # codesign rejects ("bundle format unrecognized"), which in turn blocks
    # signing Winnow.app at all. Resolve the real (self-relative) framework and
    # copy that instead.
    file(REAL_PATH "${_winnow_qt_core_fw}/QtCore" _winnow_qt_core_bin)
    get_filename_component(_winnow_fw_real "${_winnow_qt_core_bin}" DIRECTORY)
    get_filename_component(_winnow_fw_real "${_winnow_fw_real}" DIRECTORY)
    get_filename_component(_winnow_fw_real "${_winnow_fw_real}" DIRECTORY)
    if(_winnow_fw_real MATCHES "QtCore\\.framework$")
        set(_winnow_qt_core_fw "${_winnow_fw_real}")
    endif()

    # Stage the master droplet + a version-correct QtCore into the Winnow app
    # bundle at Contents/MacOS/Winnets/ — where applicationDirPath()/Winnets/...
    # resolves at runtime and where syncWinnets() copies from. Attached to Winnet
    # (not Winnow) so it re-stages whenever Winnet recompiles. make_directory
    # creates the path even on a clean build where Winnet (a Winnow dependency)
    # links before Winnow assembles the bundle; Winnow's later relink writes
    # MacOS/Winnow without disturbing MacOS/Winnets/. The QtCore copy only runs
    # when its binary differs, so incremental builds stay cheap.
    set(_winnets_dst "$<TARGET_BUNDLE_CONTENT_DIR:Winnow>/MacOS/Winnets")
    add_custom_command(TARGET Winnet POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_winnets_dst}/Frameworks"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:Winnet>" "${_winnets_dst}/Winnet"
        COMMAND sh -c "cmp -s '${_winnow_qt_core_fw}/Versions/A/QtCore' '${_winnets_dst}/Frameworks/QtCore.framework/Versions/A/QtCore' || { rm -rf '${_winnets_dst}/Frameworks/QtCore.framework' && cp -R '${_winnow_qt_core_fw}' '${_winnets_dst}/Frameworks/QtCore.framework'; }"
        COMMENT "Staging Winnet master + QtCore into Winnow.app/Contents/MacOS/Winnets"
        VERBATIM)
endif()

# =============================================================================
# Windows dependencies (mirrors the win32 block in the .pro)
# =============================================================================
if(WIN32)
    set(LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/Lib)

    # OpenCV (combined "world" build, same lib for Debug and Release)
    target_link_libraries(Winnow PRIVATE
        ${LIB_DIR}/opencv/windows/build/x64/vc16/lib/opencv_world4110.lib)
    target_include_directories(Winnow PRIVATE
        ${LIB_DIR}/opencv/windows/build/include)

    # Per-config dependencies (Debug vs Release paths)
    target_link_libraries(Winnow PRIVATE
        $<IF:$<CONFIG:Debug>,
            ${LIB_DIR}/libde265/debug/libde265.lib,
            ${LIB_DIR}/libde265/release/libde265.lib>
        $<IF:$<CONFIG:Debug>,
            ${LIB_DIR}/zlib/build/Debug/zlib.lib,
            ${LIB_DIR}/zlib/build/Release/zlib.lib>
        $<IF:$<CONFIG:Debug>,
            ${LIB_DIR}/libheif/debug/libheif.lib,
            ${LIB_DIR}/libheif/release/libheif.lib>
        # libtiff ships a single Release import lib (stable C ABI, used for
        # both configs — mirrors zlib).
        ${LIB_DIR}/libtiff/lib/tiff.lib
    )

    target_include_directories(Winnow PRIVATE
        ${LIB_DIR}/libde265/include
        ${LIB_DIR}/zlib
        ${LIB_DIR}/zlib/build
        ${LIB_DIR}/libheif/include
        ${LIB_DIR}/libtiff/include
    )

    # libjxl (JPEG XL tiles in DNG 1.7). The upstream release build (jxl-x64-windows.zip,
    # dynamic: the static one uses the static CRT), vendored under Lib/libjxl -- one
    # Release import lib for both configs, a C ABI like tiff/zlib. DLLs deployed below.
    if(EXISTS ${LIB_DIR}/libjxl/lib/jxl.lib)
        target_link_libraries(Winnow PRIVATE ${LIB_DIR}/libjxl/lib/jxl.lib)
        target_include_directories(Winnow PRIVATE ${LIB_DIR}/libjxl/include)
        target_compile_definitions(Winnow PRIVATE WINNOW_HAVE_JXL)
        message(STATUS "libjxl enabled (Windows): ${LIB_DIR}/libjxl")
    else()
        message(WARNING "Lib/libjxl missing: JPEG XL DNGs will show their embedded "
                        "JPEG only.")
    endif()

    # ONNX Runtime (vendored DirectML build under Lib/onnxruntime/windows). Opt-in via
    # WINNOW_ENABLE_ORT. Runtime DLLs (onnxruntime.dll, DirectML.dll,
    # onnxruntime_providers_shared.dll) are deployed next to Winnow.exe below.
    if(WINNOW_ENABLE_ORT)
        set(ORT_DIR ${LIB_DIR}/onnxruntime/windows)
        if(EXISTS ${ORT_DIR}/lib/onnxruntime.lib)
            target_include_directories(Winnow PRIVATE ${ORT_DIR}/include)
            target_link_libraries(Winnow PRIVATE ${ORT_DIR}/lib/onnxruntime.lib)
            target_compile_definitions(Winnow PRIVATE WINNOW_HAVE_ORT)
            message(STATUS "ONNX Runtime enabled (Windows/DirectML): ${ORT_DIR}")
        else()
            message(${WINNOW_ORT_MISSING} "WINNOW_ENABLE_ORT is ON but ${ORT_DIR}/lib/onnxruntime.lib "
                            "was not found; neural inference stays disabled.")
        endif()
    endif()

    # App icon (+ version info) for Winnow.exe and Winnet.exe. A bare .ico in
    # target_sources is ignored by MSVC; the icon must come from a .rc compiled
    # by rc and linked in. The icon path is baked into the .rc at configure time
    # (absolute, backslash-escaped for the rc C-string) so it resolves regardless
    # of the build/working dir and needs no hardcoded machine-specific path.
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/images/winnow.ico" _winnow_ico_native)
    string(REPLACE "\\" "\\\\" WINNOW_ICON_PATH "${_winnow_ico_native}")

    # Map the project version (single source of truth, project(Winnow VERSION ...))
    # into the resource's 4-part FILEVERSION/PRODUCTVERSION. project(VERSION 2.05)
    # leaves PATCH/TWEAK empty and MINOR may carry a leading zero, so default the
    # missing parts to 0 and normalise each to a plain integer for the rc fields.
    # The string FileVersion/ProductVersion use the full @PROJECT_VERSION@ ("2.05").
    set(WINNOW_VER_MAJOR "${PROJECT_VERSION_MAJOR}")
    set(WINNOW_VER_MINOR "${PROJECT_VERSION_MINOR}")
    set(WINNOW_VER_PATCH "${PROJECT_VERSION_PATCH}")
    set(WINNOW_VER_TWEAK "${PROJECT_VERSION_TWEAK}")
    foreach(_part MAJOR MINOR PATCH TWEAK)
        if(NOT WINNOW_VER_${_part} MATCHES "^[0-9]+$")
            set(WINNOW_VER_${_part} 0)
        else()
            math(EXPR WINNOW_VER_${_part} "${WINNOW_VER_${_part}}")
        endif()
    endforeach()

    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/Winnow_resource.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/Winnow_resource.rc" @ONLY)
    target_sources(Winnow PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Winnow_resource.rc")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/tools/Winnet/Winnet_resource.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/Winnet_resource.rc" @ONLY)
    target_sources(Winnet PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Winnet_resource.rc")

    # Build the runnable app into a dedicated, clean subdir (build/<preset>/app)
    # instead of the build root. Under the single-config Ninja generator the exe
    # would otherwise land amongst CMake internals (CMakeCache.txt, *.ninja, the
    # test executables), which the Inno installer (packaging/windows/winnow.iss)
    # would then package wholesale. Isolating it gives deploy.ps1 / winnow.iss a
    # clean tree to ship, while Qt Creator's "Run" still finds everything because
    # the POST_BUILD steps below deploy next to the exe (TARGET_FILE_DIR:Winnow).
    set_target_properties(Winnow PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

    # -------------------------------------------------------------------------
    # Deployment (mirrors the manual Windows steps in notes/DeployInstall.txt).
    # Assemble a runnable, standalone layout next to Winnow.exe in the build
    # output so the app — and Qt Creator's "Run" — find everything they resolve
    # via applicationDirPath(): the ONNX model, ExifTool (et.exe), the Winnet
    # droplet master (Winnet.exe), the third-party runtime DLLs, and the Qt
    # runtime. Runs after each build of Winnow; copy_if_different keeps it cheap.
    # -------------------------------------------------------------------------
    set(_winnow_out "$<TARGET_FILE_DIR:Winnow>")

    # Qt runtime + plugins (windeployqt auto-detects debug/release from the exe).
    get_target_property(_winnow_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_winnow_qt_bin "${_winnow_qmake}" DIRECTORY)
    find_program(WINNOW_WINDEPLOYQT windeployqt HINTS "${_winnow_qt_bin}")
    if(WINNOW_WINDEPLOYQT)
        add_custom_command(TARGET Winnow POST_BUILD
            COMMAND "${WINNOW_WINDEPLOYQT}" --no-translations --verbose 0 "$<TARGET_FILE:Winnow>"
            COMMENT "windeployqt: deploying Qt runtime + plugins"
            VERBATIM)
    else()
        message(WARNING "windeployqt not found near ${_winnow_qt_bin}; Qt DLLs will not be auto-deployed.")
    endif()

    # Third-party runtime DLLs. OpenCV links the release world lib for both
    # configs, so its release DLL is always used; libde265/libheif are per-config;
    # tiff/zlib ship release-only (used for both — stable C ABIs).
    add_custom_command(TARGET Winnow POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LIB_DIR}/opencv/windows/build/x64/vc16/bin/opencv_world4110.dll"
            "$<IF:$<CONFIG:Debug>,${LIB_DIR}/libde265/debug/libde265.dll,${LIB_DIR}/libde265/release/libde265.dll>"
            "$<IF:$<CONFIG:Debug>,${LIB_DIR}/libheif/debug/libheif.dll,${LIB_DIR}/libheif/release/libheif.dll>"
            "${LIB_DIR}/libtiff/bin/tiff.dll"
            "${LIB_DIR}/zlib/build/Release/zlib.dll"
            "${_winnow_out}"
        COMMENT "Deploying third-party runtime DLLs"
        VERBATIM)

    if(EXISTS ${LIB_DIR}/libjxl/lib/jxl.lib)
        add_custom_command(TARGET Winnow POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${LIB_DIR}/libjxl/bin/jxl.dll"
                "${LIB_DIR}/libjxl/bin/jxl_cms.dll"
                "${LIB_DIR}/libjxl/bin/brotlidec.dll"
                "${LIB_DIR}/libjxl/bin/brotlienc.dll"
                "${LIB_DIR}/libjxl/bin/brotlicommon.dll"
                "${_winnow_out}"
            COMMENT "Deploying libjxl DLLs"
            VERBATIM)
    endif()

    # ONNX Runtime DirectML runtime DLLs (only when the runtime is enabled + vendored).
    if(WINNOW_ENABLE_ORT AND EXISTS ${LIB_DIR}/onnxruntime/windows/lib/onnxruntime.dll)
        add_custom_command(TARGET Winnow POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${LIB_DIR}/onnxruntime/windows/lib/onnxruntime.dll"
                "${LIB_DIR}/onnxruntime/windows/lib/onnxruntime_providers_shared.dll"
                "${LIB_DIR}/onnxruntime/windows/lib/DirectML.dll"
                "${_winnow_out}"
            COMMENT "Deploying ONNX Runtime (DirectML) DLLs"
            VERBATIM)
    endif()

    # ONNX models: only the two BUNDLED ones are deployed next to Winnow.exe. The other
    # seven are downloaded on demand at runtime -- see the macOS block above and
    # Utilities/modelstore.h. (This also fixes a long-standing gap: migan/lama were never
    # deployed on Windows at all, so spot heal could not work there.)
    foreach(_m focus_point_model pmrid)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseExtras/${_m}.onnx")
            add_custom_command(TARGET Winnow POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseExtras/${_m}.onnx" "${_winnow_out}"
                COMMENT "Deploying ${_m}.onnx"
                VERBATIM)
        else()
            message(FATAL_ERROR "ReleaseExtras/${_m}.onnx is missing -- it is a BUNDLED "
                                "model and must ship beside Winnow.exe.")
        endif()
    endforeach()

    # ExifTool (et.exe) is not in git; it lives in release/. Warn rather than
    # fail the build if absent.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/release/et.exe")
        add_custom_command(TARGET Winnow POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/release/et.exe" "${_winnow_out}"
            COMMENT "Deploying et.exe"
            VERBATIM)
    else()
        message(WARNING "Deploy: release/et.exe not found; it will be missing next to Winnow.exe.")
    endif()

    # Winnet.exe is now built from the Winnet target (above) instead of a
    # prebuilt copy, so it always matches the Qt that Winnow links. syncWinnets()
    # copies it (and Qt6Core.dll) into <AppData>/Winnow/Winnets/ per template.
    add_custom_command(TARGET Winnow POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:Winnet>" "${_winnow_out}"
        COMMENT "Deploying Winnet.exe (built target)"
        VERBATIM)
endif()

# =============================================================================
# Linux dependencies (distro packages; developed on Ubuntu 26.04 arm64)
#   apt: qt6-base-dev qt6-multimedia-dev qt6-svg-dev libopencv-dev libtiff-dev
#        zlib1g-dev libjxl-dev pkg-config libonnxruntime-dev (only with WINNOW_ENABLE_ORT) libimage-exiftool-perl
#   As on Windows, libtiff backs Tiff (tiff.cpp); the Mac-only LibTiff/jpegturbo
#   fast-path sources are not compiled.
#   Like Windows, the exe lands in <build>/app with its bundled models beside it,
#   which is where applicationDirPath() looks for them.
# =============================================================================
if(UNIX AND NOT APPLE)
    find_package(OpenCV 4 REQUIRED COMPONENTS
        core imgproc imgcodecs video dnn photo features2d flann)
    set(WINNOW_OPENCV_PREFIX "${OpenCV_INSTALL_PATH}"
        CACHE INTERNAL "OpenCV prefix for tests")
    target_link_libraries(Winnow PRIVATE ${OpenCV_LIBS})
    target_include_directories(Winnow PRIVATE ${OpenCV_INCLUDE_DIRS})

    find_package(ZLIB REQUIRED)
    find_package(TIFF REQUIRED)
    target_link_libraries(Winnow PRIVATE ZLIB::ZLIB TIFF::TIFF)

    # libjxl (apt libjxl-dev): JPEG XL tiles in DNG 1.7. Optional, as on the other
    # platforms -- without it those DNGs show their embedded JPEG only.
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(JXL QUIET IMPORTED_TARGET libjxl)
    endif()
    if(JXL_FOUND)
        target_link_libraries(Winnow PRIVATE PkgConfig::JXL)
        target_compile_definitions(Winnow PRIVATE WINNOW_HAVE_JXL)
        message(STATUS "libjxl enabled (Linux): ${JXL_VERSION}")
    else()
        message(WARNING "libjxl not found (apt install libjxl-dev): JPEG XL DNGs will "
                        "show their embedded JPEG only.")
    endif()

    if(WINNOW_ENABLE_ORT)
        find_package(onnxruntime CONFIG)
        if(onnxruntime_FOUND)
            target_link_libraries(Winnow PRIVATE onnxruntime::onnxruntime)
            target_compile_definitions(Winnow PRIVATE WINNOW_HAVE_ORT)
            message(STATUS "ONNX Runtime enabled (Linux/CPU)")
        else()
            message(${WINNOW_ORT_MISSING} "WINNOW_ENABLE_ORT is ON but onnxruntime was not found "
                            "(apt install libonnxruntime-dev); "
                            "neural inference stays disabled.")
        endif()
    endif()

    set_target_properties(Winnow Winnet PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app")

    foreach(_m focus_point_model pmrid)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseExtras/${_m}.onnx")
            add_custom_command(TARGET Winnow POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseExtras/${_m}.onnx"
                    "$<TARGET_FILE_DIR:Winnow>"
                COMMENT "Deploying ${_m}.onnx"
                VERBATIM)
        else()
            message(FATAL_ERROR "ReleaseExtras/${_m}.onnx is missing -- it is a BUNDLED "
                                "model and must ship beside the Winnow executable.")
        endif()
    endforeach()
endif()

# =============================================================================
# macOS: stable dev signature — stops the repeated "Winnow would like to access
# your Documents/Desktop/Pictures/iCloud" prompts after every recompile.
#   The linker ad-hoc-signs the bundle, so its designated requirement is a plain
#   cdhash of the binary. Every recompile changes that hash, TCC therefore sees
#   an app it has never met, and every granted folder is asked for again. Signing
#   with a real certificate makes the requirement "this bundle id, this team",
#   which is identical across rebuilds, so the grants stick.
#   Signed WITHOUT the hardened runtime and WITH get-task-allow, so debugging is
#   unaffected; release signing stays with packaging/macos/deploy.command.
#   Set -DWINNOW_DEV_CODESIGN_IDENTITY="" to turn this off (or "-" for ad-hoc).
# =============================================================================
if(APPLE)
    set(WINNOW_DEV_CODESIGN_IDENTITY "Developer ID Application: Robert Hill (2663CS489R)"
        CACHE STRING "codesign identity for local dev builds; empty = do not sign")

    if(WINNOW_DEV_CODESIGN_IDENTITY)
        # find-identity, not find-certificate: only the former requires a usable
        # PRIVATE KEY. A machine that imported the .cer alone would pass a
        # certificate check and then fail every build at codesign.
        execute_process(
            COMMAND security find-identity -v -p codesigning
            OUTPUT_VARIABLE _winnow_identities
            ERROR_QUIET)
        string(FIND "${_winnow_identities}" "${WINNOW_DEV_CODESIGN_IDENTITY}"
               _winnow_identity_pos)
        if(_winnow_identity_pos EQUAL -1)
            message(WARNING
                "Dev codesign identity unusable on this machine: "
                "${WINNOW_DEV_CODESIGN_IDENTITY}\n"
                "  Builds continue, ad-hoc signed, but macOS will re-prompt for "
                "file access after every rebuild.\n"
                "  Fix: import the Developer ID Application identity (.p12, with "
                "its private key) into the login keychain — see packaging/README.md.")
        else()
            # Last POST_BUILD step on Winnow, so everything staged into the
            # bundle (Winnets, ExifTool, models) is in place before the resource
            # seal is computed. --deep is required, not cosmetic: Contents/MacOS
            # holds nested code the build re-copies unsigned each time (the
            # Winnet droplet, exiftool_wrapper), and codesign refuses to seal a
            # bundle whose nested code carries no signature at all.
            set(_winnow_dev_entitlements
                "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/dev-entitlements.plist")
            add_custom_command(TARGET Winnow POST_BUILD
                COMMAND codesign --force --deep
                        --sign "${WINNOW_DEV_CODESIGN_IDENTITY}"
                        --entitlements "${_winnow_dev_entitlements}"
                        "$<TARGET_BUNDLE_DIR:Winnow>"
                COMMENT "Signing Winnow.app with a stable identity (keeps TCC grants)"
                VERBATIM)
        endif()
    endif()
endif()

# =============================================================================
# ThreadSanitizer (TSan) build of the app — opt-in, used by the tsan test layer.
#   Enabled via the mac-tsan preset (-DWINNOW_SANITIZE_THREAD=ON). OFF by default
#   so normal debug/release builds are untouched. Run tests/tsan/run_tsan.sh.
# =============================================================================
option(WINNOW_SANITIZE_THREAD "Build the Winnow app with ThreadSanitizer" OFF)
if(WINNOW_SANITIZE_THREAD)
    target_compile_options(Winnow PRIVATE -fsanitize=thread -fno-omit-frame-pointer -g)
    target_link_options(Winnow PRIVATE -fsanitize=thread)
endif()

# =============================================================================
# AddressSanitizer (ASan + LeakSanitizer) build of the app — opt-in, used by the
# soak test layer (tests/soak/run_soak.sh). Enabled via the mac-asan preset
# (-DWINNOW_SANITIZE_ADDRESS=ON). OFF by default so normal builds are untouched.
#   - ASan catches use-after-free / heap-overflow / double-free live during the
#     run (works regardless of how the process exits).
#   - LSan's leak report only fires on an ORDERLY exit, so the soak drives a real
#     window-close teardown (not std::_Exit) when leak detection is wanted.
# Cannot be combined with WINNOW_SANITIZE_THREAD (the sanitizers are mutually
# exclusive at link time).
# =============================================================================
option(WINNOW_SANITIZE_ADDRESS "Build the Winnow app with AddressSanitizer" OFF)
if(WINNOW_SANITIZE_ADDRESS)
    if(WINNOW_SANITIZE_THREAD)
        message(FATAL_ERROR "WINNOW_SANITIZE_ADDRESS and WINNOW_SANITIZE_THREAD are mutually exclusive.")
    endif()
    target_compile_options(Winnow PRIVATE -fsanitize=address -fno-omit-frame-pointer -g)
    target_link_options(Winnow PRIVATE -fsanitize=address)
endif()

# =============================================================================
# Tests (Qt Test + CTest)
#   Configure as usual, then:
#     ctest --test-dir build/<preset> --output-on-failure
#   Disable with -DWINNOW_BUILD_TESTS=OFF (does not affect the Winnow target).
# =============================================================================
option(WINNOW_BUILD_TESTS "Build the Winnow test suite" ON)
if(WINNOW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
