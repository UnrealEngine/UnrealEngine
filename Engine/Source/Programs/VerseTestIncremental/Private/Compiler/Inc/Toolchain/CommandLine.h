// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Common.h"
#include "Compiler/Inc/CompilerPasses/CompilerTypes.h" // for SCommandLine

namespace VerseInc
{
namespace CommandLine
{
    void Init(int ArgC, char* ArgV[]);
    void Init(const SCommandLine& Rhs);

    bool IsSet();
    const SCommandLine& Get();
}
} // namespace uLang
