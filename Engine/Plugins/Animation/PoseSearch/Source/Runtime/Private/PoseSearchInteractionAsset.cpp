// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionAsset.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "PoseSearch/PoseSearchAssetSampler.h"
#include "PoseSearch/PoseSearchMirrorDataCache.h"

#if ENABLE_ANIM_DEBUG && WITH_EDITOR
#include "DrawDebugHelpers.h"
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchInteractionAsset)

namespace UE::PoseSearch
{

static FVector FindReferencePosition(const TArrayView<const FTransform> Transforms, const TArrayView<float> NormalizedWarpingWeightTranslation)
{
	const int32 Num = Transforms.Num();
	check(Num == NormalizedWarpingWeightTranslation.Num());

	FVector PositionsSum = FVector::ZeroVector;
	for (int32 ItemIndex = 0; ItemIndex < Num; ++ItemIndex)
	{
		PositionsSum += Transforms[ItemIndex].GetTranslation() * NormalizedWarpingWeightTranslation[ItemIndex];
	}

	return PositionsSum;
}

static FQuat FindReferenceOrientationNoBanking(const TArrayView<const FTransform> Transforms, const TArrayView<int32> SortedByWarpingWeightRotationItemIndex, const TArrayView<float> NormalizedWarpingWeightRotation)
{
	const int32 Num = Transforms.Num();
	check(Num > 0 && Num == SortedByWarpingWeightRotationItemIndex.Num() && Num == NormalizedWarpingWeightRotation.Num());

	// @todo: use a Slerp or a proper FastLerp
	// for now we don't account for the shortest path while FastLerping those queternion together
	FQuat WeightedQuaternion = FQuat::Identity * 0.f;
	for (int32 ItemIndex : SortedByWarpingWeightRotationItemIndex)
	{
		WeightedQuaternion += Transforms[ItemIndex].GetRotation() * NormalizedWarpingWeightRotation[ItemIndex];
	}
	WeightedQuaternion.Normalize();
	return WeightedQuaternion;
}

static FQuat FindReferenceOrientationFullBanking(const TArrayView<const FTransform> Transforms, const TArrayView<int32> SortedByWarpingWeightRotationItemIndex, const TArrayView<float> NormalizedWarpingWeightRotation)
{
	const int32 Num = Transforms.Num();

	check(Num > 0 && Num == SortedByWarpingWeightRotationItemIndex.Num() && Num == NormalizedWarpingWeightRotation.Num());

	if (Num > 1)
	{
		const int32 LastItemIndex = Num - 1;
		FVector OtherItemsPositionsSum = Transforms[SortedByWarpingWeightRotationItemIndex[0]].GetTranslation();
		for (int32 ItemIndex = 1; ItemIndex < LastItemIndex; ++ItemIndex)
		{
			OtherItemsPositionsSum += Transforms[SortedByWarpingWeightRotationItemIndex[ItemIndex]].GetTranslation();
		}

		const FVector OtherItemsPositionAverage = OtherItemsPositionsSum / LastItemIndex;
		const FVector DeltaPosition = OtherItemsPositionAverage - Transforms[SortedByWarpingWeightRotationItemIndex[LastItemIndex]].GetTranslation();

		if (!DeltaPosition.IsNearlyZero())
		{
			return DeltaPosition.ToOrientationQuat();
		}
	}

	return FindReferenceOrientationNoBanking(Transforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation);
}

static FQuat FindReferenceOrientation(const TArrayView<const FTransform> Transforms, const TArrayView<int32> SortedByWarpingWeightRotationItemIndex, const TArrayView<float> NormalizedWarpingWeightRotation, float WarpingBankingWeight)
{
	if (WarpingBankingWeight < UE_KINDA_SMALL_NUMBER)
	{
		return FindReferenceOrientationNoBanking(Transforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation);
	}

	if (WarpingBankingWeight > 1.f - UE_KINDA_SMALL_NUMBER)
	{
		return FindReferenceOrientationFullBanking(Transforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation);
	}

	return FQuat::Slerp(
		FindReferenceOrientationNoBanking(Transforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation),
		FindReferenceOrientationFullBanking(Transforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation),
		WarpingBankingWeight);
}

void Normalize(TArrayView<float> Array, int32 IndexToExclude = INDEX_NONE)
{
	const int32 Num = Array.Num();
	check(Num >= 2);

	float Sum = 0.f;
	for (int32 Index = 0; Index < Num; ++Index)
	{
		if (Index != IndexToExclude)
		{
			Sum += Array[Index];
		}
	}

	if (Sum > UE_KINDA_SMALL_NUMBER)
	{
		for (int32 Index = 0; Index < Num; ++Index)
		{
			if (Index != IndexToExclude)
			{
				Array[Index] /= Sum;
			}
		}
	}
	else
	{
		const float HomogeneousWeight = (IndexToExclude == INDEX_NONE) ? 1.f / Num : 1.f / (Num - 1);
		for (int32 Index = 0; Index < Num; ++Index)
		{
			if (Index != IndexToExclude)
			{
				Array[Index] = HomogeneousWeight;
			}
		}
	}
}

bool CalculateFullAlignedActorRootBoneTransform(const FTransform& ActorRootBoneTransform, const FTransform& AssetRootBoneTransform, 
	const FVector& ActorsReferencePosition, const FVector& AssetReferencePosition,
	float WarpingBankingWeight, FTransform& OutFullAlignedActorRootBoneTransform, const UWorld* DebugWorld = nullptr)
{
	const FVector ActorRootBonePosition = ActorRootBoneTransform.GetLocation();
	const FVector AssetRootBonePosition = AssetRootBoneTransform.GetLocation();
				
	const FVector AssetReferencePositionLocal = AssetRootBoneTransform.InverseTransformPosition(AssetReferencePosition);
	const FVector ActorsReferencePositionFromAsset = ActorRootBoneTransform.TransformPosition(AssetReferencePositionLocal);

	const FVector ActorsReferenceDisplacementFromAsset = ActorsReferencePositionFromAsset - ActorRootBonePosition;
	const FVector ActorsReferenceDisplacement = ActorsReferencePosition - ActorRootBonePosition;

	const float ActorsReferenceDisplacementFromAssetLength = ActorsReferenceDisplacementFromAsset.Length();
	const float ActorsReferenceDisplacementLength = ActorsReferenceDisplacement.Length();

	if (ActorsReferenceDisplacementFromAssetLength > UE_SMALL_NUMBER && ActorsReferenceDisplacementLength > UE_SMALL_NUMBER)
	{
		const FVector ActorsReferenceDisplacementWithReducedBanking(ActorsReferenceDisplacement.X, ActorsReferenceDisplacement.Y,
			FMath::Lerp(ActorsReferenceDisplacementFromAsset.Z, ActorsReferenceDisplacement.Z, WarpingBankingWeight));
		const FQuat DeltaRotation = FQuat::FindBetweenVectors(ActorsReferenceDisplacementFromAsset, ActorsReferenceDisplacementWithReducedBanking);

		OutFullAlignedActorRootBoneTransform.SetLocation(ActorsReferencePosition - ActorsReferenceDisplacement * (ActorsReferenceDisplacementFromAssetLength / ActorsReferenceDisplacementLength));
		OutFullAlignedActorRootBoneTransform.SetRotation(ActorRootBoneTransform.GetRotation() * DeltaRotation);
		OutFullAlignedActorRootBoneTransform.SetScale3D(ActorRootBoneTransform.GetScale3D());
		
#if ENABLE_ANIM_DEBUG && WITH_EDITOR
		DrawDebugLine(DebugWorld, ActorsReferencePosition, ActorRootBonePosition, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f);
		DrawDebugLine(DebugWorld, ActorsReferencePositionFromAsset, ActorRootBonePosition, FColorList::Red, false, 0.f, SDPG_Foreground, 0.f);
		const FVector ReconstructedForDebug = DeltaRotation.RotateVector(ActorsReferenceDisplacementFromAsset) + ActorRootBonePosition;
		DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, ReconstructedForDebug), 5.f, 16, FColorList::Red, false, 0.f, SDPG_Foreground, 0.f, false);
		
