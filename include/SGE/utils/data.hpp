#ifndef SGE_UTILS_DATA_HPP_
#define SGE_UTILS_DATA_HPP_

#include <bit>
#include <span>

namespace sge {

template <typename R>
inline std::span<const std::byte> as_bytes(const R& range) {
    return std::as_bytes(std::span(range));
}

template <typename T>
inline std::span<const T> as_single(const T& element) {
    return std::span<const T>(&element, 1);
}

// Converts a 32-bit float to an unsigned 11-bit float (5-bit exp, 6-bit mantissa)
inline uint32_t f32_to_f11(float val) {
    // Clamp negatives to 0 and NaNs/Infs safely
    if (val <= 0.0f) return 0;
    if (val >= 65024.0f) return 0x7BF; // Max finite value for FP11 (31 << 6 | 63 -> Inf is 0x7C0)

    uint32_t f32 = std::bit_cast<uint32_t>(val);

    uint32_t exp = (f32 >> 23) & 0xFF;
    uint32_t mantissa = f32 & 0x7FFFFF;

    // Handle subnormal or zero in FP11 (FP32 exponent < 113)
    if (exp < 113) {
        if (exp < 103) return 0; // Too small, flushes to 0
        // Convert to subnormal FP11
        mantissa |= 0x800000; // Add implicit leading 1
        uint32_t shift = 113 - exp;
        return (mantissa >> (17 + shift));
    }

    // Normal number: re-bias exponent from 127 to 15, keep top 6 bits of mantissa
    uint32_t fp11_exp = exp - 112;
    uint32_t fp11_mantissa = mantissa >> 17;

    return (fp11_exp << 6) | fp11_mantissa;
}

// Converts a 32-bit float to an unsigned 10-bit float (5-bit exp, 5-bit mantissa)
inline uint32_t f32_to_f10(float val) {
    if (val <= 0.0f) return 0;
    if (val >= 64512.0f) return 0x3DF; // Max finite value for FP10

    uint32_t f32 = std::bit_cast<uint32_t>(val);

    uint32_t exp = (f32 >> 23) & 0xFF;
    uint32_t mantissa = f32 & 0x7FFFFF;

    if (exp < 113) {
        if (exp < 104) return 0; // Too small, flushes to 0
        mantissa |= 0x800000;
        uint32_t shift = 113 - exp;
        return (mantissa >> (18 + shift));
    }

    // Re-bias exponent from 127 to 15, keep top 5 bits of mantissa
    uint32_t fp10_exp = exp - 112;
    uint32_t fp10_mantissa = mantissa >> 18;

    return (fp10_exp << 5) | fp10_mantissa;
}

inline uint16_t f32_to_f16(float value) {
    uint32_t f32 = std::bit_cast<uint32_t>(value);

    uint32_t sign = (f32 >> 16) & 0x8000;
    int32_t exp = ((f32 >> 23) & 0xFF) - 127 + 15;
    uint32_t mantissa = f32 & 0x007FFFFF;

    if (exp <= 0) {
        if (exp < -10) return sign;
        mantissa = (mantissa | 0x00800000) >> (1 - exp);
        if (mantissa & 0x00001000) mantissa += 0x00002000;
        return sign | (mantissa >> 13);
    } else if (exp == 0xFF - 127 + 15) {
        if (mantissa == 0) return sign | 0x7C00;
        return sign | 0x7C00 | (mantissa >> 13) | 1;
    } else if (exp > 30) {
        return sign | 0x7C00;
    }

    if (mantissa & 0x00001000) {
        mantissa += 0x00002000;
        if (mantissa & 0x00800000) {
            mantissa = 0;
            exp += 1;
            if (exp > 30) return sign | 0x7C00;
        }
    }

    return sign | (exp << 10) | (mantissa >> 13);
}

}

#endif // SGE_UTILS_DATA_HPP_