// Copyright Epic Games, Inc. All Rights Reserved.

static void AppendRestrictedUE5MainStreamObjectVersionGuids(TMap<FGuid, FGuid>& SystemGuids)
{
	// Guids added here are expected to only be bumped after careful consideration of the
	// patch effects.
	const FDevSystemGuids& DevGuids = FDevSystemGuids::Get();
	SystemGuids.Add(DevGuids.NANITE_DERIVEDDATA_VER, FGuid("49D2EF76967340EFB22F2F398E4DDDDD"));
	SystemGuids.Add(DevGuids.SkeletalMeshDerivedDataVersion, FGuid("D107D9EFBABA44B3B404E1D77243F3DD"));
	SystemGuids.Add(DevGuids.STATICMESH_DERIVEDDATA_VER, FGuid("98F7D79A5811013825E75BBCC41ED3E9"));
}
