// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Commands/CommandsStorage.h"

namespace CmdRunner
{

class AUTORTFM_DISABLE InteractiveMode
{
public:
    InteractiveMode(CmdRunner::CommandsStorage& Commands,
                    const uLang::TSRef<CmdRunner::ProjectContext>& ProjectContext)
        : _Commands(Commands), _ProjectContext(ProjectContext)
    {
    }

    bool HandleInput(const uLang::CUTF8String& UserInput);

private:

    CmdRunner::RunResult HandleCommand(const uLang::CUTF8String& Command, const uLang::CUTF8String& Arguments);
    CmdRunner::RunResult HandleFunctionCall(const uLang::CUTF8String& FunctionCall);

private:
    CmdRunner::CommandsStorage& _Commands;
    const uLang::TSRef<CmdRunner::ProjectContext>& _ProjectContext;
};

}
