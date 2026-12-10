// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryCollection/CollectionMaterialFacade.h"
#include "GeometryCollection/TransformCollection.h"
#include "GeometryCollection/Facades/CollectionHierarchyFacade.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/GeometryCollection.h"

namespace GeometryCollection::Facades
{
	FCollectionMaterialFacade::FCollectionMaterialFacade(FManagedArrayCollection& InCollection)
		: ConstCollection(InCollection)
		, MutableCollection(&InCollection)
		, MaterialIDAttribute(InCollection, FGeometryCollection::MaterialIDAttribute, FGeometryCollection::FacesGroup)
		, PathAttribute(InCollection, FGeometryCollection::PathAttribute, FGeometryCollection::MaterialGroup)
	{}

	FCollectionMaterialFacade::FCollectionMaterialFacade(const FManagedArrayCollection& InCollection)
		: ConstCollection(InCollection)
		, MutableCollection(nullptr)
		, MaterialIDAttribute(InCollection, FGeometryCollection::MaterialIDAttribute, FGeometryCollection::FacesGroup)
		, PathAttribute(InCollection, FGeometryCollection::PathAttribute, FGeometryCollection::MaterialGroup)
	{}

	bool FCollectionMaterialFacade::IsValid() const
	{
		return ConstCollection.HasGroup(FGeometryCollection::FacesGroup) && 
			ConstCollection.HasGroup(FGeometryCollection::MaterialGroup) && 
			MaterialIDAttribute.IsValid() && PathAttribute.IsValid();
	}

	void FCollectionMaterialFacade::DefineSchema()
	{
		if (MutableCollection)
		{
			if (!IsValid())
			{
				MaterialIDAttribute.AddAndFill(INDEX_NONE);
				PathAttribute.Add(ManageArrayAccessor::EPersistencePolicy::KeepExistingPersistence);
			}
		}
	}

	int32 FCollectionMaterialFacade::Num() const
	{
		return PathAttribute.Num();
	}

	bool FCollectionMaterialFacade::HasMaterial(const TObjectPtr<UMaterialInterface> Material) const
	{
		if (IsValid())
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();
			const TArray<FSoftObjectPath>& PathArr = Path.GetConstArray();

			return PathArr.Contains(FSoftObjectPath(Material));
		}

