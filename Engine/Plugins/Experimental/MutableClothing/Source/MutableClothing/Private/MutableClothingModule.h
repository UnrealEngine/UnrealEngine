// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCO/Plugins/IMutableClothingModule.h"
#include "Logging/LogMacros.h"


MUTABLECLOTHING_API DECLARE_LOG_CATEGORY_EXTERN(LogMutableClothing, Log, All);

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
