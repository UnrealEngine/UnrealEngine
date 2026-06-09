// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once

#include <cstdint>

#include "uLang/Common/Common.h"

namespace uLang
{
// Discriminator for the three forms of class (class, interface, struct).
enum class EClassKind : uint8_t { Class, Interface, Struct };

VERSECOMPILER_API const char* ClassKindAsCString(EClassKind Kind);
}
