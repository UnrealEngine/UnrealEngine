// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshConformer.h"

#include "Templates/UniquePtr.h"

#include "WrapConformer.generated.h"

class IConsoleVariable;
struct FWrapVertexBinding;

/** Data for UWrapConformer::DrawDebug, captured by Bind() and Update() only while a DebugDraw cvar is enabled. */
struct FWrapConformerDebugData
{
	/** Driver mesh triangles (indices into the driver vertices), captured at bind time. */
	TArray<FIntVector3> DriverTriangles;

	/** Conformer mesh triangles (indices into the original conformer vertices), captured at bind time. */
	TArray<FIntVector3> ConformerTriangles;

	/** Deformed driver vertex positions read by the last successful Update(). */
	TArray<FVector3f> DeformedDriverVertices;

	/** Conformed vertex positions computed by the last successful Update(). */
	TArray<FVector3f> ConformedVertices;

	/** Vertex positions moved only by the far-field rigid fit in the last Update(). Empty when the far field is off. */
	TArray<FVector3f> RigidVertices;

	/** Per-vertex weight of the local wrap result against the far field in the last Update(). Empty when the far field is off. */
	TArray<float> WrapWeights;

	/** Releases only what Update() captured. */
	void ResetUpdateData();
};

/**
 * Conforms a skeletal mesh to a target mesh using a wrap deformer.
 *
 * The algorithm is a reimplementation of the Titan WrapDeformer using UE types:
 *   - Bind: for each wrapped vertex, find the closest point on the driver mesh
 *     surface, store barycentric coordinates and an offset in the triangle's local frame.
 *   - Update: evaluate the barycentric position on the deformed driver mesh,
 *     recompute the local frame, and apply the stored offset.
 *
 * A small rotation of the bound triangle swings the stored offset by its full length, so vertices far from the driver
 * surface move much more than the surface does. By default (MeshConformer.WrapConformer.FarField), such vertices
 * blend by distance towards the best-fit rigid motion of the driver region the mesh is bound to.
 */
UCLASS()
class UWrapConformer : public UMeshConformer
{
	GENERATED_BODY()

public:
	UWrapConformer();

	//~Begin UMeshConformer interface
	virtual bool Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh) override;
	virtual bool IsBound() const override;
	virtual void Update(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData) override;
	virtual void DrawDebug(class FPrimitiveDrawInterface* PDI, const FTransform& InLocalToWorld) const override;
	//~End UMeshConformer interface

	//~Begin UObject interface
	virtual void BeginDestroy() override;
	//~End UObject interface

private:

	/** The far-field cvar values the last Update() used, so a debug refresh reproduces that update instead of reading the cvars again. */
	struct FUpdateSettings
	{
		bool bFarField = true;
		float InnerDistance = 0.0f;
		float OuterDistance = 0.0f;
	};

	/**
	 * Evaluates the bindings against InTargetMesh. With bInDebugRefreshOnly the result is only captured into DebugData
	 * and the conformer mesh is left untouched.
	 */
	void UpdateInternal(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData, bool bInDebugRefreshOnly);

	/** Called when a debug view cvar changes: captures DebugData for newly enabled views and releases it when they are all off. */
	void OnDebugViewCVarsChanged(IConsoleVariable* InCVar);

	/** Fills the parts of DebugData that are missing, from the meshes and the last target mesh. */
	void RefreshDebugData();

	/** Per-vertex bindings computed during Bind(). */
	TArray<FWrapVertexBinding> Bindings;

	/** Driver mesh vertex positions captured at bind time. */
	TArray<FVector3f> DriverVertices;

	/** Original conformer vertex positions at bind time, used as fallback for unbound vertices during Update. */
	TArray<FVector3f> OriginalConformerVertices;

	/** Driver vertices referenced by the bindings; the far-field rigid fit is computed over these. */
	TArray<int32> FarFieldDriverIndices;

	/** Summed barycentric weight of the bindings on each of FarFieldDriverIndices, used to weight the rigid fit. */
	TArray<float> FarFieldDriverWeights;

	/** Null unless a debug view is enabled. */
	TUniquePtr<FWrapConformerDebugData> DebugData;

	/** Settings of the last Update(). */
	FUpdateSettings LastUpdateSettings;

	/** Reference mesh from Bind(), used to capture debug data when a view is enabled after binding. */
	TWeakObjectPtr<USkeletalMesh> ReferenceMesh;

	/** Target mesh from the last Update(), used to capture debug data when a view is enabled after updating. */
	TWeakObjectPtr<USkeletalMesh> LastTargetMesh;

	/** One per debug view cvar while OnDebugViewCVarsChanged is subscribed to their changes. */
	TArray<FDelegateHandle> DebugViewCVarsChangedHandles;

	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> ConformerMesh;
};
