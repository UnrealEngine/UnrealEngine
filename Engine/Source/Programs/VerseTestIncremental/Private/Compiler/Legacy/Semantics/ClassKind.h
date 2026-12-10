// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include <cstdint>

#include "uLang/Common/Common.h"

namespace VerseLegacy
{
// Discriminator for the three forms of class (class, interface, struct).
enum class EClassKind : uint8_t { Class, Interface, Struct };

const char* ClassKindAsCString(EClassKind Kind);
}
