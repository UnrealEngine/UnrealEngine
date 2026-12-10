// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "TPrintCommand.h"

namespace CmdRunner
{
struct AUTORTFM_DISABLE HelpCommandContext : public CommandContext
{
    HelpCommandContext() = default;

    explicit HelpCommandContext(const uLang::TSRef<ProjectContext>& /*ProjectContext*/)
        : _bPrintIteractiveHelp(true)
    {
    }

    HelpCommandContext(const uLang::TSRef<ProjectContext>& ProjectContext, const uLang::CUTF8String& String)
        : _bPrintIteractiveHelp(true), _HelpAbout(String)
    {
    }

    bool _bPrintIteractiveHelp = false;
    uLang::CUTF8String _HelpAbout;
};

class AUTORTFM_DISABLE HelpCommand : public TPrintCommand<HelpCommand>
{
public:
    static constexpr const char* NAME = "help";
    static constexpr const char* DESCRIPTION =
        "Print this help. /help <command> prints extended help and example usage.";

    using Context = HelpCommandContext;

    HelpCommand(const uLang::TArray<uLang::TSRef<CmdRunner::Command>>& Commands, TLogFunction Function);

    const uLang::CUTF8String& GetPrintString(uLang::TSRef<CommandContext>&) override;

    uLang::CUTF8String GetHelp() const override
    {
        return {"%s\nExamples\n"
                "\t/help list\n"
                "\t/help /list\n"
                "\t/help do",
                GetDescription().AsCString()};
    }

private:

    const uLang::CUTF8String& GetCommandHelp(const uLang::CUTF8String& HelpAbout);

private:
    uLang::CUTF8String _InteractiveHelp;
    uLang::CUTF8String _CommandHelp;
    uLang::TArray<uLang::TSRef<CmdRunner::Command>> _Commands;
};
}
