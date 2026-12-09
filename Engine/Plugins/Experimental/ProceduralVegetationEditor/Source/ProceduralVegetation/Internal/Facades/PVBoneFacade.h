// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Containers/ArrayView.h"

#include "GeometryCollection/ManagedArrayAccessor.h"

namespace PV::Facades
{
	inline constexpr float DefaultMaxBoneArcLength = 5.0f;

	/**
	 * FBoneNode contains the bone data and linked point and branch ids
	 */
	struct PROCEDURALVEGETATION_API FBoneNode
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
	 * FBoneFacade is used to access and manipulate the Bone data from Bones Group with in the ProceduralVegetation's FManagedArrayCollection.
	 * The NjordPixel id used for bone assignment is a Points group attribute; it is mirrored into the Bones
	 * group so a bone set can be read back without its source Points group.
	 */
	class PROCEDURALVEGETATION_API FBoneFacade
	{
	public:
		FBoneFacade(FManagedArrayCollection& InCollection);
		
		FBoneFacade(const FManagedArrayCollection& InCollection);

		static void DefineSchema(FManagedArrayCollection& InCollection);
		
		bool IsValid() const;

		const TManagedArray<FString>& GetBoneNames() const;
		
		const TManagedArray<int32>& GetBoneParentIndices() const;
		
		const TManagedArray<FTransform>& GetBonePoses() const;

		bool CreateBoneData(TArray<FBoneNode>& OutBones, float InReductionStrength, float InMaxBoneArcLength = DefaultMaxBoneArcLength) const;

		TArray<FBoneNode> GetBoneDataFromCollection() const;

		void SetBoneDataToCollection(TConstArrayView<FBoneNode> InBones);

	private:
		TManagedArrayAccessor<FString> BoneName;
		TManagedArrayAccessor<int32> BoneParentIndex;
		TManagedArrayAccessor<int32> BoneId;
		TManagedArrayAccessor<FTransform> BonePose;
		TManagedArrayAccessor<int32> BonePointIndex;
		TManagedArrayAccessor<FVector3f> BoneAbsolutePosition;
		TManagedArrayAccessor<int32> BoneBranchIndex;
	};
}
