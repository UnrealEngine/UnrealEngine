// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Inc/VerseIncPrelude.h"

namespace VerseInc
{
int32_t CDiagnostics::GetWarningNum() const
{
    int32_t WarningNum = 0;

    for (const SGlitch* Glitch : _Glitches)
    {
        WarningNum += int32_t(Glitch->_Result.IsWarning());
    }

    return WarningNum;
}

int32_t CDiagnostics::GetErrorNum() const
{
    int32_t ErrorNum = 0;

    for (const SGlitch* Glitch : _Glitches)
    {
        ErrorNum += int32_t(Glitch->_Result.IsError());
    }

    return ErrorNum;
}
}