		// asset actor drawing 
		DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, AssetRootBonePosition), 5.f, 16, FColorList::Green, false, 0.f, SDPG_Foreground, 0.f, false);
		DrawDebugLine(DebugWorld, AssetRootBonePosition, AssetRootBonePosition + AssetRootBoneTransform.GetRotation().RotateVector(FVector::XAxisVector) * 10, FColorList::Green, false, 0.f, SDPG_Foreground, 0.f);
		
		DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, ActorRootBonePosition), 5.f, 16, FColorList::Green, false, 0.f, SDPG_Foreground, 0.f, false);
		DrawDebugLine(DebugWorld, ActorRootBonePosition, ActorRootBonePosition + ActorRootBoneTransform.GetRotation().RotateVector(FVector::XAxisVector) * 10, FColorList::Green, false, 0.f, SDPG_Foreground, 0.f);
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR

		return true;
	}

	OutFullAlignedActorRootBoneTransform = ActorRootBoneTransform;
	return false;
}

} // namespace UE::PoseSearch

bool UPoseSearchInteractionAsset::IsLooping() const
{
	float CommonPlayLength = -1.f;
	for (const FPoseSearchInteractionAssetItem& Item : Items)
	{
		if (const UAnimationAsset* AnimationAsset = Item.Animation.Get())
		{
			if (const UAnimSequenceBase* SequenceBase = Cast<UAnimSequenceBase>(AnimationAsset))
			{
				if (!SequenceBase->bLoop)
				{
					return false;
				}
			}
			else if (const UBlendSpace* BlendSpace = Cast<UBlendSpace>(AnimationAsset))
			{
				if (!BlendSpace->bLoop)
				{
					return false;
				}
			}
			else
			{
				UE_LOG(LogPoseSearch, Warning, TEXT("UPoseSearchInteractionAsset::IsLooping non fully supported UAnimationAsset derived type '%s' used as item in '%s'"), *AnimationAsset->GetClass()->GetName(), *GetName());
				return false;
			}

			if (CommonPlayLength < 0.f)
			{
				CommonPlayLength = AnimationAsset->GetPlayLength();
			}
			else if (!FMath::IsNearlyEqual(CommonPlayLength, AnimationAsset->GetPlayLength()))
			{
				return false;
			}
		}
	}
	return true;
}

