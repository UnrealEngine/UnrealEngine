// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "HelpCommand.h"

namespace CmdRunner
{
namespace
{
static const uLang::CUTF8String& GetCommandLineHelp()
{
    static const uLang::CUTF8String HelpString(
        "Description:\n"
        "VerseCLR is a runner of verse code. It compiles a <vproject> and triggers <target>(<args>...).\n"
        "\n"
        "Arguments:\n"
        " [--help] - Print this help and exit\n"
        " [--open=] - A path to a .vproject or to a .verse file. Can be relative to an Engine root: --open=my.vproject or --open=my.verse\n"
        " [--target=] - A wildcard name of function to be launched. Target is expected to be a top-level "
        "function. Default value is Main: --target=MyFunction or --target=MyFunc*\n"
        " [--args=] - A list of arguments to be provided to target functions and can be any of (:int), "
        "(:float), (:string): --args=1,2.0,\\\"foo\\\"\n"
        " [--print-vst] - Set application to print VST\n"
        " [--print-disassembly] - Set application to print disassembly\n"
        " [--log] - Log level. Choose from: verbose, display, none, warning, and error.\n"
        " [--pauseonexit] - Pause log window on exit\n"
        " [--do=] - A list of trivial calls of Verse functions: --do=<target>(args..);<target2>(args2..)\n"
        " [--list] - A list of possible targets, i.e. Verse functions. Can be filterded by package name or a verse filename: "
        "--list or --list=Verse/Verse or --list=myscript.verse\n"
        " [--buildonly] - Build a vproject and exit\n"
        " [--interactive] - Trigger an interactive mode.\n"
#if !WITH_VERSE_BPVM
        " [--sample] - Run the new VM's sampling profiler and print the results.\n"
#endif
        "\n"
        "Examples:\n"
        "- Trigger `Test0Void():void`\nVerseCLR --open=TestPackage/VRCTest/VRCTest.vproject "
        "--target=Test0Void\n"
        "- Trigger `Test1RInt(V:int):int` where V = 1\nVerseCLR "
        "--open=TestPackage/VRCTest/VRCTest.vproject --target=Test1RInt --args=1\n"
        "- Trigger `Test3RString(V:int, F:float, S:string):string` where V = 1, F=42.42, S=\"Foo\"\n"
        "VerseCLR --open=TestPackage/VRCTest/VRCTest.vproject --target=Test3RString "
        "--args=1,42.42,\\\"Foo\\\"\n"
        "- Trigger `Test3RVoid(V:float, F:float, S:string):void` where V = 15.1, F=24.24, S=\"Bar\"\n"
        "VerseCLR --open=TestPackage/VRCTest/VRCTest.vproject --target=Test3RVoid "
        "--args=15.1,24.24,\\\"Bar\\\"\n"
        "- Trigger `Test0Void():void with a verse file only`\nVerseCLR "
        "--open=TestPackage/VRCTest/VRCTest.verse --target=Test0Void\n");
    return HelpString;
}
}

 HelpCommand::HelpCommand(const uLang::TArray<uLang::TSRef<CmdRunner::Command>>& Commands, TLogFunction Function)
    : TPrintCommand(Function), _Commands(Commands)
{
     _Commands.Add(SharedThis(this));
    uLang::CUTF8StringBuilder Builder;
    Builder.Append("/exit - Exit from interactive mode and close application.\n");
    for (const auto& Cmd : _Commands)
    {
        if (IsInteractiveAccess())
        {
            Builder.AppendFormat("/%s - %s\n", Cmd->GetName().AsCString(), Cmd->GetDescription().AsCString());
        }        
    }
    _InteractiveHelp = Builder.ToStringView();
 }

const uLang::CUTF8String& HelpCommand::GetPrintString(uLang::TSRef<CommandContext>& RunContext)
{
    if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
    {
        if (ThisContext->_bPrintIteractiveHelp)
        {
            if (ThisContext->_HelpAbout.IsFilled())
            {
                return GetCommandHelp(ThisContext->_HelpAbout);
            }
            return _InteractiveHelp;
        }
    }
    return GetCommandLineHelp();
}

const uLang::CUTF8String& HelpCommand::GetCommandHelp(const uLang::CUTF8String& HelpAbout)
{
    uLang::CUTF8String Target = HelpAbout;
    if (Target.ToStringView().StartsWith("\\") || Target.ToStringView().StartsWith("/"))        
    {
        Target = HelpAbout.ToStringView().SubView(1);
    }
    for (const auto& Cmd : _Commands)
    {
        if (Cmd->GetName() == Target)
        {
            _CommandHelp = Cmd->GetHelp();
            return _CommandHelp;
        }
    }
    static const uLang::CUTF8String UnknownCommand = "There is no help for this command yet.";
    return UnknownCommand;
}
}
