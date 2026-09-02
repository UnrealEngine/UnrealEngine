// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindSettings.h"

#include "NiagaraDataChannelAsset.h"
#include "NiagaraSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DynamicWindSettings)

double FDynamicWindGridLevelParameters::GetCellSize() const
{
	const double MaxExtent = FMath::Max3(WorldSize.X, WorldSize.Y, WorldSize.Z);
	return MaxExtent / static_cast<double>(FMath::Max(1, ResolutionMaxAxis));
}

UDynamicWindSettings::UDynamicWindSettings()
{
	WindGridNiagaraSystem = TSoftObjectPtr<UNiagaraSystem>(
		FSoftObjectPath(TEXT("/DynamicWind/Niagara/Systems/Grid3D_Gas_Wind.Grid3D_Gas_Wind")));

	WindInjectionNDC = TSoftObjectPtr<UNiagaraDataChannelAsset>(
		FSoftObjectPath(TEXT("/DynamicWind/Niagara/DataChannels/NDC_WindInjection.NDC_WindInjection")));
}

FName UDynamicWindSettings::GetCategoryName() const
{
	return FName("Plugins");
}
