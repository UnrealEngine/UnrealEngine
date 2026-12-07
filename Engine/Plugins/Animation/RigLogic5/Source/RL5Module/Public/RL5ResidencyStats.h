// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"

class UDNA3Asset;

// What a DNA3 asset's rig holds now, as a.RigLogic5.ListResidencies prints it.
struct FRL5ResidencyStats
{
	// The finest mesh LOD a node told in use within the eviction delay; INDEX_NONE where none is.
	int32 FinestMeshLODInUse = INDEX_NONE;
	// The finest rig LOD the rig evaluates; INDEX_NONE where no rig stands.
	int32 FirstResidentRigLOD = INDEX_NONE;
	int32 NumRigLODs = 0;
	bool bTaskInFlight = false;
	bool bFetchInFlight = false;
};

namespace UE::RL5Module
{
	// Unset where the asset has no residency. Game thread.
	RL5MODULE_API TOptional<FRL5ResidencyStats> GetResidencyStats(const UDNA3Asset& Asset);
}
