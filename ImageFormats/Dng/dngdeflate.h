#ifndef DNGDEFLATE_H
#define DNGDEFLATE_H

#include <QByteArray>
#include <QtEndian>

#include <cstddef>
#include <cstring>
#include <vector>

/*
    DEFLATE-COMPRESSED DNG SEGMENTS (Compression 8 or 32946) and their predictors: what
    greycard writes for its HDR merges, and what Lightroom's older merges write (half
    floats, 34894/34895). Shared by the Linear Raw reader (DngRaw::UnpackLinear) and its
    test (tests/unit/tst_hdrmerge.cpp). Header-only, Qt Core only: the inflate goes
    through qUncompress, so nothing new is linked.

    Predictors (TIFF tag 317):
      1      none
      2      horizontal differencing, per sample, stride = samples per pixel
      3      floating point (Adobe TIFF Tech Note 3): bytes split into planes, most
             significant first, then byte-differenced along the row
      34892  DNG horizontal X2 / 34893 X4: as 2 with a 2x / 4x pixel stride
      34894  DNG floating point X2 / 34895 X4: as 3 with a 2x / 4x pixel stride
*/
namespace DngDeflate {

/* A zlib stream to its bytes. expected is the decoded size; it is only a hint for the
   first allocation (qUncompress grows past it). Empty on a corrupt stream. */
inline QByteArray Inflate(const unsigned char *data, std::size_t size,
                          std::size_t expected)
{
    QByteArray z;
    z.reserve(qsizetype(size) + 4);
    const quint32 n = quint32(expected);
    char hdr[4];
    qToBigEndian<quint32>(n, hdr);              // qUncompress's length prefix
    z.append(hdr, 4);
    z.append(reinterpret_cast<const char *>(data), qsizetype(size));
    return qUncompress(z);
}

inline bool PredictorSupported(int predictor, bool isFloat)
{
    if (predictor == 1) return true;
    if (isFloat) return predictor == 3 || predictor == 34894 || predictor == 34895;
    return predictor == 2 || predictor == 34892 || predictor == 34893;
}

/* Pixel stride multiplier of a DNG X2 / X4 predictor, 1 for the TIFF ones. */
inline int PredictorFactor(int predictor)
{
    if (predictor == 34892 || predictor == 34894) return 2;
    if (predictor == 34893 || predictor == 34895) return 4;
    return 1;
}

/*
    Undo a floating-point predictor (3, 34894, 34895) in place on rows of `rows` rows,
    each cols pixels of spp samples of bytesPerSample bytes. The result is samples in the
    MACHINE's byte order, whatever the file's (the planes are stored most significant
    byte first), so read them with bigEndian = (Q_BYTE_ORDER == Q_BIG_ENDIAN).
*/
inline void UndoFloatPredictor(unsigned char *buf, int rows, int cols, int spp,
                               int bytesPerSample, int predictor)
{
    const std::size_t wc = std::size_t(cols) * spp;            // samples per row
    const std::size_t rowBytes = wc * bytesPerSample;
    const std::size_t stride = std::size_t(spp) * PredictorFactor(predictor);
    std::vector<unsigned char> tmp(rowBytes);
    for (int y = 0; y < rows; ++y) {
        unsigned char *cp = buf + std::size_t(y) * rowBytes;
        for (std::size_t i = stride; i < rowBytes; ++i) cp[i] += cp[i - stride];
        std::memcpy(tmp.data(), cp, rowBytes);
        for (std::size_t s = 0; s < wc; ++s) {
            for (int b = 0; b < bytesPerSample; ++b) {
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
                cp[s * bytesPerSample + b] = tmp[std::size_t(b) * wc + s];
#else
                cp[s * bytesPerSample + b] =
                    tmp[std::size_t(bytesPerSample - 1 - b) * wc + s];
#endif
            }
        }
    }
}

/* Undo an integer horizontal predictor (2, 34892, 34893) on 16-bit samples already in
   machine order (u), rows x cols x spp. */
inline void UndoIntPredictor(quint16 *u, int rows, int cols, int spp, int predictor)
{
    const std::size_t wc = std::size_t(cols) * spp;
    const std::size_t stride = std::size_t(spp) * PredictorFactor(predictor);
    for (int y = 0; y < rows; ++y) {
        quint16 *row = u + std::size_t(y) * wc;
        for (std::size_t i = stride; i < wc; ++i) row[i] = quint16(row[i] + row[i - stride]);
    }
}

} // namespace DngDeflate

#endif // DNGDEFLATE_H
