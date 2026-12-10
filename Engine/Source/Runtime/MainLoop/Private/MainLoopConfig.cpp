// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoopConfig.h"

#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigUtilities.h"
#include "Misc/DelayedAutoRegister.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

namespace UE::MainLoop
{

void InitConfig()
{
	SCOPED_BOOT_TIMING("FConfigCacheIni::InitializeConfigSystem");
	LLM_SCOPE(ELLMTag::ConfigSystem);
	FConfigCacheIni::InitializeConfigSystem();
}

void ApplyBootConfig()
{
	{
		SCOPED_BOOT_TIMING("ConfigUtilities::ApplyCVarsFromBootHotfix");
		// Apply boot hotfixes
		UE::ConfigUtilities::ApplyCVarsFromBootHotfix();
	}

#if PLATFORM_WINDOWS
	{
		SCOPED_BOOT_TIMING("ApplyWindowsCompatConfigRules");
		FWindowsPlatformMisc::ApplyWindowsCompatConfigRules();
	}
#endif // PLATFORM_WINDOWS

	// Apply config driven presets
	FTraceAuxiliary::InitializePresets(FCommandLine::Get());

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::IniSystemReady);
}

void ExitConfig()
{
	if (GConfig)
	{
		GConfig->Exit();
		delete GConfig;
		GConfig = nullptr;
	}
}

} // namespace UE::MainLoop
