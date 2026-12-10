// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MESHPAINTINGCORE_API

class UStaticMesh;

/**
 * Builds transient duplicates of Nanite static meshes with a full detail fallback mesh, so that texture painting
 * (which traces and rasterizes against render LOD0, the Nanite fallback) can reach every part of the UV layout.
 *
 * Only paint geometry comes from the duplicates. Components keep rendering the original meshes and the original
 * assets are never modified. One instance is active at a time, the static mesh adapter and texture paint toolset
 * find its duplicates through FindGeometryMesh.
 */
class FMeshPaintNaniteFallbackOverride : public FGCObject
{
public:
	UE_API FMeshPaintNaniteFallbackOverride();
	UE_API virtual ~FMeshPaintNaniteFallbackOverride() override;

	FMeshPaintNaniteFallbackOverride(FMeshPaintNaniteFallbackOverride const&) = delete;
	FMeshPaintNaniteFallbackOverride& operator=(FMeshPaintNaniteFallbackOverride const&) = delete;

	/** Builds duplicates for every Nanite mesh in InStaticMeshes and releases duplicates of meshes that are not in the list. Blocks until builds finish. */
	UE_API void SetOverriddenMeshes(TArray<UStaticMesh*> const& InStaticMeshes);

	/** Call every frame. Returns true when an original mesh was rebuilt and its duplicate went stale, so mesh paint data must be refreshed. */
	UE_API bool Tick();

	/** Mesh whose LOD0 texture painting should read geometry from in place of InStaticMesh. Returns InStaticMesh when it has no duplicate. */
	static UE_API UStaticMesh* FindGeometryMesh(UStaticMesh* InStaticMesh);

	//~ Begin FGCObject Interface.
	UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	UE_API virtual FString GetReferencerName() const override;
	//~ End FGCObject Interface.

private:
	struct FGeometryMesh
	{
		TObjectPtr<UStaticMesh> StaticMesh;
		FDelegateHandle SourcePostMeshBuildHandle;
		bool bIsStale = false;
	};

	static bool CanOverrideMesh(UStaticMesh const* InStaticMesh);
	static UStaticMesh* CreateGeometryMesh(UStaticMesh* InStaticMesh);

	void ReleaseGeometryMesh(UStaticMesh* InSourceStaticMesh, FGeometryMesh& InGeometryMesh);
	void OnSourceMeshBuilt(UStaticMesh* InSourceStaticMesh);

	TMap<TWeakObjectPtr<UStaticMesh>, FGeometryMesh> GeometryMeshes;
	bool bHasStaleGeometryMeshes = false;

	static FMeshPaintNaniteFallbackOverride* ActiveInstance;
};

#undef UE_API
