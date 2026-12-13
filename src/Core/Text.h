#pragma once
#include <juce_core/juce_core.h>

namespace mvr
{

// Русские строки в исходниках хранятся в UTF-8 (компиляция с /utf-8).
// RU("...") безопасно превращает их в juce::String.
inline juce::String RU(const char* utf8)
{
    return juce::String::fromUTF8(utf8);
}

} // namespace mvr
