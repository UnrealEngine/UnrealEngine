// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DatasmithCADWorker.h"
#include "DatasmithCADWorkerImpl.h"

#include "CADInterfacesModule.h"
#include "CADToolsModule.h"

#ifdef USE_TECHSOFT_SDK
#include "TechSoftInterface.h"
#endif

#include "Modules/ModuleManager.h"
#include "Windows/WindowsHWrapper.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(DatasmithCADWorker, "DatasmithCADWorker");
DEFINE_LOG_CATEGORY(LogDatasmithCADWorker);

#define EXIT_MISSING_CAD_MODULE 2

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
	UE_SET_LOG_VERBOSITY(LogDatasmithCADWorker, Verbose);

#if !defined(USE_TECHSOFT_SDK)
	UE_LOGF(LogDatasmithCADWorker, Error, "Missing CAD module. DatasmithCADWorker is not functional.");
	return EXIT_MISSING_CAD_MODULE;
#else

	FString ServerPID;
	FString ServerPort;
	FString CacheDirectory;
	FString CacheVersion;
	FString EnginePluginsPath;
	GetParameter(Argc, Argv, "-ServerPID", ServerPID);
	GetParameter(Argc, Argv, "-ServerPort", ServerPort);
	GetParameter(Argc, Argv, "-CacheDir", CacheDirectory);
	GetParameter(Argc, Argv, "-CacheVersion", CacheVersion);
	GetParameter(Argc, Argv, "-EnginePluginsDir", EnginePluginsPath);

	if (!CADLibrary::TechSoftInterface::TECHSOFT_InitializeKernel(*EnginePluginsPath))
	{
		UE_LOGF(LogDatasmithCADWorker, Error, "TechSoft interface cannot be initialized. CADInterfaces module is not available.");
		return EXIT_FAILURE;
	}

	if (ICADInterfacesModule::Get().GetAvailability() != ECADInterfaceAvailability::Available)
	{
		UE_LOGF(LogDatasmithCADWorker, Error, "CADInterfaces module is not available.");
		return EXIT_FAILURE;
	}

	int32 EditorCacheVersion = FCString::Atoi(*CacheVersion);
	int32 WorkerCacheVersion = FCADToolsModule::Get().GetCacheVersion();
	if (EditorCacheVersion != 0 && EditorCacheVersion != WorkerCacheVersion)
	{
		UE_LOGF(LogDatasmithCADWorker, Error, "Incompatible cache systems. Please recompile DatasmithCADWorker target.");
		return EXIT_FAILURE;
	}

	FDatasmithCADWorkerImpl Worker(FCString::Atoi(*ServerPID), FCString::Atoi(*ServerPort), EnginePluginsPath, CacheDirectory);
	Worker.Run();

	FDatasmithCADWorkerImpl::bProcessIsRunning = false;

	return EXIT_SUCCESS;
#endif // USE_TECHSOFT_SDK
}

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
		FDatasmithCADWorkerImpl::bProcessIsRunning = false;
		return EXIT_FAILURE;
	}
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	using namespace UE::MainLoop;

	FContext Context(ArgC, ArgV);
	FLoop Loop(Context);
	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	_set_abort_behavior(0, _WRITE_ABORT_MSG);
	const int32 Result = GuardedMain(ArgC, ArgV);

	Loop.Exit();
	FPlatformMisc::RequestExit(true);

	return Result;
}
