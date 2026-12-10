// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeWorker.h"

#include "Misc/ScopeExit.h"
#include "HAL/PlatformProcess.h"
#include "InterchangeResultsContainer.h"
#include "InterchangeWorkerImpl.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(InterchangeWorker, "InterchangeWorker");
DEFINE_LOG_CATEGORY(LogInterchangeWorker);

#define EXIT_MISSING_CORETECH_MODULE 2

void GetParameter(int32 Argc, TCHAR* Argv[], const FString& InParam, FString& OutValue)
{
	OutValue.Empty();
	for (int32 Index = 1; Index < Argc; Index++)
	{
		if (! FCString::Strcmp(*InParam, Argv[Index]))
		{
			if (Index + 1 < Argc)
			{
				OutValue = Argv[Index + 1];
			}
		}
	}
}

bool HasParameter(int32 Argc, TCHAR* Argv[], const FString& InParam)
{
	for (int32 Index = 1; Index < Argc; Index++)
	{
		if (!FCString::Strcmp(*InParam, Argv[Index]))
		{
			return true;
		}
	}
	return false;
}

int32 Main(int32 Argc, TCHAR * Argv[])
{
	UE_SET_LOG_VERBOSITY(LogInterchangeWorker, Verbose);

	FString ResultFolder, ServerPID, ServerPort, InterchangeDispatcherVersion;
	GetParameter(Argc, Argv, "-ServerPID", ServerPID);
	GetParameter(Argc, Argv, "-ServerPort", ServerPort);
	GetParameter(Argc, Argv, "-InterchangeDispatcherVersion", InterchangeDispatcherVersion);
	GetParameter(Argc, Argv, "-ResultFolder", ResultFolder);

	int32 Major = 0;
	int32 Minor = 0;
	int32 Patch = 0;
	bool bLWCDisabled = true;

	FString WorkerVersionError;
	if (!UE::Interchange::DispatcherCommandVersion::FromString(InterchangeDispatcherVersion, Major, Minor, Patch, bLWCDisabled))
	{
		WorkerVersionError = TEXT("Incompatible interchange dispatcher version string command argument.");
		WorkerVersionError += TEXT(" Editor Version: [");
		WorkerVersionError += InterchangeDispatcherVersion;
		WorkerVersionError += TEXT("] Worker Version: [");
		WorkerVersionError += UE::Interchange::DispatcherCommandVersion::ToString();
		WorkerVersionError += TEXT("]");
		UE_LOGF(LogInterchangeWorker, Error, "%ls", *WorkerVersionError);
	}

 	if (!UE::Interchange::DispatcherCommandVersion::IsAPICompatible(Major, Minor, Patch, bLWCDisabled))
 	{
		WorkerVersionError = TEXT("Incompatible interchange dispatcher API version. Please recompile InterchangeWorker target.");
		WorkerVersionError += TEXT(" Editor Version: [");
		WorkerVersionError += InterchangeDispatcherVersion;
		WorkerVersionError += TEXT("] Worker Version: [");
		WorkerVersionError += UE::Interchange::DispatcherCommandVersion::ToString();
		WorkerVersionError += TEXT("]");
 		UE_LOGF(LogInterchangeWorker, Error, "%ls", *WorkerVersionError);
 	}

	//FInterchangeWorkerImpl Scope
	{
		FInterchangeWorkerImpl Worker(FCString::Atoi(*ServerPID), FCString::Atoi(*ServerPort), ResultFolder);
		Worker.Run(WorkerVersionError);
	}

	if (!WorkerVersionError.IsEmpty())
	{
		return EXIT_FAILURE;
	}

	return EXIT_SUCCESS;
}

#if PLATFORM_WINDOWS
int32 Filter(uint32 Code, struct _EXCEPTION_POINTERS *Ep)
{
	return EXCEPTION_EXECUTE_HANDLER;
}

// __try cannot share a function with objects that have destructors.
static int32 GuardedMain(int32 ArgC, TCHAR* ArgV[])
{
	__try
	{
		return Main(ArgC, ArgV);
	}
	__except (Filter(GetExceptionCode(), GetExceptionInformation()))
	{
		return EXIT_FAILURE;
	}
}
#endif //#if PLATFORM_WINDOWS

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::MainLoop;

	FContext Context(ArgC, ArgV);
	// Statics such as the sparse delegate listener only skip the object array when exit is requested.
	ON_SCOPE_EXIT { FPlatformMisc::RequestExit(false); };
	FLoop Loop(Context);
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

#if PLATFORM_WINDOWS
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	_set_abort_behavior(0, _WRITE_ABORT_MSG);
	return GuardedMain(ArgC, ArgV);
#else // PLATFORM_WINDOWS
	return Main(ArgC, ArgV);
#endif // PLATFORM_WINDOWS
}
