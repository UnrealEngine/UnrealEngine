// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/Toolchain/CommandLine.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include <atomic>

namespace VerseLegacy
{
namespace CommandLine_Impl
{
    // Set once by Init() after the command line is fully parsed; read by any thread.
    static std::atomic<bool> bInited{false};

    static SCommandLine& GetCommandLine();
    static void ParseCommandLine(int ArgC, char* ArgV[], CUTF8String& OutFullCmdLine, TArray<CUTF8String>& OutTokens, TArray<CUTF8String>& OutSwitches);
}

static SCommandLine& CommandLine_Impl::GetCommandLine()
{
    static SCommandLine CommandLine;
    return CommandLine;
}

static void CommandLine_Impl::ParseCommandLine(int ArgC, char* ArgV[], CUTF8String& OutFullCmdLine, TArray<CUTF8String>& OutTokens, TArray<CUTF8String>& OutSwitches)
{
    OutTokens.Reserve(ArgC - 1);
    OutSwitches.Reserve(ArgC - 1);

    CUTF8StringBuilder FullCmdLine(ArgV[0]);

    // First argument is the path to the running executable (we skip it)
    for (int i = 1; i < ArgC; ++i)
    {
        const char* Arg = ArgV[i];
        if (Arg && *Arg == '-')
        {
            OutSwitches.Add(Arg + 1);
        }
        else
        {
            OutTokens.Add(Arg);
        }

        FullCmdLine.Append(' ').Append(Arg);
    }

    OutFullCmdLine = FullCmdLine.MoveToString();
}

void CommandLine::Init(int ArgC, char* ArgV[])
{
    ULANG_ENSUREF(!CommandLine_Impl::bInited.load(std::memory_order_relaxed), "CommandLine has already been initialized.");

    SCommandLine& CmdLine = CommandLine_Impl::GetCommandLine();
    CommandLine_Impl::ParseCommandLine(ArgC, ArgV, CmdLine._Unparsed, CmdLine._Tokens, CmdLine._Switches);
    // Release: a thread that sees bInited also sees the parsed command line.
    CommandLine_Impl::bInited.store(true, std::memory_order_release);
}

void CommandLine::Init(const SCommandLine& Rhs)
{
    ULANG_ENSUREF(!CommandLine_Impl::bInited.load(std::memory_order_relaxed), "CommandLine has already been initialized.");
    CommandLine_Impl::GetCommandLine() = Rhs;
    CommandLine_Impl::bInited.store(true, std::memory_order_release);
}

void CommandLine::Reset()
{
    CommandLine_Impl::bInited.store(false, std::memory_order_release);
    CommandLine_Impl::GetCommandLine() = SCommandLine{};
}

bool CommandLine::IsSet()
{
    return CommandLine_Impl::bInited.load(std::memory_order_acquire);
}

const SCommandLine& CommandLine::Get()
{
    ULANG_ENSUREF(IsSet(), "CommandLine has not been initialized.");
    return CommandLine_Impl::GetCommandLine();
}
} // namespace uLang
