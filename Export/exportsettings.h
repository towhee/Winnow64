#ifndef EXPORTSETTINGS_H
#define EXPORTSETTINGS_H

#include <QImageWriter>
#include <QSize>
#include <cmath>
#include <QString>
#include <QStringList>
#include <QVector>

#include "ImageFormats/Jxl/jxl.h"

/*
    Everything the export engine needs to turn a rendered QImage into a file on disk:
    where it goes, what it is called, what format it is written in and how big it is.

    ExportSettings is deliberately source-agnostic. It says nothing about WHERE the pixels
    come from -- ImageExporter takes that as a callback -- so the same settings drive a
    Develop export, a plain "Save Preview as" and an embellished one (the embellish field). That is the
    point of the struct: Winnow grew three export loops with three overlapping and
    incompatible sets of options, and this is the one set.

    PERSISTENCE. The whole struct round-trips through QSettings (see ExportPresets), so
    every field name here is a PUBLISHED FORMAT key -- add freely, never rename or rescale
    in place. See Export/exportpresets.h for the versioning contract.
*/

/* Output color space. This is the export layer's PUBLISHED preset key -- kept separate
   from OutputTransform::Space (which does the actual conversion) because Develop must not
   depend on Export and these numbers can never be renumbered.

   ImageExporter::renderSpace() is the one place the two are tied together. The develop
   source RENDERS in the chosen space (OutputTransform) and hands the image over tagged;
   the preview source hands over the browse decode and save() CONVERTS it. Either way the
   embedded profile describes the pixels actually written. */
enum class OutputSpace { sRGB = 0, DisplayP3 = 1, AdobeRGB = 2 };

/*
    One writable output format. The table below is Winnow's CURATED list -- Qt can write
    more (ico, tga, ppm, single-frame gif), but they are not formats anyone should be
    exporting photographs to, and offering them invites bad output.

    Availability is resolved at RUNTIME against QImageWriter::supportedImageFormats(),
    because the plugin set differs by platform and by deployment: HEIC writes on macOS via
    the bundled qmacheif plugin and is simply absent on a stock Windows build. Resolving
    it at runtime means a missing plugin drops the entry from the dialog instead of
    producing a save failure the user cannot act on.
*/
struct ExportFormat {
    QString key;          // QImageWriter format string, also the file extension
    QString label;        // what the dialog shows
    bool    depth16;      // can be written at 16 bits per channel
    bool    hasQuality;   // lossy: a 0..100 quality applies
    bool    hasTiffComp;  // offers the none/LZW compression choice
    bool    hasLossless;  // lossy with a lossless mode (ExportSettings::lossless)
};

