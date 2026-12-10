// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimTypes.h"
#include "Animation/AnimationAsset.h"
#include "Animation/BlendSpace.h"
#include "AnimationValidationTestFixtures.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "TestHandles/AnimSequenceTestHandle.h"
#include "TestHandles/BlendSpaceTestHandle.h"
#include "TestHandles/SkeletonTestHandle.h"
#include "UObject/Class.h"

class UObject;
class USkeleton;

namespace UE::AnimationValidation::Tests
{
	namespace BlendSpace
	{
		/** The state a blend space player node owns across ticks: the sample cache, the input filter, the marker record and the normalized time; Tick drives the asset the way the node does. */
		struct ANIMATIONVALIDATIONTESTS_API FBlendSpacePlayer
		{
			FBlendSpacePlayer(UBlendSpace& InBlendSpace, float InNormalizedTime);

			// One tick of DeltaTime at the blend input, with the tick record rebuilt as the node rebuilds it per tick
			void Tick(const FVector& BlendInput, float DeltaTime, bool bLooping);

			UBlendSpace& BlendSpace;
			TArray<FBlendSampleData> SampleDataCache;
			FBlendFilter BlendFilter;
			FMarkerTickRecord MarkerTickRecord;
			FDeltaTimeRecord DeltaTimeRecord;
			FAnimNotifyQueue NotifyQueue;
			float NormalizedTime;
		};
	}

	namespace Shared
	{
		// The one-bone skeleton the shared sequences are on; a blend space that samples them sits on it. Writable only because every engine API that takes a skeleton takes it mutable
		ANIMATIONVALIDATIONTESTS_API USkeleton& TestSkeleton();

		// A shared sequence by name: 30 frames on TestSkeleton, made on first request; const, so a test that writes clones it first
		ANIMATIONVALIDATIONTESTS_API const FAnimSequenceHandle TestSequence(FName Name);

		// The same as a mesh-space rotation additive, the kind an aim offset accepts
		ANIMATIONVALIDATIONTESTS_API const FAnimSequenceHandle TestAdditiveSequence(FName Name);
	}

	namespace BlendSpace
	{
		/** The asset under test: a blend space of the class under test, once a FixtureTypes function has built one; the fixture itself states no default. */
		struct ANIMATIONVALIDATIONTESTS_API FFixture : public FFixtureBase
		{
			explicit FFixture(const UClass* InBlendSpaceClass);

			const UClass* BlendSpaceClass;
			FBlendSpaceHandle BlendSpace;

		protected:
			virtual UObject* GetAssetObject() override;
		};

		/** The states a case or a spec builds on a fixture, each returning the handles of what it created; the family's clean state is the two-sample space. */
		namespace FixtureTypes
		{
			/** The two shared sequences SetupTwoSampleBlendSpace put into the blend space, at 0 and 100 on the first axis; read-only, a case that writes on one takes SetupOwnedTwoSampleBlendSpace. */
			struct FTwoSampleBlendSpaceFixture
			{
				const FAnimSequenceHandle SequenceA;
				const FAnimSequenceHandle SequenceB;
			};

			/** The two sequences SetupOwnedTwoSampleBlendSpace made for the fixture, at the same positions; the case may write on them. */
			struct FOwnedTwoSampleBlendSpaceFixture
			{
				FAnimSequenceHandle SequenceA;
				FAnimSequenceHandle SequenceB;
			};

			// A blend space of the class on a one-bone skeleton of its own with no samples, rebuilt
			ANIMATIONVALIDATIONTESTS_API void SetupEmptyBlendSpace(FFixture& Fixture);

			// The same on a given skeleton, the shared one for a blend space that samples the shared sequences
			ANIMATIONVALIDATIONTESTS_API void SetupEmptyBlendSpace(FFixture& Fixture, USkeleton& Skeleton);

			// The two shared sequences of the additive type the class accepts (mesh-space rotation additives on an aim offset), sampled at 0 and 100 into the space the fixture has, rebuilt; the space must be on the shared skeleton
			ANIMATIONVALIDATIONTESTS_API FTwoSampleBlendSpaceFixture AddTwoSamples(FFixture& Fixture);

			// The empty blend space on the shared skeleton with the two shared samples: the family's clean state
			ANIMATIONVALIDATIONTESTS_API FTwoSampleBlendSpaceFixture SetupTwoSampleBlendSpace(FFixture& Fixture);

			// The same clean state on a skeleton and two sequences of the fixture's own, for a case that writes on a sequence or on the skeleton
			ANIMATIONVALIDATIONTESTS_API FOwnedTwoSampleBlendSpaceFixture SetupOwnedTwoSampleBlendSpace(FFixture& Fixture);

			// One one-frame sequence per position holding the bone at that position, sampled there into the fixture's empty blend space and rebuilt: a blended pose reads back as the blend input
			ANIMATIONVALIDATIONTESTS_API TArray<FAnimSequenceHandle> SetupPositionSampledBlendSpace(FFixture& Fixture, TConstArrayView<FVector> Positions, FName Bone = FName("root"));
		}
	}
}
