// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Common.h"
#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h" // for SCommandLine

namespace VerseLegacy
{
namespace CommandLine
{
    void Init(int ArgC, char* ArgV[]);
    void Init(const SCommandLine& Rhs);
    void Reset();

    bool IsSet();
    const SCommandLine& Get();
}
} // namespace uLang
