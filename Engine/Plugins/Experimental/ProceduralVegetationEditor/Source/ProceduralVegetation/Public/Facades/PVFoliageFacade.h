// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IShrinkableFacade.h"
#include "GeometryCollection/ManagedArrayAccessor.h"

namespace PV::Facades
{
	struct PROCEDURALVEGETATION_API FFoliageEntryData
	{
		int32 NameId;
		int32 BranchId;
		FVector3f PivotPoint;
		FVector3f UpVector;
		FVector3f NormalVector;
		float Scale;
		float LengthFromRoot;
		int32 ParentBoneID = INDEX_NONE;
	};

	/**
	 * FFoliageFacade is used to access and manipulate Foliage related data for a ProceduralVegetation's FManagedArrayCollection
	 * It presents access to foliage Mesh names, their respective Branch ids, and instancing transform data (Pivot point, Up Vector, and Scale)
	 * It lays out data in two Groups: FoliageNames and Foliage where Foliage references FoliageNames and Branch/Primitives with Ids
	 * It also adds Foliage entry Ids to the Branch/Primitives group. 
	 */
	class PROCEDURALVEGETATION_API FFoliageFacade final : public IShrinkable
	{
	public:
		FFoliageFacade(FManagedArrayCollection& InCollection, int32 InitialSize = 0);
		FFoliageFacade(const FManagedArrayCollection& InCollection);

		bool IsConst() const { return Collection == nullptr; }

		bool IsValid() const;

		int32 NumFoliageEntries() const { return NameIdsAttribute.Num(); }

		FFoliageEntryData GetFoliageEntry(const int32 Index) const;

		float GetLengthFromRoot(int32 Index) const;

		void SetLengthFromRoot(int32 Index, float Input);

		int32 GetParentBoneID(int32 Index) const;

		void SetParentBoneID(int32 Index, int32 Input);

		const TArray<int32>& GetFoliageEntryIdsForBranch(int32 Index) const;

		int32 AddFoliageEntry(const FFoliageEntryData& InputData);

		void SetFoliageEntry(int32 Index, const FFoliageEntryData& InputData);

		void SetFoliageIdsArray(int32 Index, TArray<int32> InputIds);

		int32 GetFoliageBranchId(int32 Index) const;

		void SetFoliageBranchId(int32 Index, int32 InputId);

		int32 NumFoliageNames() const { return NamesAttribute.Num(); };

		const FString& GetFoliageName(int32 Index) const;

		const TArray<FString>& GetFoliageNames() const;

		const FVector3f& GetPivotPoint(int32 Index) const;

		const FVector3f& GetUpVector(int32 Index) const;

		const FVector3f& GetNormalVector(int32 Index) const;

		void SetPivotPoint(int32 Index, const FVector3f& Input);

		void SetUpVector(int32 Index, const FVector3f& Input);

		void SetNormalVector(int32 Index, const FVector3f& Input);

		void SetScale(int32 Index, float Input);

		void SetFoliageName(int32 Index, const FString& Input);

		void SetFoliageNames(const TArray<FString>& InputNames);

		void SetFoliagePath(FString InPath);

		FString GetFoliagePath() const;

		virtual int32 GetElementCount() const override;

		virtual void CopyEntry(int32 FromIndex, int32 ToIndex) override;

		virtual void RemoveEntries(int32 NumEntries, int32 StartIndex) override;
		
		FTransform GetFoliageTransform(int32 Id) const;

		const TManagedArray<FVector3f>& GetPivotPositions() const;
		
		TManagedArray<FVector3f>& ModifyPivotPositions();

	protected:
		void DefineSchema(int32 InitialSize = 0);

		const FManagedArrayCollection& ConstCollection;
		FManagedArrayCollection* Collection = nullptr;

		TManagedArrayAccessor<FString> NamesAttribute;
		TManagedArrayAccessor<int32> NameIdsAttribute;
		TManagedArrayAccessor<int32> BranchIdsAttribute;
		TManagedArrayAccessor<FVector3f> PivotPointsAttribute;
		TManagedArrayAccessor<FVector3f> UpVectorsAttribute;
		TManagedArrayAccessor<FVector3f> NormalVectorsAttribute;
		TManagedArrayAccessor<float> ScalesAttribute;
		TManagedArrayAccessor<float> LengthFromRootAttribute;
		TManagedArrayAccessor<int32> ParentBoneIdsAttribute;
		TManagedArrayAccessor<TArray<int32>> FoliageIdsAttribute;
		TManagedArrayAccessor<FString> FoliagePathAttribute;
	};
}