bool UPoseSearchInteractionAsset::HasRootMotion() const
{
	bool bHasAtLeastOneValidItem = false;
	bool bHasRootMotion = true;

	for (const FPoseSearchInteractionAssetItem& Item : Items)
	{
		if (const UAnimationAsset* AnimationAsset = Item.Animation.Get())
		{
			if (const UAnimSequenceBase* SequenceBase = Cast<UAnimSequenceBase>(AnimationAsset))
			{
				bHasRootMotion &= SequenceBase->HasRootMotion();
			}
			else if (const UBlendSpace* BlendSpace = Cast<UBlendSpace>(AnimationAsset))
			{
				BlendSpace->ForEachImmutableSample([&bHasRootMotion](const FBlendSample& Sample)
				{
					if (const UAnimSequence* Sequence = Sample.Animation.Get())
					{
						bHasRootMotion &= Sequence->HasRootMotion();
					}
				});
			}
			else
			{
				UE_LOG(LogPoseSearch, Warning, TEXT("UPoseSearchInteractionAsset::HasRootMotion non fully supported UAnimationAsset derived type '%s' used as item in '%s'"), *AnimationAsset->GetClass()->GetName(), *GetName());
			}
			bHasAtLeastOneValidItem = true;
		}
	}

	return bHasAtLeastOneValidItem && bHasRootMotion;
}

float UPoseSearchInteractionAsset::GetPlayLength(const FVector& BlendParameters) const
{
	float MaxPlayLength = 0.f;
	for (const FPoseSearchInteractionAssetItem& Item : Items)
	{
		if (const UAnimationAsset* AnimationAsset = Item.Animation.Get())
		{
			if (const UBlendSpace* BlendSpace = Cast<UBlendSpace>(AnimationAsset))
			{
				int32 TriangulationIndex = 0;
				TArray<FBlendSampleData> BlendSamples;
				BlendSpace->GetSamplesFromBlendInput(BlendParameters, BlendSamples, TriangulationIndex, true);
				const float PlayLength = BlendSpace->GetAnimationLengthFromSampleData(BlendSamples);
				MaxPlayLength = FMath::Max(MaxPlayLength, PlayLength);
			}
			else
			{
				MaxPlayLength = FMath::Max(MaxPlayLength, AnimationAsset->GetPlayLength());
			}
		}
	}
	return MaxPlayLength;
}

