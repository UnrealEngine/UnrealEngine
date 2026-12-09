// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2E/MTFTravelPrediction.h"
#include "UObject/NameTypes.h"

struct FMTFResolvedRoleConfig;

namespace UE::MTF::E2E
{
	extern const FName NAME_Server;

	// Per-client role tag: Client0, Client1, ... Backend keys advertisement / handshake / connect by this.
	FName ClientRoleName(int32 ClientIndex);

	// -MTF.E2E.VisibleClient or -MTF.E2E.VisibleClientArgs="...": client workers run in a shown window with the default RHI, to watch
	// and record them. The args (e.g. -FullScreen, or -windowed -ResX= -ResY=) go before the suite's client args, so a suite's -NullRHI
	// still wins; MTF adds no window args itself. Process wide: applies to every MultiProcess suite in the run, counts as
	// -MTF.E2E.WorkerRendering=1 (so the host needs a GPU), and co-session clients are never adopted. The args stay in the controller's
	// own command line, where FParse sees them too (e.g. -ResX= or -ExecCmds= also apply to the controller).
	bool IsVisibleClientRequested();

	FString GetVisibleClientArgs();

	// Folds -MTF.E2E.VisibleClient and its args into a claim identity, so a visible client never claims a hidden worker or one with other window args
	FGuid FoldVisibleClientIntoConfigGuid(const FGuid& ConfigGuid);

	// -MTF.E2E.PrewarmRenderingClients=<i>[,<j>...]: the warm pool launches these clients with -RenderOffScreen and stamps the pool with the
	// identity of a suite whose listed clients render, so such a suite claims the warm workers. Sorted, unique; empty with a warning when the host has no renderer.
	const TArray<int32>& GetPrewarmRenderingClients();

	// -MTF.E2E.PrewarmClients=N: client workers the warm pool launches at startup, Client0 to ClientN-1. Default 1. At most
	// 1 + MaxConcurrentWarmAdditionalClients (UMTFTimeoutSettings), and 1 with a warning for a value that isn't a whole number.
	int32 GetPrewarmClientCount();

	// The parse behind GetPrewarmClientCount, for the value of -MTF.E2E.PrewarmClients= and the MaxConcurrentWarmAdditionalClients setting
	int32 ParsePrewarmClientCount(const FString& Value, int32 MaxAdditionalClients);

	// Workers do not inherit the controller's command line, so a per-run bus (-UDPMESSAGING_TRANSPORT_MULTICAST=<group>:<port>, a port no other run uses)
	// is forwarded to every worker line. Returns the arg quoted with a leading blank, or empty. -MTF.E2E.ForwardMessagingArgs=0 turns it off.
	FString BuildForwardedMessagingArgs(const TCHAR* CommandLine);

	FString GetWorkerExecutable(FName RoleTag);

	FString GetWorkerExecutable(FName RoleTag, const FMTFResolvedRoleConfig& Resolved);

	FString BuildServerURL(const FMTFResolvedRoleConfig& Resolved);

	FString BuildServerCmdline(const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraServerArgs = FString());

	FString BuildClientCmdline(int32 ClientIndex, const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraClientArgs = FString());

	FString BuildPreSpawnServerCmdline(const FGuid& SessionGuid);

	FString BuildPreSpawnClientCmdline(int32 ClientIndex, const FGuid& SessionGuid);

	FString BuildOnDemandClientCmdline(int32 ClientIndex, const FGuid& SessionGuid);
}
