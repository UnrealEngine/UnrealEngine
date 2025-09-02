// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGDataVisualization.h"
#include "DataVisualizations/PCGSpatialDataVisualization.h"
#include "PCGMegaPlantData.h"

class AActor;
class UPCGData;
struct FPCGContext;

DECLARE_DELEGATE_ThreeParams(FMegaPlantRenderCallback, const FManagedArrayCollection&, FPCGSceneSetupParams&, FBoxSphereBounds&);

class FPCGMegaPlantDataVisualization : public IPCGSpatialDataVisualization
{
public:
	FPCGMegaPlantDataVisualization();
	
	// ~Begin IPCGDataVisualization interface
	virtual void ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data, AActor* TargetActor) const override;
	virtual FPCGSetupSceneFunc GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const override;
	// ~End IPCGDataVisualization interface

protected:
	TMap<EMegaPlantRenderType, FMegaPlantRenderCallback> RenderMap;
	
	void RegisterVisualizations();

	void MeshRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void SkeletonRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void FoliageRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void BonesRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
};

DECLARE_LOG_CATEGORY_EXTERN(LogMegaPlantDataVisualization, Log, All);