UAnimationAsset* UPoseSearchInteractionAsset::GetAnimationAsset(const UE::PoseSearch::FRole& Role) const
{
	for (const FPoseSearchInteractionAssetItem& Item : Items)
	{
		if (Item.Role == Role)
		{
			return Item.Animation;
		}
	}
	return nullptr;
}

FTransform UPoseSearchInteractionAsset::GetOrigin(const UE::PoseSearch::FRole& Role) const
{
	for (const FPoseSearchInteractionAssetItem& Item : Items)
	{
		if (Item.Role == Role)
		{
			return Item.Origin;
		}
	}
	return FTransform::Identity;
}

#if WITH_EDITOR
FTransform UPoseSearchInteractionAsset::GetDebugWarpOrigin(const UE::PoseSearch::FRole& Role, bool bComposeWithDebugWarpOffset) const
{
	for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
	{
		const FPoseSearchInteractionAssetItem& Item = Items[ItemIndex];
		if (Item.Role == Role)
		{
#if WITH_EDITORONLY_DATA
			if (bComposeWithDebugWarpOffset && bEnableDebugWarp && DebugWarpOffsets.IsValidIndex(ItemIndex))
			{
				return DebugWarpOffsets[ItemIndex] * Item.Origin;
			}
#endif // WITH_EDITORONLY_DATA

			return Item.Origin;
		}
	}
	return FTransform::Identity;
}

USkeletalMesh* UPoseSearchInteractionAsset::GetPreviewMesh(const UE::PoseSearch::FRole& Role) const
{
	for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
	{
		const FPoseSearchInteractionAssetItem& Item = Items[ItemIndex];
		if (Item.Role == Role)
		{
			return Item.PreviewMesh.Get();
		}
	}
	return nullptr;
}

#endif // WITH_EDITOR

