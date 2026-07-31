// Copyright Epic Games, Inc. All Rights Reserved.
#include "UObject/FortniteMainBranchObjectVersion.h"

#include "FortniteMainBranchObjectVersion_Restricted.inl"

TMap<FGuid, FGuid> FFortniteMainBranchObjectVersion::GetSystemGuids()
{
	TMap<FGuid, FGuid> SystemGuids;
	const FDevSystemGuids& DevGuids = FDevSystemGuids::Get();

	SystemGuids.Add(DevGuids.GLOBALSHADERMAP_DERIVEDDATA_VER, FGuid("9E525EA2C729401995969FEE0ED4E28F"));
	SystemGuids.Add(DevGuids.LANDSCAPE_MOBILE_COOK_VERSION, FGuid("32D02EF867C74B71A0D4E0FA41392732"));
	SystemGuids.Add(DevGuids.MATERIALSHADERMAP_DERIVEDDATA_VER, FGuid("7B1C0A64D9F44E1FA0C5E2B33D8746C2"));
	SystemGuids.Add(DevGuids.NIAGARASHADERMAP_DERIVEDDATA_VER, FGuid("6FCF66EC940C441A845F5D5A041F5FF6"));
	SystemGuids.Add(DevGuids.Niagara_LatestScriptCompileVersion, FGuid("71CB8C9B13DE1842AB44D737AC5A515D"));
	SystemGuids.Add(DevGuids.MaterialTranslationDDCVersion, FGuid("F26CE52F32E5485198C4D8672D518A02"));

	// These GUIDs are in AppendRestrictedFortniteMainStreamObjectVersionGuids as they should rarely be changed.
	//SystemGuids.Add(DevGuids.NANITE_DERIVEDDATA_VER, FGuid("ACF98184978742A592537DA223A1E6BE"));
	//SystemGuids.Add(DevGuids.SkeletalMeshDerivedDataVersion, FGuid("C998F2F3B2884A02B7E290B8C25835F0"));
	//SystemGuids.Add(DevGuids.STATICMESH_DERIVEDDATA_VER, FGuid("3ABF32149F9D4D838750368AB95573BE"));
		
	AppendRestrictedFortniteMainStreamObjectVersionGuids(SystemGuids);
	return SystemGuids;
}