namespace ExportFormats {

/* The curated table, in dialog order. Not filtered -- see available(). */
inline QVector<ExportFormat> all()
{
    return {
        { "jpg",  "JPEG",       false, true,  false, false },
        // written by libjxl, not a Qt plugin (ImageExporter::save)
        { "jxl",  "JPEG XL",    true,  true,  false, true  },
        { "png",  "PNG",        true,  false, false, false },
        { "tif",  "TIFF",       true,  false, true,  false },
        { "heic", "HEIC",       false, true,  false, false },
        { "bmp",  "BMP",        false, false, false, false },
    };
}

/* The curated table minus anything this build cannot actually write. */
inline QVector<ExportFormat> available()
{
    QStringList supported;
    const QList<QByteArray> fmts = QImageWriter::supportedImageFormats();
    for (const QByteArray &f : fmts) supported << QString::fromLatin1(f).toLower();

    QVector<ExportFormat> out;
    for (const ExportFormat &f : all()) {
        /* "tif" and "tiff" (and "heic"/"heif") are the same handler under different
           names, so accept either spelling as proof the plugin is present. */
        const bool ok = supported.contains(f.key)
                     || (f.key == "tif"  && supported.contains("tiff"))
                     || (f.key == "heic" && supported.contains("heif"))
                     || (f.key == "jxl"  && Jxl::Available());
        if (ok) out.append(f);
    }
    return out;
}

/* The table entry for key, or a JPEG-shaped fallback if it is not a known format. */
inline ExportFormat find(const QString &key)
{
    for (const ExportFormat &f : all())
        if (f.key == key) return f;
    return { "jpg", "JPEG", false, true, false, false };
}

/*
    The spelling QImageWriter actually knows for this format. Our keys double as file
    EXTENSIONS ("tif", "heic"), but a Qt image plugin registers whichever names it likes
    ("tiff", "heif"), and QImageWriter fails outright on a name it does not recognise. So
    resolve against what the build reports rather than assuming our spelling is accepted.
*/
inline QByteArray writerFormat(const QString &key)
{
    const QList<QByteArray> fmts = QImageWriter::supportedImageFormats();
    const QByteArray want = key.toLower().toLatin1();
    if (fmts.contains(want)) return want;
    /* Known alternate spellings of the same handler. */
    if (key == "tif"  && fmts.contains("tiff")) return QByteArray("tiff");
    if (key == "tiff" && fmts.contains("tif"))  return QByteArray("tif");
    if (key == "heic" && fmts.contains("heif")) return QByteArray("heif");
    if (key == "heif" && fmts.contains("heic")) return QByteArray("heic");
    return want;                    // let the writer report the failure
}

} // namespace ExportFormats

struct ExportSettings {
    /* ---- Source ----
       Which pixels a Develop export writes. CameraPreview is the raw file's embedded
       JPEG (the camera's own rendering, through the same decode as File > Save Preview
       as) and applies to RAW files only: a non-raw image has no camera preview to take,
       so it exports developed either way. The numbers are PUBLISHED (settings key
       "source"). */
    enum Source { Developed = 0, CameraPreview = 1 };
    Source  source = Developed;

    /* ---- Destination ----
       The numbers are PUBLISHED (settings key "dest"): SourceFolder is appended as 2
       rather than inserted at the top where it reads in the dialog, because renumbering
       would turn every stored "subfolder" preset into something else. */
    enum Dest { SubfolderOfSource = 0, ChosenFolder = 1, SourceFolder = 2 };
    Dest    dest = ChosenFolder;
    QString subfolderName = "Developed";   // used when dest == SubfolderOfSource
    QString folderPath;                    // used when dest == ChosenFolder
    /* Insert the exported files into the datamodel when they land in a folder that is
       currently loaded, instead of rescanning that folder to pick them up. */
    bool    addToFolderView = false;

    /* ---- Naming ---- */
    QString tokenTemplate;                 // empty => the original base name
    QString suffix = "_dev";
    /* What to do when the destination file already exists. UniqueName appends _1, _2 ...
       (Utilities::uniqueFilePath), matching what every other Winnow write path does. */
    enum Exists { Overwrite, UniqueName, Skip };
    Exists  exists = UniqueName;

    /* ---- Format ---- */
    QString format = "jpg";                // ExportFormat::key
    int     bitDepth = 8;                  // 8 or 16; honoured only if the format allows
    int     quality = 92;                  // 0..100, lossy formats only
    /* A format with a lossless mode (hasLossless: JPEG XL) writes every pixel exactly
       and ignores quality, which keeps its value for when this is turned off. */
    bool    lossless = false;
    int     tiffCompression = 1;           // QImageWriter::setCompression: 0 none, 1 LZW
    OutputSpace space = OutputSpace::sRGB;
    bool    copyMetadata = true;           // ExifTool: copy tags + ICC from the source
    bool    embedThumbnail = false;        // ExifTool: write an embedded thumbnail

