// Copyright Epic Games, Inc. All Rights Reserved.

static void AppendRestrictedFortniteMainStreamObjectVersionGuids(TMap<FGuid, FGuid>& SystemGuids)
{
	// Guids added here are expected to only be bumped after careful consideration of the
	// patch effects.
	const FDevSystemGuids& DevGuids = FDevSystemGuids::Get();
	SystemGuids.Add(DevGuids.NANITE_DERIVEDDATA_VER, FGuid("ACF98184978742A592537DA223A1E6BE"));
	SystemGuids.Add(DevGuids.SkeletalMeshDerivedDataVersion, FGuid("F08EDFD3CD9F4CEFA5F9935DEAAD81CF"));
	SystemGuids.Add(DevGuids.STATICMESH_DERIVEDDATA_VER, FGuid("3ABF32149F9D4D838750368AB95573BE"));
}
