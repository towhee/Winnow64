#include "ImageFormats/Dcp/dcpwriter.h"

#include <QSaveFile>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace Dcp {

namespace {

enum Type : quint16 { ASCII = 2, SHORT = 3, LONG = 4, RATIONAL = 5, SRATIONAL = 10,
                      FLOAT = 11 };

/* One IFD entry's payload, already little-endian; the writer lays out what does not fit
   in the entry's four bytes after the IFD. */
struct Field {
    quint16 type = 0;
    quint32 count = 0;
    QByteArray data;
};

void putU16(QByteArray &b, quint16 v) { char c[2]; qToLittleEndian(v, c); b.append(c, 2); }
void putU32(QByteArray &b, quint32 v) { char c[4]; qToLittleEndian(v, c); b.append(c, 4); }

Field asciiField(const QString &s)
{
    Field f;
    f.type = ASCII;
    f.data = s.toUtf8();
    f.data.append('\0');
    f.count = quint32(f.data.size());
    return f;
}

Field longField(const std::vector<quint32> &v)
{
    Field f;
    f.type = LONG;
    f.count = quint32(v.size());
    for (quint32 x : v) putU32(f.data, x);
    return f;
}

Field shortField(quint16 v)
{
    Field f;
    f.type = SHORT;
    f.count = 1;
    putU16(f.data, v);
    return f;
}

/* Over 10000, as Adobe writes them: four decimal places, which is finer than any
   matrix in a shipped profile is quoted. */
Field rationalField(const float *v, int n, bool sign)
{
    Field f;
    f.type = sign ? SRATIONAL : RATIONAL;
    f.count = quint32(n);
    for (int i = 0; i < n; ++i) {
        const double x = double(v[i]);
        if (sign) putU32(f.data, quint32(qint32(std::lround(x * 10000.0))));
        else      putU32(f.data, quint32(std::lround(std::max(0.0, x) * 10000.0)));
        putU32(f.data, 10000u);
    }
    return f;
}

Field floatField(const float *v, size_t n)
{
    Field f;
    f.type = FLOAT;
    f.count = quint32(n);
    f.data.reserve(int(n * 4));
    for (size_t i = 0; i < n; ++i) {
        quint32 u;
        std::memcpy(&u, &v[i], 4);
        putU32(f.data, u);
    }
    return f;
}

Field matrixField(const Matrix3 &m)
{
    float v[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) v[i * 3 + j] = m.m[i][j];
    return rationalField(v, 9, true);
}

bool fail(QString *err, const QString &msg)
{
    if (err) *err = msg;
    return false;
}

bool tableOk(const Table3D &t)
{
    return t.hueDivs > 0 && t.satDivs > 0 && t.valDivs > 0 &&
           t.v.size() == size_t(t.entries()) * 3;
}

} // namespace

