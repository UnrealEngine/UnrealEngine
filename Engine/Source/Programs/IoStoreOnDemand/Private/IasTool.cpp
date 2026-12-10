// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <CoreGlobals.h>
#include <HAL/ExceptionHandling.h>
#include <HAL/Platform.h>
#include <HAL/PlatformCrashContext.h>
#include <HAL/PlatformMisc.h>
#include <Misc/CommandLine.h>
#include <Modules/ModuleManager.h>
#include <Misc/OutputDeviceError.h>
#include <Misc/ScopeExit.h>

#include <MainLoopSteps.inl> // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(IasTool, "IasTool");

////////////////////////////////////////////////////////////////////////////////
namespace UE::IoStore::Tool {

int32 Main(int32, TCHAR*[]);

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
static int32 IasToolMain(int32 ArgC, TCHAR* ArgV[])
{
	using namespace UE::MainLoop;

	FContext Context(FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, TEXT("-stdout")));
	FLoop Loop(Context);
	AddProgramSteps(Loop, { Steps::PluginsPostConfigInit });
	if (!Loop.Init())
	{
		return Context.GetExitCode();
	}

	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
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
