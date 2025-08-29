// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayAccessor.h"

namespace MegaPlants::Facades
{
	/**
	 * FBoneNode contains the bone data and linked point and branch ids
	 */
	struct MEGAPLANTS_API FBoneNode
	{
		FName BoneName = NAME_None;
		int32 BoneIndex = INDEX_NONE;
		int32 ParentBoneIndex = INDEX_NONE;
		int32 PointIndex = INDEX_NONE;
		int32 BranchIndex = INDEX_NONE;
		float NjordPixelID = 0.0;

		FTransform BoneTransform{};
		FVector AbsolutePosition = FVector::ZeroVector;
	};
	
	/**
	 * FBoneFacade is used to access and manipulate the Bone data from Bones Group with in the MegaPlant's FManagedArrayCollection.
	 * NjordPixel id here is stored in vertex Group and is used for bone assignment
	 */
	class MEGAPLANTS_API FBoneFacade
	{
	public:
		FBoneFacade(FManagedArrayCollection& InCollection);
		
		FBoneFacade(const FManagedArrayCollection& InCollection);

		static void DefineSchema(FManagedArrayCollection& InCollection);
		
		bool IsValid() const;

		void GetNjordPixelIds(TArray<float>& VertexNjordIds) const;
		
		const TManagedArray<FString>& GetBoneNames() const;
		
		const TManagedArray<int32>& GetBoneParentIndices() const;
		
		const TManagedArray<FTransform>& GetBonePoses() const;

		const TManagedArray<float>& GetNjordPixelIds() const;
		
		TManagedArray<float>& ModifyNjordPixelIds();

		void CreateBoneData(TArray<FBoneNode>& Bones) const;
		
	private:
		TManagedArrayAccessor<FString> BoneName;
		TManagedArrayAccessor<int32> BoneParentIndex;
		TManagedArrayAccessor<FTransform> BonePose;
		TManagedArrayAccessor<int32> BonePointIndex;
		TManagedArrayAccessor<int32> BoneParentPointIndex;
		TManagedArrayAccessor<int32> BoneBranchIndex;
		TManagedArrayAccessor<float> NjordPixelIds;
	};
}
