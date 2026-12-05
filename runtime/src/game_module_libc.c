/* Freestanding guest support. Keep the translated framework self-contained so its only calls
 * across the host boundary use WWHDGameHostV1. Compiled only for Guest.framework with -fno-builtin.
 */
#include <stddef.h>
#include <stdint.h>

void *memcpy(void *destination, const void *source, size_t length) {
    unsigned char *out = (unsigned char *)destination;
    const unsigned char *in = (const unsigned char *)source;
    for (size_t i = 0; i < length; ++i) out[i] = in[i];
    return destination;
}

void *memset(void *destination, int value, size_t length) {
    unsigned char *out = (unsigned char *)destination;
    for (size_t i = 0; i < length; ++i) out[i] = (unsigned char)value;
    return destination;
}

int isnan(double value) {
    union { double d; uint64_t u; } bits = {value};
    return (bits.u & 0x7ff0000000000000ull) == 0x7ff0000000000000ull &&
           (bits.u & 0x000fffffffffffffull) != 0;
}

double fabs(double value) {
    union { double d; uint64_t u; } bits = {value};
    bits.u &= 0x7fffffffffffffffull;
    return bits.d;
}

double fma(double x, double y, double z) {
    double result;
#if defined(__aarch64__)
    __asm__ volatile("fmadd %d0, %d1, %d2, %d3"
                     : "=w"(result) : "w"(x), "w"(y), "w"(z));
#else
    result = x * y + z;
#endif
    return result;
}
