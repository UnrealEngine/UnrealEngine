// Copyright Epic Games, Inc. All Rights Reserved.

#include <CoreGlobals.h>
#include <HAL/ExceptionHandling.h>
#include <HAL/LowLevelMemTracker.h>
#include <HAL/Platform.h>
#include <HAL/PlatformCrashContext.h>
#include <HAL/PlatformMisc.h>
#include <LaunchEngineLoop.h>
#include <Modules/ModuleManager.h>
#include <Misc/OutputDeviceError.h>
#include <Misc/ScopeExit.h>

#include <RequiredProgramMainCPPInclude.h>

IMPLEMENT_APPLICATION(IasTool, "IasTool");

////////////////////////////////////////////////////////////////////////////////
namespace UE::IoStore::Tool {

int32 Main(int32, TCHAR*[]);

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
static int32 IasToolMain(int32 ArgC, TCHAR* ArgV[])
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	if (int Ret = GEngineLoop.PreInit(ArgC, ArgV, TEXT("-stdout")); Ret != 0)
	{
		return Ret;
	}

	ON_SCOPE_EXIT {
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	return UE::IoStore::Tool::Main(ArgC, ArgV);
}

////////////////////////////////////////////////////////////////////////////////
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	GAlwaysReportCrash = true;

	int32 ReturnCode = 0;
#if PLATFORM_WINDOWS && !PLATFORM_SEH_EXCEPTIONS_DISABLED
	__try
#endif // PLATFORM_WINDOWS && !PLATFORM_SEH_EXCEPTIONS_DISABLED
	{
		/** On unix based platforms this installs signal handlers that log the callstack. Program targets do not write a crash report there. */
		FPlatformCrashContext::SetHandler(nullptr);

		GIsGuarded = 1;
		ReturnCode = IasToolMain(ArgC, ArgV);
		GIsGuarded = 0;
	}
#if PLATFORM_WINDOWS && !PLATFORM_SEH_EXCEPTIONS_DISABLED
	__except (ReportCrash(GetExceptionInformation()))
	{
		ReturnCode = -1;

		/** GError is not set until PreInit initializes the output devices */
		if (GError)
		{
			GError->HandleError();
		}

		FPlatformMisc::RequestExit(true, TEXT("IasTool.ExceptionHandler"));
	}
#endif // PLATFORM_WINDOWS && !PLATFORM_SEH_EXCEPTIONS_DISABLED

	return ReturnCode;
}
