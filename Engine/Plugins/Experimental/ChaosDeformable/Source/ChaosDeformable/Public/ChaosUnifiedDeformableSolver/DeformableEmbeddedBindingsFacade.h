// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GeometryCollection/ManagedArrayAccessor.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace UE::Chaos::Deformable
{
	/**
	 * Records which render meshes are embedded into which soft body (keyed by target asset GUID), pairing each entry with a
	 * GeometryCollection::Facades::FTetrahedralBindings group stored under MakeBindingMeshId(). Lives in the deformable's DeformableCollection.
	 */
	class FDeformableEmbeddedBindingsFacade
	{
	public:
		static CHAOSDEFORMABLE_API const FName GroupName;
		static CHAOSDEFORMABLE_API const FName TargetAssetGuidName;
		static CHAOSDEFORMABLE_API const FName MeshIdName;
		static CHAOSDEFORMABLE_API const FName LODName;

		CHAOSDEFORMABLE_API FDeformableEmbeddedBindingsFacade(FManagedArrayCollection& InCollection);
		CHAOSDEFORMABLE_API FDeformableEmbeddedBindingsFacade(const FManagedArrayCollection& InCollection);

		/** Create the facade attributes. */
		CHAOSDEFORMABLE_API void DefineSchema();

		bool IsConst() const { return Collection == nullptr; }

		/** Is the facade defined on the collection? */
		CHAOSDEFORMABLE_API bool IsValid() const;

		/** The FTetrahedralBindings MeshId under which a target's embed bindings are stored (unique per target asset and source mesh). */
		static CHAOSDEFORMABLE_API FName MakeBindingMeshId(const FGuid& TargetAssetGuid, const FString& MeshId);

		/** Record an embedding of MeshId into the soft body identified by TargetAssetGuid at the given LOD. */
		CHAOSDEFORMABLE_API int32 AddEmbedding(const FGuid& InTargetAssetGuid, const FString& InMeshId, int32 InLOD);
		CHAOSDEFORMABLE_API void GetEmbedding(int32 Index, FGuid& OutTargetAssetGuid, FString& OutMeshId, int32& OutLOD) const;
		CHAOSDEFORMABLE_API int32 NumEmbeddings() const;

	private:
		const FManagedArrayCollection& ConstCollection;
		FManagedArrayCollection* Collection = nullptr;

		TManagedArrayAccessor<FGuid> TargetAssetGuidAttribute;
		TManagedArrayAccessor<FString> MeshIdAttribute;
		TManagedArrayAccessor<int32> LODAttribute;
	};
}
