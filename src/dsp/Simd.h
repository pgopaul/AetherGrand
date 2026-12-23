#pragma once

// Minimal 4-lane float wrapper: SSE on x86/x64, plain scalar code elsewhere.
#if defined(_M_X64) || defined(__SSE2__)
 #include <emmintrin.h>
 #define AETHER_SSE 1
#endif

namespace aether {

#if AETHER_SSE
struct F4 {
    __m128 v;
    F4() : v(_mm_setzero_ps()) {}
    F4(__m128 x) : v(x) {}
    explicit F4(float x) : v(_mm_set1_ps(x)) {}
    static F4 load(const float* p) { return _mm_load_ps(p); }
    void store(float* p) const { _mm_store_ps(p, v); }
    friend F4 operator+(F4 a, F4 b) { return _mm_add_ps(a.v, b.v); }
    friend F4 operator-(F4 a, F4 b) { return _mm_sub_ps(a.v, b.v); }
    friend F4 operator*(F4 a, F4 b) { return _mm_mul_ps(a.v, b.v); }
    float sum() const {
        const __m128 t = _mm_add_ps(v, _mm_movehl_ps(v, v));
        return _mm_cvtss_f32(_mm_add_ss(t, _mm_shuffle_ps(t, t, 1)));
    }
};
#else
struct F4 {
    float v[4] = { 0, 0, 0, 0 };
    F4() = default;
    explicit F4(float x) { for (float& a : v) a = x; }
    static F4 load(const float* p) { F4 r; for (int i = 0; i < 4; ++i) r.v[i] = p[i]; return r; }
    void store(float* p) const { for (int i = 0; i < 4; ++i) p[i] = v[i]; }
    friend F4 operator+(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] += b.v[i]; return a; }
    friend F4 operator-(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] -= b.v[i]; return a; }
    friend F4 operator*(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] *= b.v[i]; return a; }
    float sum() const { return v[0] + v[1] + v[2] + v[3]; }
};
#endif

} // namespace aether
