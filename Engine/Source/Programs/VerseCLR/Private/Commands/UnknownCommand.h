// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "TPrintCommand.h"

namespace CmdRunner
{
struct AUTORTFM_DISABLE UnknownCommandContext : public ProjectCommandContext
{
    UnknownCommandContext(const uLang::TSRef<ProjectContext>& PrjCtx, const uLang::CUTF8String& Command)
        : ProjectCommandContext(PrjCtx), _Command(Command)
    {
    }
    uLang::CUTF8String _Command;
};

class AUTORTFM_DISABLE UnknownCommand : public TPrintCommand<UnknownCommand>
{
public:
    using Context = UnknownCommandContext;
    static constexpr const char* NAME = "unknown";  
    static constexpr const char* DESCRIPTION = "Just a stub command";

    using TPrintCommand::TPrintCommand;
    
    const uLang::CUTF8String& GetPrintString(uLang::TSRef<CommandContext>& RunContext) override 
    {
        static const uLang::CUTF8String UnknownCommandString(
            "Command not found"
        );
        if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
        {
            if (ThisContext->_Command.IsFilled())
            {
                _LastPrint = {"%s : %s", UnknownCommandString.AsCString(), ThisContext->_Command.AsCString()};
                return _LastPrint;
            }
        }
        return UnknownCommandString;
    }

private:
    uLang::CUTF8String _LastPrint;
};
}
