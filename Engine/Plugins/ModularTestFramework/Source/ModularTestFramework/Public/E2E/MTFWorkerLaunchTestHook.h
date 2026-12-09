// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"

#if !UE_BUILD_SHIPPING

namespace UE::MTF::E2E
{
	// Test seams over the worker launch strategy. Each forwards to the private function of the same name without ForTest and changes nothing.
	MODULARTESTFRAMEWORK_API bool IsVisibleClientRequestedForTest();

	MODULARTESTFRAMEWORK_API FString BuildPreSpawnServerCmdlineForTest(const FGuid& SessionGuid);

	MODULARTESTFRAMEWORK_API FString BuildPreSpawnClientCmdlineForTest(int32 ClientIndex, const FGuid& SessionGuid);

	// The args every direct-launched worker line ends with (hidden, no online services), for role RoleName.
	MODULARTESTFRAMEWORK_API FString BuildCommonWorkerArgsForTest(const FGuid& SessionGuid, const FString& RoleName);

	// BuildForwardedMessagingArgs for a given command line, not the process's.
	MODULARTESTFRAMEWORK_API FString BuildForwardedMessagingArgsForTest(const FString& CommandLine);

	// BuildWorkerEmulationArgs for the server (bServer) or client role and a given command line: the frame cap and net emulation args of that role.
	MODULARTESTFRAMEWORK_API FString BuildWorkerEmulationArgsForTest(bool bServer, const FString& CommandLine);

	// The args for one -MTF.E2E.<Role>WorkerFrameCap= value, or empty for 0 or an invalid value.
	MODULARTESTFRAMEWORK_API FString BuildWorkerFrameCapArgsForTest(const FString& Value);

	// The t.MaxFPS a worker line carries (the last -ini:Engine:[SystemSettings]:t.MaxFPS=), or 0 when absent or not 1 to 1000.
	MODULARTESTFRAMEWORK_API float ParseWorkerFrameCapForTest(const FString& CommandLine);

	// The args for one -MTF.E2E.<Role>WorkerNetEmulation= value: each valid PktName=Value setting as an engine arg.
	MODULARTESTFRAMEWORK_API FString BuildWorkerNetEmulationArgsForTest(const FString& Value);

	// The -MTF.E2E.PrewarmClients=<Value> parse with the cap 1 + MaxAdditionalClients (MaxConcurrentWarmAdditionalClients), without the command line or settings lookup.
	MODULARTESTFRAMEWORK_API int32 ParsePrewarmClientCountForTest(const FString& Value, int32 MaxAdditionalClients);

	// The parts of a role's resolved launch config that change a direct-launched worker line. The game mode is always the framework default.
	struct FWorkerLaunchSpecForTest
	{
		FString Map = TEXT("/Engine/Maps/Entry");
		bool bExternalSession = false;
		bool bOnlineServices = false;
		bool bRendering = false;
		FString WorkerExecutable;
		FString WorkerBaseDir;
	};

	MODULARTESTFRAMEWORK_API FString BuildServerCmdlineForTest(const FGuid& SessionGuid, const FWorkerLaunchSpecForTest& Spec, const FString& ExtraServerArgs);

	MODULARTESTFRAMEWORK_API FString BuildClientCmdlineForTest(int32 ClientIndex, const FGuid& SessionGuid, const FWorkerLaunchSpecForTest& Spec, const FString& ExtraClientArgs);

	MODULARTESTFRAMEWORK_API FString BuildOnDemandClientCmdlineForTest(int32 ClientIndex, const FGuid& SessionGuid);
}

#endif
