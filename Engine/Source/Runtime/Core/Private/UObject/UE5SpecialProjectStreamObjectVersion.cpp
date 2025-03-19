// Copyright Epic Games, Inc. All Rights Reserved.
#include "UObject/UE5SpecialProjectStreamObjectVersion.h"
#include "UObject/DevObjectVersion.h"
#include "Containers/Map.h"
#include "Misc/Guid.h"


TMap<FGuid, FGuid> FUE5SpecialProjectStreamObjectVersion::GetSystemGuids()
{
	TMap<FGuid, FGuid> SystemGuids;
	const FDevSystemGuids& DevGuids = FDevSystemGuids::Get();

	SystemGuids.Add(DevGuids.SkeletalMeshDerivedDataVersion, FGuid("5D7013CA-0F57-48ED-A81F-CBE3038DDBBA"));

	return SystemGuids;
}
