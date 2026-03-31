// Copyright Epic Games, Inc. All Rights Reserved.

#include "RequiredProgramMainCPPInclude.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/CString.h"
#include "HAL/PlatformTime.h"

#include "ASDToolCommands.h"

DEFINE_LOG_CATEGORY(LogASDTool);

// These macros are not properly defined by UBT for engine programs
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_APPLICATION(ASDTool, "ASDTool");

int32 ASDMain()
{
	const TCHAR* CmdLine = FCommandLine::Get();

	// Parse command - first argument after the exe
	TArray<FString> Tokens;
	TArray<FString> Switches;
	FCommandLine::Parse(CmdLine, Tokens, Switches);

	if (Tokens.Num() < 1)
	{
		UE_LOG(LogASDTool, Display, TEXT("ASDTool - Advanced Shader Delivery Tool"));
		UE_LOG(LogASDTool, Display, TEXT(""));
		UE_LOG(LogASDTool, Display, TEXT("Usage: ASDTool <command> [options]"));
		UE_LOG(LogASDTool, Display, TEXT(""));
		UE_LOG(LogASDTool, Display, TEXT("Commands:"));
		UE_LOG(LogASDTool, Display, TEXT("  generatesodb    Generate State Object Database (.sodb) for compute and graphics shaders"));
		UE_LOG(LogASDTool, Display, TEXT("  compilepsdbs    Compile SODBs into Precompiled Shader Databases (.psdb)"));
		UE_LOG(LogASDTool, Display, TEXT("  registerpsdbs   Register PSDBs with the D3D12 shader cache runtime"));
		UE_LOG(LogASDTool, Display, TEXT(""));
		UE_LOG(LogASDTool, Display, TEXT("Use 'ASDTool <command> -help' for more information on a specific command."));
		return 1;
	}

	const TCHAR* Command = *Tokens[0];
	int32 RetCode = 0;

	if (!FCString::Stricmp(Command, TEXT("generatesodb")))
	{
		RetCode = ASDTool::GenerateSODBs();
	}
	else if (!FCString::Stricmp(Command, TEXT("compilepsdbs")))
	{
		RetCode = ASDTool::CompilePSDBs();
	}
	else if (!FCString::Stricmp(Command, TEXT("registerpsdbs")))
	{
		RetCode = ASDTool::RegisterPSDBs();
	}
	else
	{
		UE_LOG(LogASDTool, Error, TEXT("Unknown command: %s"), Command);
		RetCode = 1;
	}

	return RetCode;
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().ProcessCommandLine(FCommandLine::Get()));
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	GEngineLoop.PreInit(ArgC, ArgV);
	double StartTime = FPlatformTime::Seconds();

	int32 RetCode = ASDMain();

	UE_LOG(LogASDTool, Display, TEXT("Total time: %.1f seconds"), FPlatformTime::Seconds() - StartTime);

	return RetCode;
}
