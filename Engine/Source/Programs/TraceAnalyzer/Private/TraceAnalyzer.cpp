// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraceAnalyzer.h"

#include "Misc/CommandLine.h"
#include "Modules/ModuleManager.h"

// TraceAnalyzer
#include "Command.h"

#include <stdio.h>

DEFINE_LOG_CATEGORY(LogTraceAnalyzer);

IMPLEMENT_PROGRAM_MODULE(TraceAnalyzer, "TraceAnalyzer");

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE
{
namespace TraceAnalyzer
{

FCommand GetConvertToTextCommand();

int32 Main(int32 ArgC, TCHAR const* const* ArgV)
{
	FCommandLine::Set(TEXT(""));
	const FCommand& Cmd = GetConvertToTextCommand();
	return Cmd.Main(ArgC, ArgV);
}

} // namespace TraceAnalyzer
} // namespace UE

////////////////////////////////////////////////////////////////////////////////////////////////////

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	return UE::TraceAnalyzer::Main(ArgC, ArgV);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////
