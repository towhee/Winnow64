#ifndef DCPWRITER_H
#define DCPWRITER_H

#include <QByteArray>
#include <QString>

#include "ImageFormats/Dcp/dcp.h"

/*
    DCP WRITER -- the inverse of Dcp::parseFile, for profiles Winnow synthesizes (greycard
    trial C4, Camera Match: notes/GreycardPlan.md section 4.1.1, step 4).

    Writes a little-endian TIFF with the DCP magic 0x4352 and ONE IFD holding every tag
    the Profile carries, in ascending tag order, nothing else. Types follow Adobe's own
    profiles so any DNG reader takes the file: matrices, AnalogBalance and the baseline
    exposures as (S)RATIONAL over 10000, the tables and the tone curve as FLOAT (exact),
    the encodings, illuminants and policies as LONG/SHORT, the strings as ASCII (UTF-8
    bytes; DNG 1.4 allows that).

    Only what is PRESENT is written: an absent ForwardMatrix stays absent (the renderer
    derives one), an empty table writes no dims, and a single-illuminant profile writes no
    second calibration. Round trip pinned by tst_dcp (writeThenRead).
*/
namespace Dcp {

/* The file's bytes; empty (and err set) when the profile cannot be a valid DCP. */
QByteArray serialize(const Profile &p, QString *err = nullptr);

/* serialize() to `path`, written to a temporary and renamed into place. */
bool writeFile(const Profile &p, const QString &path, QString *err = nullptr);

} // namespace Dcp

#endif // DCPWRITER_H
