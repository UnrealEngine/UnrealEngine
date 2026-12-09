// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGDataVisualization.h"

#include "DataTypes/PVData.h"

#include "DataVisualizations/PCGSpatialDataVisualization.h"

class AActor;
class UPCGData;
struct FPCGContext;
struct FPVLODData;

/** Everything a renderer needs for one draw pass over the inspected data. */
struct FPVRenderContext
{
	/** The data being inspected. Never null. */
	const UPVData* Data = nullptr;

	/** Settings of the node being inspected. May be null. */
	const UPCGSettingsInterface* Settings = nullptr;

	/** The original pre-meshing skeleton, or the debug collection. Always valid. */
	TSharedPtr<const FManagedArrayCollection> SourceCollection;

	/** The LOD being drawn. Null for data that has none. */
	const FPVLODData* LOD = nullptr;

	/** Index of LOD within this data's own LOD array, or INDEX_NONE when LOD is null. */
	int32 LODIndex = INDEX_NONE;

	/** The collection holding skeleton, branch, foliage and details data for the drawn LOD. */
	TSharedPtr<const FManagedArrayCollection> GetSkeletonCollection() const;
};

DECLARE_DELEGATE_ThreeParams(FPVRenderCallback, const FPVRenderContext&, FPCGSceneSetupParams&, FBoxSphereBounds&);

class FPVDataVisualization : public IPCGSpatialDataVisualization
{
public:
	FPVDataVisualization();

	// ~Begin IPCGDataVisualization interface
	virtual void ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data, AActor* TargetActor) const override;
	virtual FPCGSetupSceneFunc GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const override;
	// ~End IPCGDataVisualization interface

protected:
	TMap<EPVRenderType, FPVRenderCallback> RenderMap;

	void RegisterVisualizations();

	void MeshRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void SkeletonRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void FoliageRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void BonesRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void FoliageGridRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void FoliageAttachmentPointsRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void SeedRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void TexturesRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void GrowerLeavesRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void GrafterPaletteGridRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void PlantProfileRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void SetupBoundingBoxOnly(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);

	void MeshImportedOnlyRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void MeshGeneratedOnlyRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void MeshBlendOnlyRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);
	void MeshPartsDebugColorRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds);

	// Shared implementation for the four renderers above. FilterType unset renders every part flat-colored
	// by type (debug view, no real materials); set, renders only that part's geometry with real materials.
	void MeshPartsRenderer(const FPVRenderContext& Context, FPCGSceneSetupParams& InOutParams, FBoxSphereBounds& OutBounds,
	                       TOptional<EPVMeshPartType> FilterType);
};

DECLARE_LOG_CATEGORY_EXTERN(LogProceduralVegetationDataVisualization, Log, All);