QByteArray serialize(const Profile &p, QString *err)
{
    if (!p.cal[0].haveColor) { fail(err, "DCP write: no ColorMatrix1."); return {}; }
    if (p.uniqueCameraModel.isEmpty()) {
        fail(err, "DCP write: no UniqueCameraModel.");
        return {};
    }
    for (int i = 0; i < 2; ++i)
        if (!p.cal[i].hueSatMap.isEmpty() && !tableOk(p.cal[i].hueSatMap)) {
            fail(err, QString("DCP write: HueSatMap %1 does not match its dims.").arg(i + 1));
            return {};
        }
    const Table3D &h1 = p.cal[0].hueSatMap, &h2 = p.cal[1].hueSatMap;
    if (!h1.isEmpty() && !h2.isEmpty() &&
        (h1.hueDivs != h2.hueDivs || h1.satDivs != h2.satDivs || h1.valDivs != h2.valDivs)) {
        fail(err, "DCP write: the two HueSatMaps differ in shape (they share one dims tag).");
        return {};
    }
    if (!p.lookTable.isEmpty() && !tableOk(p.lookTable)) {
        fail(err, "DCP write: LookTable does not match its dims.");
        return {};
    }
    if (!p.toneCurve.empty() && (p.toneCurve.size() < 4 || p.toneCurve.size() % 2)) {
        fail(err, "DCP write: ProfileToneCurve is not an even run of x,y pairs.");
        return {};
    }

    std::map<quint16, Field> tags;      // ordered: TIFF wants ascending tag numbers
    tags[50708] = asciiField(p.uniqueCameraModel);
    const bool second = p.cal[1].haveColor;
    tags[50721] = matrixField(p.cal[0].color);
    if (second) tags[50722] = matrixField(p.cal[1].color);
    if (p.cal[0].haveCalibration) tags[50723] = matrixField(p.cal[0].calibration);
    if (second && p.cal[1].haveCalibration) tags[50724] = matrixField(p.cal[1].calibration);
    if (p.analogBalance[0] != 1.0f || p.analogBalance[1] != 1.0f || p.analogBalance[2] != 1.0f)
        tags[50727] = rationalField(p.analogBalance, 3, false);
    if (p.baselineExposure != 0.0f) tags[50730] = rationalField(&p.baselineExposure, 1, true);
    if (p.cal[0].illuminant) tags[50778] = shortField(quint16(p.cal[0].illuminant));
    if (second && p.cal[1].illuminant) tags[50779] = shortField(quint16(p.cal[1].illuminant));
    if (!p.calibrationSignature.isEmpty()) tags[50932] = asciiField(p.calibrationSignature);
    if (!p.name.isEmpty()) tags[50936] = asciiField(p.name);
    const Table3D &dimsOf = !h1.isEmpty() ? h1 : h2;
    if (!dimsOf.isEmpty()) {
        tags[50937] = longField({quint32(dimsOf.hueDivs), quint32(dimsOf.satDivs),
                                 quint32(dimsOf.valDivs)});
        if (!h1.isEmpty()) tags[50938] = floatField(h1.v.data(), h1.v.size());
        if (second && !h2.isEmpty()) tags[50939] = floatField(h2.v.data(), h2.v.size());
        if (dimsOf.encoding) tags[51107] = longField({quint32(dimsOf.encoding)});
    }
    if (!p.toneCurve.empty()) tags[50940] = floatField(p.toneCurve.data(), p.toneCurve.size());
    tags[50941] = longField({quint32(p.embedPolicy)});
    if (!p.copyright.isEmpty()) tags[50942] = asciiField(p.copyright);
    if (p.cal[0].haveForward) tags[50964] = matrixField(p.cal[0].forward);
    if (second && p.cal[1].haveForward) tags[50965] = matrixField(p.cal[1].forward);
    if (!p.lookTable.isEmpty()) {
        const Table3D &t = p.lookTable;
        tags[50981] = longField({quint32(t.hueDivs), quint32(t.satDivs), quint32(t.valDivs)});
        tags[50982] = floatField(t.v.data(), t.v.size());
        if (t.encoding) tags[51108] = longField({quint32(t.encoding)});
    }
    if (p.baselineExposureOffset != 0.0f)
        tags[51109] = rationalField(&p.baselineExposureOffset, 1, true);
    if (p.defaultBlackRender) tags[51110] = longField({1u});

    /* Header, then the IFD at 8, then the out-of-line values, each on an even offset. */
    QByteArray out("II", 2);
    putU16(out, 0x4352);
    putU32(out, 8);
    const quint32 ifdSize = 2 + quint32(tags.size()) * 12 + 4;
    quint32 next = 8 + ifdSize;
    QByteArray ifd, extra;
    putU16(ifd, quint16(tags.size()));
    for (const auto &[tag, f] : tags) {
        putU16(ifd, tag);
        putU16(ifd, f.type);
        putU32(ifd, f.count);
        if (f.data.size() <= 4) {
            QByteArray inl = f.data;
            inl.append(QByteArray(4 - inl.size(), '\0'));
            ifd.append(inl);
        } else {
            putU32(ifd, next + quint32(extra.size()));
            extra.append(f.data);
            if (extra.size() & 1) extra.append('\0');
        }
    }
    putU32(ifd, 0);                     // no next IFD
    out.append(ifd);
    out.append(extra);
    return out;
}

bool writeFile(const Profile &p, const QString &path, QString *err)
{
    const QByteArray bytes = serialize(p, err);
    if (bytes.isEmpty()) return false;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return fail(err, "DCP write: cannot open " + path);
    if (f.write(bytes) != bytes.size()) return fail(err, "DCP write: short write to " + path);
    if (!f.commit()) return fail(err, "DCP write: cannot save " + path);
    return true;
}

} // namespace Dcp
