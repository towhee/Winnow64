#ifndef DNGFLOAT_H
#define DNGFLOAT_H

#include <QFloat16>
#include <QtEndian>

#include <cstddef>
#include <cstring>
#include <vector>

/*
    FLOATING-POINT DNG SAMPLES (SampleFormat 3, DNG 1.4) to floats: 16-bit half or 32-bit
    IEEE, in the file's byte order. Shared by the Linear Raw reader (DngRaw::UnpackLinear)
    and the writer's round-trip test (tests/unit/tst_hdrmerge.cpp), so the two cannot
    disagree on the layout. Header-only, Qt Core only.
*/
namespace DngFloat {

inline void Samples(const unsigned char *data, std::size_t count, int bps, bool bigEndian,
                    float *out)
{
    if (bps == 16) {
        std::vector<qfloat16> h(count);
        for (std::size_t k = 0; k < count; ++k) {
            const quint16 u = bigEndian ? qFromBigEndian<quint16>(data + k * 2)
                                        : qFromLittleEndian<quint16>(data + k * 2);
            std::memcpy(&h[k], &u, 2);
        }
        qFloatFromFloat16(out, h.data(), qsizetype(count));    // vectorized
    }
    else {
        for (std::size_t k = 0; k < count; ++k) {
            const quint32 u = bigEndian ? qFromBigEndian<quint32>(data + k * 4)
                                        : qFromLittleEndian<quint32>(data + k * 4);
            std::memcpy(out + k, &u, 4);
        }
    }
}

} // namespace DngFloat

#endif // DNGFLOAT_H
