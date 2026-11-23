// Copyright Epic Games, Inc. All Rights Reserved.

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
