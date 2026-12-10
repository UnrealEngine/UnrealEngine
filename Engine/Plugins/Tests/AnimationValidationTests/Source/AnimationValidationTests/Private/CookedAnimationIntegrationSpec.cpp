// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookedAnimationIntegrationSpec.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "BlendSpaceController.h"
#include "BlendSpaceScriptingLibrary.h"
#include "CookedAnimationTestFixtures.h"
#include "Engine/SkeletalMesh.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "ReferenceSkeleton.h"
#include "TestHandles/BlendSpaceTestHandle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CookedAnimationIntegrationSpec)

using namespace UE::AnimationValidation::Tests;

FText UAnimationValidationSpec_CookedAnimationIntegration::GetDisplayName_Implementation() const
{
	return FText::AsCultureInvariant(TEXT("CookedAnimation.Integration"));
}

FString UAnimationValidationSpec_CookedAnimationIntegration::GetTags_Implementation() const
{
	return TEXT("[AnimationValidation][CookedAnimation][Integration]");
}

void UAnimationValidationSpec_CookedAnimationIntegration::Define()
{
	BeforeEach([this]()
	{
		SetupSpec();
		Fixture = MakeUnique<CookedAnimation::FFixture>();
	});

	AfterEach([this]()
	{
		TeardownSpec();
		if (Fixture.IsValid())
		{
			Fixture->Destroy();
		}
		Fixture.Reset();
	});

	Describe(TEXT("A skeleton hierarchy change"), [this]()
	{
		It(TEXT("conforms an editable montage over a cooked segment and leaves the cooked sequence as cooked"), [this]()
		{
			USkeleton& Skeleton = *Fixture->Skeleton;
			UAnimSequence* CookedSequence = Fixture->Sequence;

			// An editable montage whose only segment is the cooked sequence, the shape that broke the cooked ContentWorker editor
			TTestHandle<UAnimMontage> Montage = Fixture->Add<UAnimMontage>(TEXT("AM_OverCooked"));
			Montage->SetSkeleton(&Skeleton);
			FAnimSegment Segment;
			Segment.SetAnimReference(CookedSequence);
			Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.Add(Segment);

			// A mesh with one bone more than the skeleton, so merging it regenerates the skeleton GUID
			TTestHandle<USkeletalMesh> Mesh = Fixture->Add<USkeletalMesh>(TEXT("SKM_RootAndChild"));
			{
				FReferenceSkeletonModifier Modifier(Mesh->GetRefSkeleton(), nullptr);
				Modifier.Add(FMeshBoneInfo(FName("root"), TEXT("root"), INDEX_NONE), FTransform::Identity);
				Modifier.Add(FMeshBoneInfo(FName("child"), TEXT("child"), 0), FTransform::Identity);
			}

			// The hierarchy change skips cooked assets; the montage conforming its cooked segment says once that the segment keeps its skeleton,
			// and only the direct validation below reports the stale GUID
			AddExpectedMessage(TEXT("cannot conform to"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
			AddExpectedMessage(TEXT("Skeleton GUID is out-of-date"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

			const bool bShowProgress = false;
			AssertTrue(TEXT("merging a larger mesh into the skeleton succeeds"), Skeleton.MergeAllBonesToBoneTree(Mesh.Get(), bShowProgress));
			AssertTrue(TEXT("the merge regenerates the skeleton GUID"), CookedSequence->GetSkeletonGuid() != Skeleton.GetGuid());

			AssertTrue(TEXT("the editable montage conforms to the new skeleton GUID"), Montage->GetSkeletonGuid() == Skeleton.GetGuid());
			AssertTrue(TEXT("the cooked sequence keeps its cooked skeleton GUID"), CookedSequence->GetSkeletonGuid() != Skeleton.GetGuid());
			AssertTrue(TEXT("conforming never gave the cooked sequence a data model"), CookedSequence->GetDataModel() == nullptr);

			CookedSequence->ValidateSkeleton();
			AssertTrue(TEXT("validating the cooked sequence directly leaves it as cooked"), CookedSequence->GetSkeletonGuid() != Skeleton.GetGuid());
		});
	});

	Describe(TEXT("An editable blend space over a cooked sequence"), [this]()
	{
		It(TEXT("accepts a held frame on the cooked sequence, which has no data model to check it against, and keeps it valid"), [this]()
		{
			// The first-person pickaxe cook failure: a single-frame sample on a cooked sequence
			FBlendSpaceHandle BlendSpace = Fixture->Add<UBlendSpace>(TEXT("BS_OverCooked"), Fixture->Skeleton.Get());
			UBlendSpaceController* Controller = UBlendSpaceScriptingLibrary::GetController(BlendSpace.Get());
			AssertIsValid(TEXT("the blend space controller"), Controller);
			if (!Controller)
			{
				return;
			}

			FBlendSample NewSample(Fixture->Sequence.Get(), FVector(50.0, 0.0, 0.0), true, true);
			NewSample.bUseSingleFrameForBlending = true;
			NewSample.FrameIndexToSample = 3;

			const int32 SampleIndex = Controller->AddSample(NewSample);
			AssertEqual_Int(TEXT("the returned index"), SampleIndex, 0);

			BlendSpace->ValidateSampleData();
			AssertTrue(TEXT("the cooked sample stays valid"), SampleIndex != INDEX_NONE && BlendSpace->IsSampleValid(SampleIndex));
			AssertTrue(TEXT("the frame index is kept"), SampleIndex != INDEX_NONE && BlendSpace->GetBlendSample(SampleIndex).FrameIndexToSample == 3);
		});
	});
}
