// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceTestFixtures.h"

#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Tuple.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::AnimationValidation::Tests
{
	namespace BlendSpace
	{
		FBlendSpacePlayer::FBlendSpacePlayer(UBlendSpace& InBlendSpace, const float InNormalizedTime)
			: BlendSpace(InBlendSpace)
			, NormalizedTime(InNormalizedTime)
		{
			BlendSpace.InitializeFilter(&BlendFilter);
		}

		void FBlendSpacePlayer::Tick(const FVector& BlendInput, const float DeltaTime, const bool bLooping)
		{
			/**
			 * A sync group's shared marker names are the ones the leader may step through; for a group of one they are the blend space's own.
			 * Without them the leader finds no markers, its sync position stays invalid and the tick asserts (the shorter context constructor also reads a static the Engine module does not export).
			 */
			TArray<FName> ValidMarkerNames;
			for (const FAnimSyncMarker& Marker : BlendSpace.GetAuthoredSyncMarkers())
			{
				ValidMarkerNames.AddUnique(Marker.MarkerName);
			}

			FAnimTickRecord TickRecord(&BlendSpace, BlendInput, SampleDataCache, BlendFilter, bLooping, 1.0f, false, false, 1.0f, NormalizedTime, MarkerTickRecord);
			TickRecord.DeltaTimeRecord = &DeltaTimeRecord;
			FAnimAssetTickContext Context(DeltaTime, ERootMotionMode::NoRootMotionExtraction, true, ValidMarkerNames);
			BlendSpace.TickAssetPlayer(TickRecord, NotifyQueue, Context);
		}
	}

	namespace Shared
	{
		namespace Private
		{
			// Weak on purpose: Shared::Keep roots the objects until Release, after which nothing asks for them again
			static TWeakObjectPtr<USkeleton> SharedSkeleton;
			static TMap<TTuple<EAdditiveAnimationType, FName>, TWeakObjectPtr<UAnimSequence>> SharedSequences;

			static const FAnimSequenceHandle TestSequence(const EAdditiveAnimationType Kind, const FName Name)
			{
				TWeakObjectPtr<UAnimSequence>& Slot = SharedSequences.FindOrAdd(MakeTuple(Kind, Name));
				if (!Slot.IsValid())
				{
					const FString ObjectName = FString::Printf(TEXT("Seq_Shared_%s_%s"), *StaticEnum<EAdditiveAnimationType>()->GetNameStringByValue(Kind), *Name.ToString());
					UAnimSequence* Sequence = Keep(NewObject<UAnimSequence>(&Package(), *ObjectName, FFixtureBase::AssetFlags));
					FAnimSequenceHandle(Sequence, &TestSkeleton(), 30, Kind);
					Slot = Sequence;
				}

				return FAnimSequenceHandle(Slot.Get());
			}
		}

		USkeleton& TestSkeleton()
		{
			if (!Private::SharedSkeleton.IsValid())
			{
				USkeleton* Skeleton = Keep(NewObject<USkeleton>(&Package(), TEXT("SK_Shared"), FFixtureBase::AssetFlags));
				FSkeletonHandle(Skeleton).SingleBone();
				Private::SharedSkeleton = Skeleton;
			}

			return *Private::SharedSkeleton;
		}

		const FAnimSequenceHandle TestSequence(const FName Name)
		{
			return Private::TestSequence(AAT_None, Name);
		}

		const FAnimSequenceHandle TestAdditiveSequence(const FName Name)
		{
			return Private::TestSequence(AAT_RotationOffsetMeshSpace, Name);
		}
	}

	namespace BlendSpace
	{
		FFixture::FFixture(const UClass* InBlendSpaceClass)
			: FFixtureBase(*InBlendSpaceClass->GetName())
			, BlendSpaceClass(InBlendSpaceClass)
		{
		}

		UObject* FFixture::GetAssetObject()
		{
			return BlendSpace;
		}

		namespace FixtureTypes
		{
			void SetupEmptyBlendSpace(FFixture& Fixture)
			{
				SetupEmptyBlendSpace(Fixture, *Fixture.Add<USkeleton>(TEXT("SK_Fixture")).SingleBone());
			}

			void SetupEmptyBlendSpace(FFixture& Fixture, USkeleton& Skeleton)
			{
				Fixture.BlendSpace = Fixture.Add<UBlendSpace>(Fixture.BlendSpaceClass, TEXT("BS_Fixture"), &Skeleton);
				// The validator accepts assets only (UAnimationValidatorBase::AcceptsAsset): a fixture that is not one would pass every rule case by silence
				checkf(Fixture.BlendSpace->IsAsset(), TEXT("The fixture blend space %s is not an asset"), *Fixture.BlendSpace->GetPathName());
				Fixture.BlendSpace.Rebuild();
			}

			FTwoSampleBlendSpaceFixture AddTwoSamples(FFixture& Fixture)
			{
				checkf(Fixture.BlendSpace->GetSkeleton() == &Shared::TestSkeleton(), TEXT("The shared sequences sit on the shared skeleton; %s is on another"), *Fixture.BlendSpace->GetPathName());

				// The class says which sequences it takes (UBlendSpace::IsValidAdditiveType): an aim offset accepts mesh-space rotation additives only, the other classes anything consistent
				const bool bIsAdditiveOnly = !Fixture.BlendSpace->IsValidAdditiveType(AAT_None);
				const FTwoSampleBlendSpaceFixture Sequences
				{
					bIsAdditiveOnly ? Shared::TestAdditiveSequence(FName("A")) : Shared::TestSequence(FName("A")),
					bIsAdditiveOnly ? Shared::TestAdditiveSequence(FName("B")) : Shared::TestSequence(FName("B"))
				};
				Fixture.BlendSpace.Sample(Sequences.SequenceA, FVector(0.0, 0.0, 0.0)).Sample(Sequences.SequenceB, FVector(100.0, 0.0, 0.0)).Rebuild();

				return Sequences;
			}

			FTwoSampleBlendSpaceFixture SetupTwoSampleBlendSpace(FFixture& Fixture)
			{
				SetupEmptyBlendSpace(Fixture, Shared::TestSkeleton());

				return AddTwoSamples(Fixture);
			}

			FOwnedTwoSampleBlendSpaceFixture SetupOwnedTwoSampleBlendSpace(FFixture& Fixture)
			{
				SetupEmptyBlendSpace(Fixture);

				const EAdditiveAnimationType AdditiveType = Fixture.BlendSpace->IsValidAdditiveType(AAT_None) ? AAT_None : AAT_RotationOffsetMeshSpace;
				USkeleton* Skeleton = Fixture.BlendSpace->GetSkeleton();

				FOwnedTwoSampleBlendSpaceFixture Sequences;
				Sequences.SequenceA = Fixture.Add<UAnimSequence>(TEXT("Seq_A"), Skeleton, 30, AdditiveType);
				Sequences.SequenceB = Fixture.Add<UAnimSequence>(TEXT("Seq_B"), Skeleton, 30, AdditiveType);
				Fixture.BlendSpace.Sample(Sequences.SequenceA, FVector(0.0, 0.0, 0.0)).Sample(Sequences.SequenceB, FVector(100.0, 0.0, 0.0)).Rebuild();

				return Sequences;
			}

			TArray<FAnimSequenceHandle> SetupPositionSampledBlendSpace(FFixture& Fixture, TConstArrayView<FVector> Positions, const FName Bone)
			{
				USkeleton* Skeleton = Fixture.BlendSpace->GetSkeleton();

				TArray<FAnimSequenceHandle> Sequences;
				for (int32 Index = 0; Index < Positions.Num(); ++Index)
				{
					const FTransform Pose(Positions[Index]);
					Sequences.Add(Fixture.Add<UAnimSequence>(*FString::Printf(TEXT("Seq_Position%d"), Index), Skeleton, 1).BoneTrack(Bone, { Pose, Pose }));
					Fixture.BlendSpace.Sample(Sequences.Last(), Positions[Index]);
				}
				Fixture.BlendSpace.Rebuild();

				return Sequences;
			}
		}
	}
}
