// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshConformer.h"

#include "SnapConformer.generated.h"

class IConsoleVariable;

/** Data USnapConformer keeps only for DrawDebug. It exists only while a debug view is enabled. */
struct FSnapConformerDebugData
{
	/** Reference mesh vertex positions captured at bind time. */
	TArray<FVector3f> ReferenceVertices;

	/** Bounds and cell size of the spatial hash grid built during Bind. */
	FBox GridBounds = FBox(ForceInit);
	float GridCellSize = 0.0f;

	/** Target vertex positions read by the last Update, keyed by reference mesh description index. */
	TMap<int32, FVector3f> TargetVertices;

	/** Conformed vertex positions computed by the last Update. */
	TArray<FVector3f> ConformedVertices;

	/** Releases only what Update() captured. */
	void ResetUpdateData();
};

/**
 * Conforms a skeletal mesh to a face mesh by snapping overlapping vertices.
 *
 * Vertices that coincide with the reference face archetype are snapped directly to
 * the target face position. All other vertices are offset by the displacement of
 * their nearest matched neighbour.
 */
UCLASS()
class USnapConformer : public UMeshConformer
{
	GENERATED_BODY()

public:
	// ~Begin UMeshConformer interface
	virtual bool Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh) override;
	virtual bool IsBound() const override;
	virtual void Update(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData) override;
	virtual void DrawDebug(class FPrimitiveDrawInterface* PDI, const FTransform& InLocalToWorld) const override;
	// ~End UMeshConformer interface

	// ~Begin UObject interface
	virtual void BeginDestroy() override;
	// ~End UObject interface

	/** Number of spatial hash divisions along the longest axis of the reference mesh bounding box. */
	UPROPERTY(EditAnywhere, Category = "Conformer", meta = (ClampMin = 1))
	int32 SpatialHashDivisions = 10;

private:
	// Evaluates the mapping against InTargetMesh. With bInDebugRefreshOnly the result is only captured for DrawDebug and the conformer mesh is left untouched.
	void UpdateInternal(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData, bool bInDebugRefreshOnly);

	// Captures the debug data when a debug view is turned on after Bind or Update, and releases it when all views are off
	void OnDebugDrawCVarChanged(IConsoleVariable* InCVar);

	// Fills in whatever debug data is missing, re-reading the meshes captured by Bind and Update
	void CaptureMissingDebugData();

	// Mapping from conformer mesh description index -> reference mesh description index for overlapping vertices
	TMap<int32, int32> VertexMapping;

	// Original undeformed vertex positions in mesh description order, captured at bind time
	TArray<FVector3f> OriginalVertices;

	// For each unmapped vertex, the index of the nearest mapped vertex (precomputed at bind time)
	TMap<int32, int32> NearestMappedNeighbour;

	// Only allocated while a debug view is enabled
	TUniquePtr<FSnapConformerDebugData> DebugData;

	// Reference mesh from Bind(), used to capture debug data when a view is enabled after binding
	TWeakObjectPtr<USkeletalMesh> ReferenceMesh;

	// Target mesh from the last Update(), used to capture debug data when a view is enabled after updating
	TWeakObjectPtr<USkeletalMesh> LastTargetMesh;

	// Valid while OnDebugDrawCVarChanged is subscribed to the debug draw cvars
	FDelegateHandle DebugDrawCVarChangedHandle;
	FDelegateHandle DebugDrawGridCVarChangedHandle;

	// The mesh being conformed (kept so Update can write back to it)
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> ConformerMesh;
};
