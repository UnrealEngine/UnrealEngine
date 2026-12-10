// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookedAnimationSequenceSpec.h"

#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AttributesRuntime.h"
#include "Animation/Skeleton.h"
#include "AnimationUtils.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "CookedAnimationTestFixtures.h"
#include "Math/Transform.h"
#include "Misc/MemStack.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CookedAnimationSequenceSpec)

using namespace UE::AnimationValidation::Tests;

FText UAnimationValidationSpec_CookedAnimationSequence::GetDisplayName_Implementation() const
{
	return FText::AsCultureInvariant(TEXT("CookedAnimationSequence"));
}

FString UAnimationValidationSpec_CookedAnimationSequence::GetTags_Implementation() const
{
	return TEXT("[AnimationValidation][CookedAnimation][AnimSequence]");
}

void UAnimationValidationSpec_CookedAnimationSequence::Define()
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

	Describe(TEXT("A sequence in a cooked package"), [this]()
	{
		It(TEXT("has no data model"), [this]()
		{
			const UAnimSequence* Sequence = Fixture->Sequence;
			AssertTrue(TEXT("a cooked package offers no editor data"), FAnimationUtils::IsCookedAsset(Sequence));
			AssertFalse(TEXT("a sequence in a cooked package does not expect a data model"), Sequence->ShouldDataModelBeValid());
			AssertTrue(TEXT("a sequence in a cooked package does not construct a data model"), Sequence->GetDataModel() == nullptr);
		});

		It(TEXT("reports its sampled keys from the runtime data"), [this]()
		{
			// Nothing computes the editor-side key count for cooked data, so the runtime formula answers: a zero-length sequence still has its single key
			const UAnimSequence* Sequence = Fixture->Sequence;
			AssertEqual_Int(TEXT("the runtime key count"), Sequence->GetNumberOfSampledKeys(), 1);
			AssertEqual_Int(TEXT("the frame at time zero"), Sequence->GetFrameAtTime(0.f), 0);
		});

		It(TEXT("survives a duplication into an editable package"), [this]()
		{
			AddExpectedMessage(TEXT("was duplicated from a cooked animation asset"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

			UAnimSequence* Duplicate = DuplicateObject<UAnimSequence>(Fixture->Sequence.Get(), &Fixture->GetPackage());
			AssertIsValid(TEXT("the duplicate"), Duplicate);
			if (Duplicate)
			{
				Fixture->Adopt(Duplicate);
				AssertTrue(TEXT("the duplicate gets an empty model because its source had none to copy"), Duplicate->IsDataModelValid() && Duplicate->GetDataModel()->GetNumBoneTracks() == 0);
				Duplicate->WaitOnExistingCompression(false);
			}
		});

		It(TEXT("evaluates through a raw-data bone container on the compressed path"), [this]()
		{
			TArray<FBoneIndexType> RequiredBoneIndices;
			RequiredBoneIndices.Add(0);
			FBoneContainer BoneContainer;
			BoneContainer.InitializeTo(RequiredBoneIndices, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::None), *Fixture->Skeleton);
			BoneContainer.SetUseRAWData(true);

			FMemMark Mark(FMemStack::Get());
			FCompactPose Pose;
			Pose.SetBoneContainer(&BoneContainer);
			FBlendedCurve Curve;
			Curve.InitFrom(BoneContainer);
			UE::Anim::FStackAttributeContainer Attributes;
			FAnimationPoseData PoseData(Pose, Curve, Attributes);

			Fixture->Sequence->GetBonePose(PoseData, FAnimExtractContext(0.0));

			AssertTrue(TEXT("the root falls back to the reference pose"), Pose[FCompactPoseBoneIndex(0)].Equals(FTransform::Identity));
		});
	});
}
