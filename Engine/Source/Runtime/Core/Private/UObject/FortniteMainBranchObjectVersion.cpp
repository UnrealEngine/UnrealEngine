// Copyright Epic Games, Inc. All Rights Reserved.
#include "UObject/FortniteMainBranchObjectVersion.h"

#include "FortniteMainBranchObjectVersion_Restricted.inl"

TMap<FGuid, FGuid> FFortniteMainBranchObjectVersion::GetSystemGuids()
{
	TMap<FGuid, FGuid> SystemGuids;
	const FDevSystemGuids& DevGuids = FDevSystemGuids::Get();

	SystemGuids.Add(DevGuids.GLOBALSHADERMAP_DERIVEDDATA_VER, FGuid("AC1598EDDDFE4AF08F4A0D4BE9C49A07"));
	SystemGuids.Add(DevGuids.LANDSCAPE_MOBILE_COOK_VERSION, FGuid("32D02EF867C74B71A0D4E0FA41392732"));
	SystemGuids.Add(DevGuids.MATERIALSHADERMAP_DERIVEDDATA_VER, FGuid("A3A560C4A1F24DFF984CB49B0B7454C9"));
	SystemGuids.Add(DevGuids.NIAGARASHADERMAP_DERIVEDDATA_VER, FGuid("B83BB3DB484149E19C98154D1FEAA581"));
	SystemGuids.Add(DevGuids.Niagara_LatestScriptCompileVersion, FGuid("71CB8C9B13DE1842AB44D737AC5A515D"));
	SystemGuids.Add(DevGuids.MaterialTranslationDDCVersion, FGuid("3841D7DAF67B47FB8AD1EC490F1B2878"));

	// These GUIDs are in AppendRestrictedFortniteMainStreamObjectVersionGuids as they should rarely be changed.
	//SystemGuids.Add(DevGuids.NANITE_DERIVEDDATA_VER, FGuid("ACF98184978742A592537DA223A1E6BE"));
	//SystemGuids.Add(DevGuids.SkeletalMeshDerivedDataVersion, FGuid("C998F2F3B2884A02B7E290B8C25835F0"));
	//SystemGuids.Add(DevGuids.STATICMESH_DERIVEDDATA_VER, FGuid("3ABF32149F9D4D838750368AB95573BE"));
		
	AppendRestrictedFortniteMainStreamObjectVersionGuids(SystemGuids);
	return SystemGuids;
}
