#pragma once

// Export contract for Frigga.dll, same convention as Freya (FRA_API) and Skirnir (SKR_API).
//
//   FRI_BUILDING_DLL  defined while compiling the engine modules that go into Frigga.dll
//   FRI_STATIC        defined by consumers that link the engine statically
//
// Same convention as Freyr (FR_API), Freya (FRA_API) and Skirnir (SKR_API). Today Windows
// builds export every engine symbol (WINDOWS_EXPORT_ALL_SYMBOLS); annotate public APIs with
// FRI_API so the engine can move to hidden-by-default visibility without changing call sites.
#if defined(FRI_STATIC)
    #define FRI_API
#elif defined(_WIN32)
    #if defined(FRI_BUILDING_DLL)
        #define FRI_API __declspec(dllexport)
    #else
        #define FRI_API __declspec(dllimport)
    #endif
#else
    #define FRI_API __attribute__((visibility("default")))
#endif
