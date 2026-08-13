// Copyright Epic Games, Inc. All Rights Reserved.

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

	FString GetWorkerExecutable(FName RoleTag);

	FString GetWorkerExecutable(FName RoleTag, const FMTFResolvedRoleConfig& Resolved);

	FString BuildServerURL(const FMTFResolvedRoleConfig& Resolved);

	FString BuildServerCmdline(const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraServerArgs = FString());

	FString BuildClientCmdline(int32 ClientIndex, const FGuid& SessionGuid, const FMTFResolvedRoleConfig& Resolved, const FString& ExtraClientArgs = FString());

	FString BuildPreSpawnServerCmdline(const FGuid& SessionGuid);

	FString BuildPreSpawnClientCmdline(int32 ClientIndex, const FGuid& SessionGuid);

	FString BuildOnDemandClientCmdline(int32 ClientIndex, const FGuid& SessionGuid);
}