		return false;
	}

	TArray<int32> FCollectionMaterialFacade::AddMaterials(TConstArrayView<TObjectPtr<UMaterialInterface>> Materials)
	{
		TArray<int32> OutMaterialIndices;

		if (!IsValid())
		{
			DefineSchema();
		}

		if (IsValid() && MutableCollection)
		{
			TManagedArray<FSoftObjectPath>& Path = PathAttribute.Modify();
			const int32 NumExistingMaterials = Path.Num();

			for (int32 Idx = 0; Idx < Materials.Num(); ++Idx)
			{
				if (Materials[Idx])
				{
					const int32 ExistingMaterialIndex = GetMaterialIndex(Materials[Idx]);
					if (ExistingMaterialIndex == INDEX_NONE)
					{ 
						int32 NewIdx = PathAttribute.AddElements(1);
						Path[NewIdx] = FSoftObjectPath(Materials[Idx]);

						OutMaterialIndices.Add(NewIdx);
					}
					else
					{
						OutMaterialIndices.Add(ExistingMaterialIndex);
					}
				}
				else
				{
					OutMaterialIndices.Add(INDEX_NONE);
				}
			}
		}

		return OutMaterialIndices;
	}

	TObjectPtr<UMaterialInterface> FCollectionMaterialFacade::GetMaterialByIndex(const int32 MaterialIndex) const
	{
		if (IsValid())
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();

			if (Path.IsValidIndex(MaterialIndex))
			{
				if (Path[MaterialIndex].IsValid())
				{
					if (TObjectPtr<UMaterialInterface> MaterialPtr = LoadObject<UMaterialInterface>(nullptr, (Path[MaterialIndex]).ToString()))
					{
						return MaterialPtr;
					}
				}
			}
		}

		return nullptr;
	}

	TArray<TObjectPtr<UMaterialInterface>> FCollectionMaterialFacade::GetMaterials() const
	{
		TArray<TObjectPtr<UMaterialInterface>> OutMaterials;

		if (IsValid())
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();

			OutMaterials.Reserve(Path.Num());

			for (int32 Idx = 0; Idx < Path.Num(); ++Idx)
			{
				if (Path[Idx].IsValid())
				{
					if (TObjectPtr<UMaterialInterface> MaterialPtr = LoadObject<UMaterialInterface>(nullptr, (Path[Idx]).ToString()))
					{
						OutMaterials.Add(MaterialPtr);
					}
				}
			}
		}

		return OutMaterials;
	}

	int32 FCollectionMaterialFacade::GetMaterialIndexFromFace(const int32 FaceIndex) const
	{
		if (IsValid())
		{
			const TManagedArray<int32>& MaterialID = MaterialIDAttribute.Get();

			if (MaterialID.IsValidIndex(FaceIndex))
			{
				return MaterialID[FaceIndex];
			}
		}

		return INDEX_NONE;
	}

	TObjectPtr<UMaterialInterface> FCollectionMaterialFacade::GetMaterialFromFace(const int32 FaceIndex) const
	{
		if (IsValid())
		{
			const TManagedArray<int32>& MaterialID = MaterialIDAttribute.Get();
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();

			if (MaterialID.IsValidIndex(FaceIndex) && Path.IsValidIndex(MaterialID[FaceIndex]))
			{
				if (TObjectPtr<UMaterialInterface> MaterialPtr = LoadObject<UMaterialInterface>(nullptr, (Path[MaterialID[FaceIndex]]).ToString()))
				{
					return MaterialPtr;
				}
			}
		}

		return nullptr;
	}

	int32 FCollectionMaterialFacade::GetMaterialIndex(const TObjectPtr<UMaterialInterface> Material) const
	{
		if (IsValid())
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();

			for (int32 Idx = 0; Idx < Path.Num(); ++Idx)
			{
				if (Path[Idx] == FSoftObjectPath(Material))
				{
					return Idx;
				}
			}
		}

		return INDEX_NONE;
	}

	void FCollectionMaterialFacade::AssignMaterialToFaces(TObjectPtr<UMaterialInterface> Material, const TArray<int32>& FaceIndices)
	{
		if (IsValid() && MutableCollection)
		{
			TArray<TObjectPtr<UMaterialInterface>> MaterialArray; MaterialArray.Add(Material);
			TArray<int32> MaterialIndexArr = AddMaterials(MaterialArray);

			TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();

			for (int32 Idx = 0; Idx < FaceIndices.Num(); ++Idx)
			{
				if (MaterialID.IsValidIndex(FaceIndices[Idx]))
				{
					MaterialID[FaceIndices[Idx]] = MaterialIndexArr[0];
				}
			}
		}
	}

	void FCollectionMaterialFacade::AssignMaterialIndexToFaces(const int32 MaterialIndex, const TArray<int32>& FaceIndices)
	{
		if (IsValid() && MutableCollection)
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();
			if (Path.IsValidIndex(MaterialIndex))
			{
				TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();

				for (int32 Idx = 0; Idx < FaceIndices.Num(); ++Idx)
				{
					if (MaterialID.IsValidIndex(FaceIndices[Idx]))
					{
						MaterialID[FaceIndices[Idx]] = MaterialIndex;
					}
				}
			}
		}
	}

	TArray<int32> FCollectionMaterialFacade::GetFacesByMaterialIndex(const int32 MaterialIndex) const
	{
		TArray<int32> FacesArr;

		if (IsValid())
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();
			if (Path.IsValidIndex(MaterialIndex))
			{
				const TManagedArray<int32>& MaterialID = MaterialIDAttribute.Get();

				for (int32 Idx = 0; Idx < MaterialID.Num(); ++Idx)
				{
					if (MaterialID[Idx] == MaterialIndex)
					{
						FacesArr.Add(Idx);
					}
				}
			}
		}

		return FacesArr;
	}
	
	TArray<int32> FCollectionMaterialFacade::GetFacesByMaterial(TObjectPtr<UMaterialInterface> Material) const
	{
		if (IsValid())
		{
			return GetFacesByMaterialIndex(GetMaterialIndex(Material));
		}

		return TArray<int32>();
	}

	void FCollectionMaterialFacade::KeepMaterials(const TArray<int32>& MaterialIndicesToKeep)
	{
		if (IsValid() && MutableCollection)
		{
			TArray<int32> DeletionList;
			TMap<int32, int32> KeepMap; // { OldMaterialIndex, NewMaterialIndex}

			TManagedArray<FSoftObjectPath>& Path = PathAttribute.Modify();
			TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();

			for (int32 Idx = 0; Idx < Path.Num(); ++Idx)
			{
				if (MaterialIndicesToKeep.Contains(Idx))
				{
					KeepMap.Add(Idx, KeepMap.Num());
				}
				else
				{
					DeletionList.Add(Idx);
				}
			}

			for (int32 Idx = 0; Idx < MaterialID.Num(); ++Idx)
			{
				int32 NewID = KeepMap.FindRef(MaterialID[Idx], INDEX_NONE);
				MaterialID[Idx] = NewID;
			}

			MutableCollection->RemoveElements(FGeometryCollection::MaterialGroup, DeletionList);
		}
	}

	void FCollectionMaterialFacade::RemoveDuplicateMaterials()
	{
		if (IsValid() && MutableCollection)
		{
//			TArray<FSoftObjectPath> MaterialArray;
			TMap<FSoftObjectPath, int32> MaterialMap;
			TArray<int32> KeepList;
			TArray<int32> DuplicateList;

			TManagedArray<FSoftObjectPath>& Path = PathAttribute.Modify();

			for (int32 MaterialIdx = 0; MaterialIdx < Path.Num(); ++MaterialIdx)
			{
				const int32 UniqueIndex = MaterialMap.FindOrAdd(Path[MaterialIdx], MaterialIdx);
				DuplicateList.Add(UniqueIndex);
			}

			TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();
			
			for (int32 FaceIdx = 0; FaceIdx < MaterialID.Num(); ++FaceIdx)
			{
				if (DuplicateList.IsValidIndex(MaterialID[FaceIdx]))
				{
					MaterialID[FaceIdx] = DuplicateList[MaterialID[FaceIdx]];
				}
			}

			KeepMaterials(DuplicateList);
		}
	}

	void FCollectionMaterialFacade::RemoveUnusedMaterials()
	{
		if (IsValid() && MutableCollection)
		{
			TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();

			TArray<int32> UniqueMaterialIDs;
			for (int32 Idx = 0; Idx < MaterialID.Num(); ++Idx)
			{
				UniqueMaterialIDs.AddUnique(MaterialID[Idx]);
			}

			KeepMaterials(UniqueMaterialIDs);
		}
	}

	void FCollectionMaterialFacade::RemoveInvalidMaterialIDs()
	{
		if (IsValid() && MutableCollection)
		{
			const int32 NumMaterials = Num();

			TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();

			for (int32 Idx = 0; Idx < MaterialID.Num(); ++Idx)
			{
				if (MaterialID[Idx] >= NumMaterials)
				{
					MaterialID[Idx] = INDEX_NONE;
				}
			}
		}
	}

	void FCollectionMaterialFacade::ReplaceMaterialIDs(const int32 CurrentMaterialID, const int32 NewMaterialID)
	{
		if (IsValid() && MutableCollection)
		{
			TManagedArray<int32>& MaterialID = MaterialIDAttribute.Modify();

			for (int32 Idx = 0; Idx < MaterialID.Num(); ++Idx)
			{
				if (MaterialID[Idx] == CurrentMaterialID)
				{
					MaterialID[Idx] = NewMaterialID;
				}
			}
		}
	}

	void FCollectionMaterialFacade::ReplaceMaterialByIndex(const int32 OrigMaterialIndex, TObjectPtr<UMaterialInterface> NewMaterial)
	{
		if (IsValid() && MutableCollection)
		{
			if (PathAttribute.IsValidIndex(OrigMaterialIndex))
			{
				if (NewMaterial == nullptr)
				{
					DeleteMaterialByIndex(OrigMaterialIndex);
				}
				else
				{
					TManagedArray<FSoftObjectPath>& Path = PathAttribute.Modify();

					Path[OrigMaterialIndex] = FSoftObjectPath(NewMaterial);
				}
			}
		}
	}

	int32 FCollectionMaterialFacade::ReplaceMaterial(TObjectPtr<UMaterialInterface> OrigMaterial, TObjectPtr<UMaterialInterface> NewMaterial)
	{
		if (IsValid() && MutableCollection)
		{
			int32 MaterialIndex = GetMaterialIndex(OrigMaterial);
			ReplaceMaterialByIndex(MaterialIndex, NewMaterial);

			return MaterialIndex;
		}

		return INDEX_NONE;
	}

	void FCollectionMaterialFacade::DeleteMaterialByIndex(const int32 MaterialIndex)
	{
		if (IsValid() && MutableCollection)
		{
			const TManagedArray<FSoftObjectPath>& Path = PathAttribute.Get();

			if (Path.IsValidIndex(MaterialIndex))
			{
				TArray<int32> KeepList;

				for (int32 Idx = 0; Idx < Path.Num(); ++Idx)
				{
					if (Idx != MaterialIndex)
					{
						KeepList.Add(Idx);
					}
				}

				KeepMaterials(KeepList);
			}
		}
	}

	void FCollectionMaterialFacade::DeleteMaterial(TObjectPtr<UMaterialInterface> Material)
	{
		if (IsValid() && MutableCollection)
		{
			DeleteMaterialByIndex(GetMaterialIndex(Material));
		}
	}

	void FCollectionMaterialFacade::DeleteMaterials(TConstArrayView<TObjectPtr<UMaterialInterface>> Materials)
	{
		if (IsValid() && MutableCollection)
		{
			for (int32 Idx = 0; Idx < Materials.Num(); ++Idx)
			{
				DeleteMaterial(Materials[Idx]);
			}
		}
	}
}


