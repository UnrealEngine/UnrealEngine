// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"

namespace VerseLegacy
{
SProgramContext::SProgramContext(const TSRef<CSemanticProgram>& Program)
    : _Program(Program)
{}
}