    /* ---- Sizing ---- */
    /* Persisted as int under "sizing": append only, never reorder. FitInside fits the
       image in a box of longEdgePx x shortEdgePx turned to the image's orientation, so
       neither side passes its limit; LongEdge ("Fit long edge") limits the long side
       only. */
    enum Size { FullSize, LongEdge, Percent, FitInside };
    Size    sizing = FullSize;
    int     longEdgePx = 3000;
    int     shortEdgePx = 2160;            // FitInside only
    int     percent = 50;
    bool    dontEnlarge = true;            // never scale a small image UP to the target

    /* ---- Embellish ----
       The Embellish template to compose each image into (borders, texts, graphics),
       empty for none. The template's fit sets the size, and Embel draws 8-bit sRGB, so
       an embellished export ignores sizing, bitDepth and space (see
       ExportPresets::effective). embellishUseTemplateOutput takes the destination,
       naming and format from the template's own Export section instead of from this
       struct -- what a remote (winnet) embellish has always used. Published keys
       "embellish" and "embellishUseTemplateOutput". */
    QString embellish;
    bool    embellishUseTemplateOutput = true;

    /* True when the chosen format can actually deliver the chosen depth. */
    /* ---- After the run ----
       Go to the folder written to (Folders, Browse, loaded) when the run finishes:
       MW::showExportFolder. NOT a preset field and
       never written by ExportPresets: it is the dialog's standing choice, kept in
       G::settings under kOpenFolderKey, and stamped onto each run by ExportDlg::settings
       and MW::developExportWithPreset. */
    static constexpr const char *kOpenFolderKey = "ExportDlg/openFolderWhenDone";
    bool    openFolderWhenDone = false;

    /* True when the file will be written lossless. */
    bool wantsLossless() const
    {
        return lossless && ExportFormats::find(format).hasLossless;
    }

    bool wants16Bit() const
    {
        return bitDepth == 16 && ExportFormats::find(format).depth16;
    }

    /* The size these settings write an image whose rendered size is src; src unchanged
       when no resize applies (ImageExporter::OutputSize).

       cropAspect (> 0) is the w/h ratio the image was cropped to. Scaling both sides
       and rounding each loses it (a 6000 x 3376 crop at 3840 gives 2161), so the short
       side is derived from the ratio instead: 16 x 9 at 3840 is always 2160. Ignored
       unless src is within 0.5% of the ratio, so a picture that is not the crop is
       scaled as before. */
    QSize outputSize(const QSize &src, double cropAspect = 0.0) const
    {
        if (sizing == FullSize || src.isEmpty()) return src;

        const int longEdge = qMax(src.width(), src.height());
        const int shortEdge = qMin(src.width(), src.height());
        double factor = 1.0;
        bool byShort = false;                // the short side set the scale
        if (sizing == LongEdge)
            factor = double(longEdgePx) / double(longEdge);
        else if (sizing == FitInside) {
            factor = double(longEdgePx) / double(longEdge);
            const double fs = double(shortEdgePx) / double(shortEdge);
            if (fs < factor) { factor = fs; byShort = true; }
        }
        else
            factor = double(percent) / 100.0;
        if (dontEnlarge && factor > 1.0) return src;
        if (qFuzzyCompare(factor, 1.0)) return src;

        QSize out(qMax(1, int(src.width() * factor + 0.5)),
                  qMax(1, int(src.height() * factor + 0.5)));
        const double srcAspect = double(src.width()) / src.height();
        if (cropAspect > 0.0 && std::abs(srcAspect / cropAspect - 1.0) < 0.005) {
            /* The side that set the scale as scaled, the other from the ratio: normally
               the long side, but a FitInside held by its short edge keeps that exact. */
            const bool widthLeads = (src.width() >= src.height()) != byShort;
            if (widthLeads)
                out.setHeight(qMax(1, qRound(out.width() / cropAspect)));
            else
                out.setWidth(qMax(1, qRound(out.height() * cropAspect)));
        }
        return out;
    }

    /* The extension to write: the format key for every entry in the table. */
    QString extension() const { return format; }
};

#endif // EXPORTSETTINGS_H
