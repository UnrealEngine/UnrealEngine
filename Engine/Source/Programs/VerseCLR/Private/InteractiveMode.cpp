// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InteractiveMode.h"

namespace CmdRunner
{

bool InteractiveMode::HandleInput(const uLang::CUTF8String& UserInput)
{
    if (UserInput.IsEmpty())
    {
        return true;
    }

    if (UserInput == "?")
    {
        _Commands.Invoke<HelpCommand>(_ProjectContext);
        return true;
    }

    if (UserInput.ToStringView().StartsWith("\\") || UserInput.ToStringView().StartsWith("/"))
    {
        uLang::CUTF8String Command = UserInput.ToStringView().SubView(1);
        if (Command == "exit")
        {
            return false;
        }

        uLang::CUTF8String ActualCommand = Command;
        uLang::CUTF8String CommandArguments;
        int32 CommandArgumentsPosition = ActualCommand.ToStringView().Find(' ');
        if (CommandArgumentsPosition != uLang::IndexNone)
        {
            CommandArguments = Command.ToStringView().SubView(CommandArgumentsPosition + 1);
            ActualCommand = Command.ToStringView().SubView(0, CommandArgumentsPosition);
        }

        HandleCommand(ActualCommand, CommandArguments);
    }
    else
    {
        HandleFunctionCall(UserInput);
    }
    return true;
}

RunResult InteractiveMode::HandleCommand(const uLang::CUTF8String& Command, const uLang::CUTF8String& Arguments)
{        
    return _Commands.InvokeFromString(Command, _ProjectContext, Arguments);    
}

RunResult InteractiveMode::HandleFunctionCall(const uLang::CUTF8String& FunctionCall)
{
    RunResult BuildResult = _Commands.Invoke<BuildCommand>(_ProjectContext);
    if (BuildResult == RunResult::Ok)
    {
        uLang::TArray<TInputTarget> UserTargets;
        UserTargets.Append(GenerateInputTargets(FunctionCall, _ProjectContext->GetProgramBuilder()));
        return _Commands.Invoke<ExecuteFunctionCommand>(_ProjectContext, uLang::Move(UserTargets));
    }
    return BuildResult;
}

}