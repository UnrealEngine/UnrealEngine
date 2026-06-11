// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Command.h"

namespace CmdRunner
{
class AUTORTFM_DISABLE BuildCommand : public TLoggableCommand<BuildCommand>
{
public:
    static constexpr const char* NAME = "build";
    static constexpr const char* DESCRIPTION = "Build a verse vproject. No arguments.";

    using TLoggableCommand::TLoggableCommand;

    RunResult Invoke(uLang::TSRef<CommandContext>& RunContext) override
    {
        if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
        {
            if (!ThisContext->_ProjectContext->BuildProject())
            {
                Log(uLang::ELogVerbosity::Error, "Compilation failed.");
                return RunResult::CompilationFailed;
            }
            Log(uLang::ELogVerbosity::Log, "Compilation completed.");
            return RunResult::Ok;
        }
        return RunResult::InvalidArguments;
    }
};
}
