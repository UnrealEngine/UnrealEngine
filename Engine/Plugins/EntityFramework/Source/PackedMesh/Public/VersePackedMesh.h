// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "Engine/StreamableManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ScriptMacros.h"
#include "Assets.packed_mesh.gen.h"

#define UE_API PACKEDMESH_API

class FArchive;
class FFeedbackContext;
class FOutputDevice;
class FReferenceCollector;
class UPackedMesh;

namespace verse
{

/** Verse wrapper for UPackedMesh so a mesh_component can reference one like any other mesh asset. */
class packed_mesh : public mesh
{
	PACKED_MESH_DEF()

public:
	UE_API packed_mesh();
	UE_API virtual UClass* GetAssetStaticClass() const override;

	/**
	 * Points the wrapper at a packed mesh that lives inside the owning entity instead of in its own package, or clears it
	 * when InPackedMesh is null. Such a packed mesh is a subobject of the entity, not an asset, so the wrapper records no
	 * asset path for it and drops any path a standalone asset left: the path would name a subobject of the entity's own
	 * package, which generic asset walks either ensure on (verse::Assets::CollectReferencedAssets, feeding Entity
	 * Streaming) or report as a self-dependency. The wrapper keeps a hard reference instead: an outer chain is not a
	 * reference, so without one a map save would not export the packed mesh, and duplication (PIE, Save As) would have
	 * nothing to remap.
	 */
	UE_API void SetInlinedPackedMesh(UPackedMesh* InPackedMesh);
	UPackedMesh* GetInlinedPackedMesh() const { return InlinedPackedMesh; }

	/** An inlined packed mesh has no path to stream: the request completes with it, as for an asset already in memory. */
	UE_API virtual TSharedPtr<FStreamableHandle> AsyncLoad(FStreamableDelegate DelegateToCall = FStreamableDelegate()) override;

	UE_API virtual void Serialize(FArchive& Ar) override;
	DECLARE_FSTRUCTUREDARCHIVE_SERIALIZER(packed_mesh, UE_API)

	/** An inlined packed mesh never carries a soft path; clears any path found alongside it so the wrapper matches the state SetInlinedPackedMesh produces. */
	UE_API virtual void PostLoad() override;

	UE_API virtual void ExportCustomProperties(FOutputDevice& Out, uint32 Indent) override;
	UE_API virtual void ImportCustomProperties(const TCHAR* SourceText, FFeedbackContext* Warn) override;
	UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

protected:
	UE_API virtual UObject* Load() override;

	/** An inlined packed mesh is resolved without a path, so it's kept as the cached asset while the wrapper holds it and no path. */
	UE_API virtual bool ResolvesTo(const UObject* InObject) const override;

private:
	/**
	 * Serialized by hand: Verse native classes carry no UHT reflection, so a UPROPERTY here would be inert. For the same
	 * reason T3D text (editor copy, paste and Duplicate) carries it through ExportCustomProperties/ImportCustomProperties.
	 */
	TObjectPtr<UPackedMesh> InlinedPackedMesh;

	/**
	 * Warns, once, when a load finds the wrapper without a packed mesh while its archetype holds an inlined one. The packed mesh
	 * is carried by Serialize alone, so a wrapper created from an archetype starts without it; nothing creates one that way yet.
	 */
	void WarnIfArchetypeHoldsInlinedPackedMesh();
	bool bWarnedOfArchetypeInlinedPackedMesh = false;
};

} // namespace verse

#undef UE_API