void UPoseSearchInteractionAsset::CalculateWarpTransforms(float Time, float TimeOffset, const TConstArrayView<const FTransform> ActorRootBoneTransforms, TArrayView<FTransform> FullAlignedActorRootBoneTransforms,
	const TConstArrayView<const UMirrorDataTable*> MirrorDataTables, const TConstArrayView<TObjectPtr<const UObject>> DebugAnimContexts) const
{
	using namespace UE::PoseSearch;

	check(ActorRootBoneTransforms.Num() == GetNumRoles());
	check(FullAlignedActorRootBoneTransforms.Num() == GetNumRoles());
	
	const int32 ItemsNum = Items.Num();
	if (ItemsNum < 2)
	{
		for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
		{
			FullAlignedActorRootBoneTransforms[ItemIndex] = ActorRootBoneTransforms[ItemIndex];
		}
	}
	else
	{
		TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> AssetRootBoneTransforms;
		AssetRootBoneTransforms.SetNum(ItemsNum);

		TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> OffsettedAssetRootBoneTransforms;
		OffsettedAssetRootBoneTransforms.SetNum(ItemsNum);

		// ItemIndex is the RoleIndex and Role = Item.Role
		for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
		{
			const FPoseSearchInteractionAssetItem& Item = Items[ItemIndex];

			// sampling the AnimationAsset to extract the current time transform and the initial (time of 0) transform
			const FAnimationAssetSampler Sampler(Item.Animation, Item.Origin);
			AssetRootBoneTransforms[ItemIndex] = Sampler.ExtractRootTransform(Time);

			if (MirrorDataTables.IsValidIndex(ItemIndex) && MirrorDataTables[ItemIndex])
			{
				const FMirrorDataCache MirrorDataCache(MirrorDataTables[ItemIndex]);
				AssetRootBoneTransforms[ItemIndex] = MirrorDataCache.MirrorTransform(AssetRootBoneTransforms[ItemIndex]);

				if (TimeOffset > UE_KINDA_SMALL_NUMBER)
				{
					OffsettedAssetRootBoneTransforms[ItemIndex] = MirrorDataCache.MirrorTransform(Sampler.ExtractRootTransform(Time + TimeOffset));
				}
			}
			else if (TimeOffset > UE_KINDA_SMALL_NUMBER)
			{
				OffsettedAssetRootBoneTransforms[ItemIndex] = Sampler.ExtractRootTransform(Time + TimeOffset);
			}

#if ENABLE_ANIM_DEBUG && WITH_EDITOR
			if (Items[ItemIndex].Animation)
			{
				// array containing the bone index of the root bone (0)
				TArray<uint16, TInlineAllocator<1>> BoneIndices;
				BoneIndices.SetNumZeroed(1);

				// extracting the pose, containing only the root bone from the Sampler 
				FMemMark Mark(FMemStack::Get());
				FCompactPose Pose;
				FBoneContainer BoneContainer;
				BoneContainer.InitializeTo(BoneIndices, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Items[ItemIndex].Animation->GetSkeleton());
				Pose.SetBoneContainer(&BoneContainer);
				Sampler.ExtractPose(Time, Pose);

				// making sure the animation root bone transform is Identity, so we can confuse the root with the root BONE transform and preserve performances!
				const FTransform& RootBoneTransform = Pose.GetBones()[0];
				if (!RootBoneTransform.Equals(FTransform::Identity))
				{
					const FVector Pos = RootBoneTransform.GetLocation();
					const FRotator Rot(RootBoneTransform.GetRotation());
					UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionAsset::CalculateWarpTransforms unsupported non identity root bone in %s at time %f Pos(%f, %f, %f), Rot(%f, %f, %f)"), *Items[ItemIndex].Animation->GetName(), Time, Pos.X, Pos.Y, Pos.Z, Rot.Pitch, Rot.Yaw, Rot.Roll);
				}
			}
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR
		}

		TArray<float, TInlineAllocator<PreallocatedRolesNum>> NormalizedWarpingWeightTranslation;
		NormalizedWarpingWeightTranslation.SetNumUninitialized(ItemsNum);
		for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
		{
			NormalizedWarpingWeightTranslation[ItemIndex] = Items[ItemIndex].WarpingWeightTranslation;
		}
		Normalize(NormalizedWarpingWeightTranslation);
		
		const FVector AssetReferencePosition = FindReferencePosition(AssetRootBoneTransforms, NormalizedWarpingWeightTranslation);
		const FVector ActorsReferencePosition = FindReferencePosition(ActorRootBoneTransforms, NormalizedWarpingWeightTranslation);

		const UWorld* DebugWorld = nullptr;
#if ENABLE_ANIM_DEBUG && WITH_EDITOR
		for (const TObjectPtr<const UObject>& DebugAnimContextPtr : DebugAnimContexts)
		{
			if (const UObject* Outer = DebugAnimContextPtr->GetOuter())
			{
				DebugWorld = Outer->GetWorld();
				if (DebugWorld)
				{
					break;
				}
			}
		}
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR

		if (MinimalTranslationWeight > 0.f)
		{
			// finding FullAlignedActorRootBoneTransforms with the minimal possible translations
			for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
			{
				if (!CalculateFullAlignedActorRootBoneTransform(ActorRootBoneTransforms[ItemIndex], AssetRootBoneTransforms[ItemIndex], 
					ActorsReferencePosition, AssetReferencePosition, WarpingBankingWeight, FullAlignedActorRootBoneTransforms[ItemIndex], DebugWorld))
				{
					// finding the references without the ItemIndex, since the current actors and asset references are too close to ActorRootBoneTransforms[ItemIndex] and AssetRootBoneTransforms[ItemIndex]
					TArray<float, TInlineAllocator<PreallocatedRolesNum>> NormalizedWarpingWeightTranslationWithoutItemIndex;
					NormalizedWarpingWeightTranslationWithoutItemIndex = NormalizedWarpingWeightTranslation;
					NormalizedWarpingWeightTranslationWithoutItemIndex[ItemIndex] = 0.f;

					Normalize(NormalizedWarpingWeightTranslationWithoutItemIndex, ItemIndex);

					const FVector AssetReferencePositionWithoutItemIndex = FindReferencePosition(AssetRootBoneTransforms, NormalizedWarpingWeightTranslationWithoutItemIndex);
					const FVector ActorsReferencePositionWithoutItemIndex = FindReferencePosition(ActorRootBoneTransforms, NormalizedWarpingWeightTranslationWithoutItemIndex);

#if ENABLE_ANIM_DEBUG && WITH_EDITOR
					DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, AssetReferencePositionWithoutItemIndex), 8.f, 16, FColorList::Black, false, 0.f, SDPG_Foreground, 0.f, false);
					DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, ActorsReferencePositionWithoutItemIndex), 8.f, 16, FColorList::Black, false, 0.f, SDPG_Foreground, 0.f, false);
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR

					if (CalculateFullAlignedActorRootBoneTransform(ActorRootBoneTransforms[ItemIndex], AssetRootBoneTransforms[ItemIndex],
						ActorsReferencePositionWithoutItemIndex, AssetReferencePositionWithoutItemIndex, WarpingBankingWeight, FullAlignedActorRootBoneTransforms[ItemIndex], DebugWorld))
					{
						FullAlignedActorRootBoneTransforms[ItemIndex].SetLocation(ActorRootBoneTransforms[ItemIndex].GetLocation());
					}
					else
					{
						UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionAsset::CalculateWarpTransforms actors are too close to each other to be able to calculate warp transforms ['%s' at time %f]"), *GetName(), Time);
					}
				}
			}

