#pragma once

#include <cmath>
#include <cstdint>

#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace FRIGGA_NAMESPACE
{

    /// Flushes denormals to zero for the current scope: decaying filters and reverb tails would
    /// otherwise cost tens of times more on the audio thread.
    class ScopedNoDenormals
    {
      public:
#if defined(__SSE__) || defined(_M_X64)
        ScopedNoDenormals(): mPrevious(_mm_getcsr())
        {
            _mm_setcsr(mPrevious | 0x8040u); // flush-to-zero, denormals-are-zero
        }
        ~ScopedNoDenormals()
        {
            _mm_setcsr(mPrevious);
        }

      private:
        unsigned int mPrevious;
#elif defined(__aarch64__)
        ScopedNoDenormals()
        {
            asm volatile("mrs %0, fpcr" : "=r"(mPrevious));
            asm volatile("msr fpcr, %0" : : "r"(mPrevious | (1ull << 24)));
        }
        ~ScopedNoDenormals()
        {
            asm volatile("msr fpcr, %0" : : "r"(mPrevious));
        }

      private:
        std::uint64_t mPrevious = 0;
#endif
    };

    /// A NaN or infinity fed to a recursive filter would silence it for good.
    [[nodiscard]] inline float SanitizeSample(float value)
    {
        constexpr float kLimit = 64.0f; // +36 dBFS, far above any real signal
        if(!std::isfinite(value)) return 0.0f;
        return value > kLimit ? kLimit : (value < -kLimit ? -kLimit : value);
    }

} // namespace FRIGGA_NAMESPACE
