// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCO/Plugins/IMutableClothingModule.h"


class MUTABLECLOTHING_API FMutableClothingModule : public IMutableClothingModule
{
public:
	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// IMutableClothingModule interface
	virtual bool UpdateClothSimulationLOD(
			int32 InSimulationLODIndex,	
			UClothingAssetCommon& InOutClothingAsset,
			TConstArrayView<TArrayView<FMeshToMeshVertData>> InOutAttachedLODsRenderData) override;

	virtual void FixLODTransitionMappings(
			int32 InSimulationLODIndex, 
			UClothingAssetCommon& InOutClothingAsset) override;
};
