// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowFunctionProperty.h"
#include "DataflowNodes/DeformableAssetAnyType.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "ChaosDeformableGeometryCacheGenerationNode.generated.h"

class UChaosCacheCollection;
class UDeformableAsset;
class UGeometryCache;
class USkeletalMesh;
class UStaticMesh;

/**
 * Authoring node for deformable geometry caches. It embeds a render mesh into the deformable's soft bodies (bindings stored
 * on this node, not the deformable asset) and bakes a geometry cache from a recorded simulation cache, deforming the render
 * mesh through those bindings. Generation drives the open Dataflow editor's preview simulation scene.
 */
USTRUCT(Meta = (Experimental, DataflowDeformable))
struct FChaosDeformableGeometryCacheGenerationNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableGeometryCacheGenerationNode, "DeformableGeometryCacheGeneration", "Deformable", "Geometry Cache Generation")

public:
	FChaosDeformableGeometryCacheGenerationNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual void OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~ End FDataflowNode interface

	/** Bake the geometry cache from the live preview simulation (driven by the Generate Geometry Cache button). */
	void GenerateGeometryCacheImpl(UE::Dataflow::FContext& Context);

	/** Open a save dialog and create a blank geometry cache asset, assigning it to GeometryCacheAsset (driven by the New Geometry Cache button). */
	void NewGeometryCacheImpl(UE::Dataflow::FContext& Context);

	/** Copy the cache collection, frame rate, time range, and geometry cache from the preview scene into this node (driven by the Refresh From Preview button). */
	void RefreshFromPreviewImpl(UE::Dataflow::FContext& Context);

	/** Recompute BindingsStatus and the node title color by checking NodeBindings against the current mesh and asset. */
	void UpdateBindingsStatus(UE::Dataflow::FContext& Context);

	/** Resolve the deformable asset to bind/bake against: the preview scene's asset when bUseCurrentAsset, otherwise the assigned DeformableAsset. */
	UDeformableAsset* ResolveDeformableAsset() const;

	/** Bake against the deformable asset the preview scene is simulating. Disable to bind/bake an arbitrary assigned asset. */
	UPROPERTY(EditAnywhere, Category = "Deformable")
	bool bUseCurrentAsset = true;

	/** The deformable asset to bind/bake against when not using the preview scene's current asset. */
	UPROPERTY(EditAnywhere, Category = "Deformable", meta = (EditCondition = "!bUseCurrentAsset"))
	TObjectPtr<UDeformableAsset> DeformableAsset = nullptr;

	/** Optional source soft body (cloth or flesh) to bind the render mesh to. When unconnected, the best-matching piece is chosen automatically. */
	UPROPERTY(meta = (DataflowInput))
	FDeformableSupportedAssetOrArrayAnyType TargetAsset;

	/** Static render mesh to embed and bake (mutually exclusive with Skeletal Mesh). */
	UPROPERTY(EditAnywhere, Category = "Embedded Render Mesh", meta = (DataflowInput, DisplayName = "Embedded Static Mesh", EditCondition = "SkeletalMeshIn == nullptr"))
	TObjectPtr<const UStaticMesh> StaticMeshIn = nullptr;

	/** Skeletal render mesh to embed and bake (mutually exclusive with Static Mesh). */
	UPROPERTY(EditAnywhere, Category = "Embedded Render Mesh", meta = (DataflowInput, DisplayName = "Embedded Skeletal Mesh", EditCondition = "StaticMeshIn == nullptr"))
	TObjectPtr<const USkeletalMesh> SkeletalMeshIn = nullptr;

	/** Project render vertices that fall outside the simulation mesh onto its surface. */
	UPROPERTY(EditAnywhere, Category = "Render Mesh - Deformable Asset Binding")
	bool bDoSurfaceProjection = true;

	/** Search radius for the surface projection fallback. */
	UPROPERTY(EditAnywhere, Category = "Render Mesh - Deformable Asset Binding", meta = (EditCondition = "bDoSurfaceProjection == true"))
	float SurfaceProjectionSearchRadius = 1.f;

	/** Adopt still-unbound render vertices from their bound neighbors (flesh tet targets only). */
	UPROPERTY(EditAnywhere, Category = "Render Mesh - Deformable Asset Binding")
	bool bDoOrphanReparenting = true;

	/** Click to embed the render mesh into the deformable's soft bodies and store the bindings on this node. */
	UPROPERTY(EditAnywhere, Transient, Category = "Render Mesh - Deformable Asset Binding", meta = (DisplayName = "Create Bindings", ButtonImage = "Icons.Import"))
	FDataflowFunctionProperty CreateBindings;

	/** Read-only status of the node bindings (valid / stale / none). */
	UPROPERTY(VisibleAnywhere, Category = "Render Mesh - Deformable Asset Binding", meta = (DisplayName = "Bindings Status"))
	FString BindingsStatus = TEXT("None");

	/** Read-only status indicator: green when the bindings are valid, yellow otherwise. */
	UPROPERTY(VisibleAnywhere, Category = "Render Mesh - Deformable Asset Binding", meta = (DisplayName = "Bindings Status Color"))
	FLinearColor BindingsStatusColor = FLinearColor(1.f, 0.85f, 0.f);

	/**
	 * Inherit the cache collection, frame rate, and time range from the Dataflow asset's preview scene settings at bake time.
	 * The fields below show the values that will be used; use Refresh From Preview to populate them from the live preview scene.
	 */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache")
	bool bInheritPreviewSceneSettings = true;

	/** Recorded simulation cache to bake from. Read-only while inheriting; use Refresh From Preview to populate it. */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", meta = (EditCondition = "!bInheritPreviewSceneSettings"))
	TObjectPtr<UChaosCacheCollection> CacheCollection = nullptr;

	/** Sampling frame rate of the baked geometry cache. Read-only while inheriting; use Refresh From Preview to populate it. */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", meta = (EditCondition = "!bInheritPreviewSceneSettings", ClampMin = "1"))
	int32 FrameRate = 30;

	/** Time range (seconds) of the recorded simulation to bake. Read-only while inheriting; use Refresh From Preview to populate it. */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", meta = (EditCondition = "!bInheritPreviewSceneSettings"))
	FVector2f TimeRange = FVector2f(0.0f, 5.0f);

	/** Geometry cache asset to write the baked result into. Use New Geometry Cache to create a blank one. */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", meta = (DataflowInput))
	TObjectPtr<UGeometryCache> GeometryCacheAsset = nullptr;

	/** Click to copy the cache collection, frame rate, and time range from the preview scene into the fields above. */
	UPROPERTY(EditAnywhere, Transient, Category = "Geometry Cache", meta = (DisplayName = "Refresh Settings from Preview Scene", ButtonImage = "Icons.Refresh"))
	FDataflowFunctionProperty RefreshFromPreview;

	/** Click to create a blank geometry cache asset and assign it to this node. */
	UPROPERTY(EditAnywhere, Transient, Category = "Geometry Cache", meta = (DisplayName = "New Geometry Cache", ButtonImage = "Icons.PlusCircle"))
	FDataflowFunctionProperty NewGeometryCache;

	/** Click to bake the geometry cache from the recorded simulation, deforming the render mesh through the node bindings. */
	UPROPERTY(EditAnywhere, Transient, Category = "Geometry Cache", meta = (DisplayName = "Generate Geometry Cache", ButtonImage = "Persona.ReimportAsset"))
	FDataflowFunctionProperty GenerateGeometryCache;

	/** Node-owned embed bindings (tetrahedral bindings + embed metadata). Serializes into the Dataflow asset, never the deformable asset. */
	UPROPERTY(meta = (DataflowOutput))
	FManagedArrayCollection NodeBindings;

	/** True once bindings have been created on this node; tints the node title to signal readiness to bake. */
	UPROPERTY()
	bool bHasBindings = false;

	/** Render mesh id the current NodeBindings were built for; used to detect a stale binding when the mesh input changes. */
	UPROPERTY()
	FString BoundMeshId;

	/** Soft-body asset GUID the current NodeBindings were built against; used to detect a stale binding when the asset changes. */
	UPROPERTY()
	FGuid BoundAssetGuid;
};
