// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayAccessor.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "UObject/SoftObjectPath.h"
#include "Materials/MaterialInterface.h"

namespace GeometryCollection::Facades
{
	/**
	 * Provides an API to read and manipulate materials in a managed array collection
	 */
	class FCollectionMaterialFacade
	{
	public:
		GEOMETRYCOLLECTIONENGINE_API FCollectionMaterialFacade(FManagedArrayCollection& InCollection);
		GEOMETRYCOLLECTIONENGINE_API FCollectionMaterialFacade(const FManagedArrayCollection& InCollection);

		/** Creates the facade attributes */
		void DefineSchema();

		/** Valid if Faces/Material groups and MaterialID/Path arrays are available */
		GEOMETRYCOLLECTIONENGINE_API bool IsValid() const;

		/** Is the facade defined constant. */
		bool IsConst() const { return PathAttribute.IsConst(); }

		/** Get the number of materials */
		GEOMETRYCOLLECTIONENGINE_API int32 Num() const;

		/** Check if collection already has this material */
		GEOMETRYCOLLECTIONENGINE_API bool HasMaterial(const TObjectPtr<UMaterialInterface> Material) const;

		/** Add material(s) to the collection, returns the MaterialIndex(Indices) of the newly added material(s) from the Materials group 
		* Materials are unique in the Material group, no duplicates allowed
		* If necessary attributes don't exist it will call DefineSchema()
		*/
		GEOMETRYCOLLECTIONENGINE_API TArray<int32> AddMaterials(TConstArrayView<TObjectPtr<UMaterialInterface>> Materials);

		/** Get material(s) from the collection */
		GEOMETRYCOLLECTIONENGINE_API TObjectPtr<UMaterialInterface> GetMaterialByIndex(const int32 MaterialIndex) const;
		GEOMETRYCOLLECTIONENGINE_API TArray<TObjectPtr<UMaterialInterface>> GetMaterials() const;
	 
		/** Get material/material index */
		GEOMETRYCOLLECTIONENGINE_API int32 GetMaterialIndexFromFace(const int32 FaceIndex) const;
		GEOMETRYCOLLECTIONENGINE_API TObjectPtr<UMaterialInterface> GetMaterialFromFace(const int32 FaceIndex) const;
		GEOMETRYCOLLECTIONENGINE_API int32 GetMaterialIndex(const TObjectPtr<UMaterialInterface> Material) const;

		/** Assign material */
		GEOMETRYCOLLECTIONENGINE_API void AssignMaterialToFaces(TObjectPtr<UMaterialInterface> Material, const TArray<int32>& FaceIndices);
		GEOMETRYCOLLECTIONENGINE_API void AssignMaterialIndexToFaces(const int32 MaterialIndex, const TArray<int32>& FaceIndices);

		/** Get faces */
		GEOMETRYCOLLECTIONENGINE_API TArray<int32> GetFacesByMaterialIndex(const int32 MaterialIndex) const;
		GEOMETRYCOLLECTIONENGINE_API TArray<int32> GetFacesByMaterial(TObjectPtr<UMaterialInterface> Material) const;

		/** Remove duplicate materials from the Materials group, reindex the MaterialID in the Faces group */
		GEOMETRYCOLLECTIONENGINE_API void RemoveDuplicateMaterials();
		/** Remove unused materials from the Materials group */
		GEOMETRYCOLLECTIONENGINE_API void RemoveUnusedMaterials();
		/** Replace invalid MaterialIDs (they refernce a non existing material ) in the Faces group with INDEX_NONE */
		GEOMETRYCOLLECTIONENGINE_API void RemoveInvalidMaterialIDs();

		/** Replace CurrentMaterialID MaterialIDs in the Faces group with NewMaterialID */
		void ReplaceMaterialIDs(const int32 CurrentMaterialID, const int32 NewMaterialID);
		GEOMETRYCOLLECTIONENGINE_API int32 ReplaceMaterial(TObjectPtr<UMaterialInterface> OrigMaterial, TObjectPtr<UMaterialInterface> NewMaterial);
		GEOMETRYCOLLECTIONENGINE_API void ReplaceMaterialByIndex(const int32 OrigMaterialIndex, TObjectPtr<UMaterialInterface> NewMaterial);

		/** Delete materials, replace MaterialIDs in the Faces group with INDEX_NONE */
		GEOMETRYCOLLECTIONENGINE_API void DeleteMaterialByIndex(const int32 MaterialIndex);
		GEOMETRYCOLLECTIONENGINE_API void DeleteMaterial(TObjectPtr<UMaterialInterface> Material);
		GEOMETRYCOLLECTIONENGINE_API void DeleteMaterials(TConstArrayView<TObjectPtr<UMaterialInterface>> Materials);

	private:
		void KeepMaterials(const TArray<int32>& MaterialIndicesToKeep);

		const FManagedArrayCollection& ConstCollection;
		FManagedArrayCollection* MutableCollection = nullptr;

		TManagedArrayAccessor<int32> MaterialIDAttribute;
		TManagedArrayAccessor<FSoftObjectPath> PathAttribute;
	};
}
