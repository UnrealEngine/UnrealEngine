// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Box2D.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/EnumClassFlags.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"

#include "CharacterTattooBuilderSurfaceData.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

/** Per-triangle flags of the skin geometry. */
UENUM()
enum class ECharacterTattooBuilderTriangleFlags : uint8
{
	None = 0,
	/** Degenerate welded edge or non-manifold edge (> 2 faces): a stamp touching it fails (prototype Surface.ambiguous). */
	Ambiguous = 1 << 0,
};
ENUM_CLASS_FLAGS(ECharacterTattooBuilderTriangleFlags);

/** Open (boundary) welded edge of a triangle: seam candidate (corners in triangle order). */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderBoundaryEdge
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Boundary Edge")
	int32 Triangle = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, Category = "Boundary Edge")
	uint8 Corner0 = 0;

	UPROPERTY(VisibleAnywhere, Category = "Boundary Edge")
	uint8 Corner1 = 1;
};

/**
 * Prebuilt per-body tattoo geometry, stored in UCharacterTattooBuilderConfig (built in the editor from the config's source meshes, cooked,
 * read at runtime; no mesh CPU access needed).
 */
UCLASS(MinimalAPI, DefaultToInstanced)
class UCharacterTattooBuilderSurfaceData : public UObject
{
	GENERATED_BODY()
public:
	/** Cache key of the UV transfer data: equals MappingRevision. Assets built before the per-body revisions only have this one. */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	FString Revision;

	/** Authoring layout id (prototype: "FortBody_TattooUV1_DiffuseUV0"). */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	FName LayoutId;

	/** Canonical authoring revision shared by every body of one layout (prototype report 'revision': canonical corner digest). */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	FString LayoutRevision;

	/** This body's transfer revision (prototype 'mapping_revision'); equals LayoutRevision on the canonical body. Revision == MappingRevision. */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	FString MappingRevision;

	/** Catalog body id the data was built for (informative; the config's SurfaceData key is authoritative). */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	FName BodyId;

#if WITH_EDITORONLY_DATA
	/** Identity of the source meshes and settings the data was built from; the config rebuilds the data when it changes. */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	FString SourceKey;
#endif

	/** UV transfer triangles: 3 corners each, SourceUV (authoring, e.g. TattooUV=UV1 of the reference) and TargetUV (mesh UV0). */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	TArray<FVector2f> TransferSourceUVs;

	UPROPERTY(VisibleAnywhere, Category = "Surface")
	TArray<FVector2f> TransferTargetUVs;

	/** Authoring-UV regions (source bounds) of target UV overlaps whose source UVs disagree (prototype: feet); layers touching them are flagged. */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	TArray<FBox2f> AmbiguousTargetRegions;

	/** Guide overlay: authoring-UV island boundary edges (pairs) for the canvas. */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	TArray<FVector2f> GuideEdges;

	/** Authoring-UV triangles of the canonical reference (3 per triangle; canvas "Mesh" wireframe, inverse lookups). */
	UPROPERTY(VisibleAnywhere, Category = "Surface")
	TArray<FVector2f> AuthoringTriangleUVs;

	/** Skin geometry: LOD0 render data, one material section, reference (bind-pose) space in cm. Empty = UV transfer only. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	int32 LOD = 0;

	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	int32 MaterialSection = 0;

	/** Hash of Indices, UV0s, TriangleIds, RenderVertexIndices: anchors key on this (survives identity/sculpt edits). */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	FString TopologyRevision;

	/** TopologyRevision + Positions + Normals: caches of reference geometry key on this. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	FString GeometryRevision;

	/** The prototype's Surface.revision of the same data (converter anchor mapping, parity tests). */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	FString PrototypeRevision;

#if WITH_EDITORONLY_DATA
	/** Mesh the data was built from (editor rebuild input; informative). */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	FSoftObjectPath SourceMesh;
#endif

	/** Compacted vertices of the section. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<FVector3f> Positions;

	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<FVector3f> Normals;

	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<FVector2f> UV0s;

	/** Compacted vertex -> LOD0 render vertex index (live capture gathers through it). */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<int32> RenderVertexIndices;

	/** 3 per triangle into the compacted arrays. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<int32> Indices;

	/** Per triangle: LOD0 render triangle index (index-buffer triangle) — the identity of picks. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<int32> TriangleIds;

	/** 3 per triangle (edge c -> c+1): neighbour triangle across the welded edge, INDEX_NONE on a boundary or non-manifold edge. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<int32> Adjacency;

	/**
	 * Per triangle, the corners of the shared edge on the neighbour (packed 2 x 2 bits), valid where Adjacency != INDEX_NONE.
	 * Parallel to Adjacency (3 per triangle): bits 0-1 = neighbour corner welded to corner c, bits 2-3 = neighbour corner welded to corner c+1.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<uint8> AdjacencyCorners;

	/** Per triangle: ECharacterTattooBuilderTriangleFlags. */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<uint8> TriangleFlags;

	/** Per triangle: welded connected component (pre-filter for the GPU connected-skin test). */
	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<int32> ComponentIds;

	UPROPERTY(VisibleAnywhere, Category = "Geometry")
	TArray<FCharacterTattooBuilderBoundaryEdge> BoundaryEdges;

	/** True when the skin geometry is present (stamps, picking, skin mask). */
	UFUNCTION(meta = (PythonCallable), Category = "Geometry")
	bool HasGeometry() const
	{
		return !Indices.IsEmpty();
	}

	/** Number of skin geometry triangles (0 without geometry). */
	UFUNCTION(meta = (PythonCallable), Category = "Geometry")
	int32 GetNumTriangles() const
	{
		return Indices.Num() / 3;
	}

	//~Begin UObject interface
	/** Accounts the transfer and geometry arrays (the data can hold a few MB per body). */
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~End UObject interface
};

#undef UE_API
