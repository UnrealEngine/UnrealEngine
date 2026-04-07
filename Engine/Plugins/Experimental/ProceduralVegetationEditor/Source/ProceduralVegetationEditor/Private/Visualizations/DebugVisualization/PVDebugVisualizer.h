// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Helpers/PVUtilities.h"

#include "PVDebugVisualizationBase.h"

#include "DataTypes/PVData.h"

struct FManagedArrayCollection;
struct FPVVisualizationSettings;
class FPVDebugVisualizationBase;
struct FPCGSceneSetupParams;
class UPVData;

struct FVisualizerDrawContext
{
	FVisualizerDrawContext(const FManagedArrayCollection& InCollection, const FPVVisualizationSettings& InSettings, FPCGSceneSetupParams& InSceneParams);
	const FManagedArrayCollection& Collection;
	const FPVVisualizationSettings& VisualizationSettings;
	FPCGSceneSetupParams& SceneSetupParams;
};

class FPVDebugVisualizer
{
public:
	static void Draw(const UPVData* InData, FPCGSceneSetupParams& InOutParams, bool bDrawVisualizationCollections = false);
	static void DrawDebugParams(const UPVData* InData, FPCGSceneSetupParams& InOutParams);

private:
	static void VisualizeDebuggerParam(
		FPCGSceneSetupParams& InOutParams,
		const FPVParamDebuggerSettings& Settings,
		UPVLineBatchComponent* LineBatcher,
		FLinearColor Color,
		FBox& BoundingBox
	);

	static FPVDebugVisualizationPtr CreateVisualizer(const FPVVisualizationSettings& InSettings);
};
