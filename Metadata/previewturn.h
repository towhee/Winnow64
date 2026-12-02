#ifndef PREVIEWTURN_H
#define PREVIEWTURN_H

#include <QByteArray>
#include <QtGlobal>

/*
    PREVIEWS THAT ARE ALREADY TURNED (ImageMetadata::previewTurn).

    Nikon Capture (and Capture NX) rotates a NEF by re-rendering its embedded previews
    upright and recording the turn in its own edit data, MakerNote 0x0e01
    NikonCaptureData. It leaves EXIF Orientation at 1. So the file holds two pictures
    that disagree: previews already turned, and a sensor image that is not. Winnow
    showed a thumbnail upright and the raw loupe on its side (or, once a sidecar
    rotation was written, the thumbnail on its side and the raw upright --
    20040801_0017.NEF, 2026-12-02).

    The rule Winnow follows (the user chose it, 2026-12-02): the Nikon Capture turn IS
    the image's orientation. ImageMetadata::orientation, and G::OrientationColumn, hold
    the TOTAL turn, the file's EXIF value turned by previewTurn, which is what a raw
    decode applies. Anything decoded from an embedded preview or thumbnail applies
    forPreview(orientation, previewTurn) instead, the total less what the preview
    already has.

    Only the four plain orientations (1, 3, 6, 8; 0 means 1) turn. A mirrored one
    (2, 4, 5, 7) is left alone: Winnow has never rotated those either.
*/
namespace PreviewTurn {

// 0, 90, 180 or 270 for a plain orientation (0 counts as 1), else -1
inline int degreesOf(int orientation)
{
    switch (orientation) {
    case 0: case 1: return 0;
    case 6: return 90;
    case 3: return 180;
    case 8: return 270;
    default: return -1;
    }
}

inline int orientationOf(int degrees)
{
    switch (((degrees % 360) + 360) % 360) {
    case 90:  return 6;
    case 180: return 3;
    case 270: return 8;
    default:  return 1;
    }
}

/* The orientation turned a further degrees clockwise. Mirrored orientations, and a
   turn of 0, come back unchanged (so 0 stays 0). */
inline int turned(int orientation, int degrees)
{
    const int d = degreesOf(orientation);
    if (d < 0 || degrees % 360 == 0) return orientation;
    return orientationOf(d + degrees);
}

/* The orientation to apply to an embedded preview or thumbnail of an image whose
   total orientation is this and whose previews are already turned previewTurn. */
inline int forPreview(int orientation, int previewTurn)
{
    if (previewTurn == 0) return orientation;
    return turned(orientation, 360 - previewTurn);
}

/* The file's own EXIF orientation, normalized so 0 and 1 compare equal. */
inline int fileOrientation(int orientation, int previewTurn)
{
    const int o = forPreview(orientation, previewTurn);
    return o == 0 ? 1 : o;
}

/*
    The Rotation (0, 90, 180 or 270) in Nikon Capture's edit data, MakerNote 0x0e01,
    or 0 when it has none. The data is a list of records:

        +0   16-byte GUID; its first 4 bytes, little-endian, are the record's tag
        +18  4-byte little-endian size = the data's length + 4
        +22  the data; the next record starts at +18 + size

    The first record, at 0, is the container of all the rest, which start at 22. The
    Rotation record is tag 0x76a43207, a little-endian 16-bit value. Verified against
    the 2004 D2H NEFs Nikon Capture rotated (exiftool NikonCapture.pm agrees).
*/
inline int nikonCaptureRotation(const QByteArray &d)
{
    auto u32 = [&d](qsizetype i) {
        return quint32(quint8(d[i])) | quint32(quint8(d[i + 1])) << 8
             | quint32(quint8(d[i + 2])) << 16 | quint32(quint8(d[i + 3])) << 24;
    };
    qsizetype p = 22;
    while (p + 22 <= d.size()) {
        const quint32 tag = u32(p);
        const quint32 size = u32(p + 18);
        if (size < 4 || p + 18 + qsizetype(size) > d.size()) break;
        if (tag == 0x76a43207u && size >= 6) {
            const int r = int(quint8(d[p + 22])) | int(quint8(d[p + 23])) << 8;
            return (r == 90 || r == 180 || r == 270) ? r : 0;
        }
        p += 18 + qsizetype(size);
    }
    return 0;
}

} // namespace PreviewTurn

#endif // PREVIEWTURN_H
