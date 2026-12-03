// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

namespace VerseInc
{
/// Specifies whether to find only member definitions originating in the current type, or inherited, or either.
enum class EMemberOrigin
{
    Original,
    InheritedOrOriginal,
    Inherited,
};
}