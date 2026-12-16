#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

namespace FRIGGA_NAMESPACE
{
    /// Keep Freya screen-UI entry points linked into Editor/Runtime so Windows
    /// module exports (and Linux --export-dynamic) can resolve gameplay HUD calls.
    FRI_API void FriKeepFreyaUiSymbols();
} // namespace FRIGGA_NAMESPACE
