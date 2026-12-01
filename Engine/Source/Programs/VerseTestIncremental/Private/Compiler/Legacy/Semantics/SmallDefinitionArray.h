// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Memory/Allocator.h"

namespace VerseLegacy
{
class CDefinition;
using SmallDefinitionArray = TArrayG<CDefinition*, TInlineElementAllocator<1>>;
}