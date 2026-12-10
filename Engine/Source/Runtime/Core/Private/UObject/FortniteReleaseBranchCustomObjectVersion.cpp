// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "UObject/FortniteReleaseBranchCustomObjectVersion.h"

TMap<FGuid, FGuid> FFortniteReleaseBranchCustomObjectVersion::GetSystemGuids()
{
	TMap<FGuid, FGuid> SystemGuids;
	const FDevSystemGuids& DevGuids = FDevSystemGuids::Get();

	SystemGuids.Add(DevGuids.Niagara_LatestScriptCompileVersion, FGuid("213B319D239D438C82A946BB164152DE"));
	SystemGuids.Add(DevGuids.SkeletalMeshDerivedDataVersion, FGuid("84A80681A98747F3BD0C2257703712D6"));
	SystemGuids.Add(DevGuids.MaterialTranslationDDCVersion, FGuid("A21959271D1849E6A57DC05F16BA10F3"));
	SystemGuids.Add(DevGuids.GLOBALSHADERMAP_DERIVEDDATA_VER, FGuid("96CB799DEE2A43998C666DC701A3F232"));
	SystemGuids.Add(DevGuids.MATERIALSHADERMAP_DERIVEDDATA_VER, FGuid("84C5105256CD480BAFB21570F67112DC"));
	SystemGuids.Add(DevGuids.STATICMESH_DERIVEDDATA_VER, FGuid("C3F59BCDA9C84065BCF3A91BA0533B0E"));
	SystemGuids.Add(DevGuids.NANITE_DERIVEDDATA_VER, FGuid("2A6C3CB2933840498122C6B81BDCB33D"));
	return SystemGuids;
}