#if ENABLE_ANIM_DEBUG && WITH_EDITOR
			DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, AssetReferencePosition), 5.f, 16, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f, false);
			DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, ActorsReferencePosition), 5.f, 16, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f, false);
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR
		}
		
		if (MinimalTranslationWeight < 1.f)
		{
			TArray<int32, TInlineAllocator<PreallocatedRolesNum>> SortedByWarpingWeightRotationItemIndex;
			TArray<float, TInlineAllocator<PreallocatedRolesNum>> NormalizedWarpingWeightRotation;
			SortedByWarpingWeightRotationItemIndex.SetNum(ItemsNum);
			NormalizedWarpingWeightRotation.SetNum(ItemsNum);
		
			float WarpingWeightRotationSum = 0.f;
			for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
			{
				SortedByWarpingWeightRotationItemIndex[ItemIndex] = ItemIndex;
				WarpingWeightRotationSum += Items[ItemIndex].WarpingWeightRotation;
			}

			const float NormalizedHomogeneousWeight = 1.f / ItemsNum;
			if (WarpingWeightRotationSum > UE_KINDA_SMALL_NUMBER)
			{
				SortedByWarpingWeightRotationItemIndex.Sort([this](const int32 A, const int32 B)
					{
						return Items[A].WarpingWeightRotation < Items[B].WarpingWeightRotation;
					});

				for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
				{
					NormalizedWarpingWeightRotation[ItemIndex] = Items[ItemIndex].WarpingWeightRotation / WarpingWeightRotationSum;
				}
			}
			else
			{
				for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
				{
					NormalizedWarpingWeightRotation[ItemIndex] = NormalizedHomogeneousWeight;
				}
			}

			const FQuat AssetReferenceOrientation = FindReferenceOrientation(AssetRootBoneTransforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation, WarpingBankingWeight);
			const FQuat ActorsReferenceOrientation = FindReferenceOrientation(ActorRootBoneTransforms, SortedByWarpingWeightRotationItemIndex, NormalizedWarpingWeightRotation, WarpingBankingWeight);

			FQuat WeightedActorsReferenceOrientation = ActorsReferenceOrientation;
			if (WarpingWeightRotationSum > UE_KINDA_SMALL_NUMBER)
			{
				// ItemIndex are in order of WarpingWeightRotation. the last one is the one with the highest most WarpingWeightRotation, the most "important"
				for (int32 ItemIndex : SortedByWarpingWeightRotationItemIndex)
				{
					const FPoseSearchInteractionAssetItem& Item = Items[ItemIndex];
					if (NormalizedWarpingWeightRotation[ItemIndex] > NormalizedHomogeneousWeight)
					{
						// NormalizedHomogeneousWeight is one only if ItemsNum is one, 
						// BUT NormalizedWarpingWeightRotation[ItemIndex] > NormalizedHomogeneousWeight should always be false
						check(!FMath::IsNearlyEqual(NormalizedHomogeneousWeight, 1.f));

						// how much this item wants to reorient the ReferenceOrientation from the homogeneous "fair" value
						const float SlerpParam = (NormalizedWarpingWeightRotation[ItemIndex] - NormalizedHomogeneousWeight) / (1.f - NormalizedHomogeneousWeight);

						// calculating the reference orientation relative to the character
						// AssetReferenceOrientation in actor world orientation
						const FQuat ActorAssetReferenceOrientation = ActorRootBoneTransforms[ItemIndex].GetRotation() * (AssetRootBoneTransforms[ItemIndex].GetRotation().Inverse() * AssetReferenceOrientation);

						WeightedActorsReferenceOrientation = FQuat::Slerp(WeightedActorsReferenceOrientation, ActorAssetReferenceOrientation, SlerpParam);
					}
				}
			}

			// aligning all the actors to ActorsReferencePosition, WeightedActorsReferenceOrientation
			const FTransform AssetReferenceTransform(AssetReferenceOrientation, AssetReferencePosition);
			const FTransform ActorsReferenceTransform(WeightedActorsReferenceOrientation, ActorsReferencePosition);
			const FTransform AssetReferenceInverseTransform = AssetReferenceTransform.Inverse();

			// blend FullAlignedActorRootBoneTransforms with what has been calcualted by finding FullAlignedActorRootBoneTransforms with the minimal possible translations
			for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
			{
				const FTransform WantedFullAlignedActorRootBoneTransforms = (AssetRootBoneTransforms[ItemIndex] * AssetReferenceInverseTransform) * ActorsReferenceTransform;
				if (MinimalTranslationWeight > 0.f)
				{
					FullAlignedActorRootBoneTransforms[ItemIndex].SetLocation(FMath::Lerp<FVector>(WantedFullAlignedActorRootBoneTransforms.GetLocation(), FullAlignedActorRootBoneTransforms[ItemIndex].GetLocation(), MinimalTranslationWeight));
					FullAlignedActorRootBoneTransforms[ItemIndex].SetRotation(FQuat::Slerp(WantedFullAlignedActorRootBoneTransforms.GetRotation(), FullAlignedActorRootBoneTransforms[ItemIndex].GetRotation(), MinimalTranslationWeight));
					FullAlignedActorRootBoneTransforms[ItemIndex].SetScale3D(FMath::Lerp<FVector>(WantedFullAlignedActorRootBoneTransforms.GetScale3D(), FullAlignedActorRootBoneTransforms[ItemIndex].GetScale3D(), MinimalTranslationWeight));
				}
				else
				{
					FullAlignedActorRootBoneTransforms[ItemIndex] = WantedFullAlignedActorRootBoneTransforms;
				}
			}

#if ENABLE_ANIM_DEBUG && WITH_EDITOR
			DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, AssetReferencePosition), 5.f, 16, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f, false);
			DrawDebugCircle(DebugWorld, FMatrix(FVector::ZAxisVector, FVector::XAxisVector, FVector::YAxisVector, ActorsReferencePosition), 5.f, 16, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f, false);

			DrawDebugLine(DebugWorld, AssetReferencePosition, AssetReferencePosition + ActorsReferenceOrientation.RotateVector(FVector::XAxisVector) * 10.f, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f);
			DrawDebugLine(DebugWorld, ActorsReferencePosition, ActorsReferencePosition + ActorsReferenceOrientation.RotateVector(FVector::XAxisVector) * 10.f, FColorList::Blue, false, 0.f, SDPG_Foreground, 0.f);
#endif // ENABLE_ANIM_DEBUG && WITH_EDITOR
		}

		if (TimeOffset > UE_KINDA_SMALL_NUMBER)
		{
			for (int32 ItemIndex = 0; ItemIndex < ItemsNum; ++ItemIndex)
			{
				// calculating the delta transform that move the root bone from Time to Time + TimeOffset
				const FTransform DeltaAssetRootBoneTransform = OffsettedAssetRootBoneTransforms[ItemIndex].GetRelativeTransform(AssetRootBoneTransforms[ItemIndex]);
				FullAlignedActorRootBoneTransforms[ItemIndex] = DeltaAssetRootBoneTransform * FullAlignedActorRootBoneTransforms[ItemIndex];
			}
		}
	}
}
