// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimComposite.h"
#include "Animation/AnimData/AnimDataModel.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Features/IModularFeatures.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Anim::CompositeRootMotionTest
{
	static constexpr int32 FrameRate = 30;

	// Hand-authored transient sequences evaluate as the reference pose with the default sequencer data model.
	// Suspend the model providers so new sequences use the legacy model, whose authored keys compress.
	struct FScopedLegacyAnimDataModel
	{
		TArray<UE::Anim::DataModel::IAnimationDataModels*> Providers;

		FScopedLegacyAnimDataModel()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			const FName FeatureName = UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName();
			Providers = Features.GetModularFeatureImplementations<UE::Anim::DataModel::IAnimationDataModels>(FeatureName);
			for (UE::Anim::DataModel::IAnimationDataModels* Provider : Providers)
			{
				Features.UnregisterModularFeature(FeatureName, Provider);
			}
		}

		~FScopedLegacyAnimDataModel()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			const FName FeatureName = UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName();
			for (UE::Anim::DataModel::IAnimationDataModels* Provider : Providers)
			{
				Features.RegisterModularFeature(FeatureName, Provider);
			}
		}
	};

	// A one second sequence whose root moves along X at RootSpeed units per second
	static UAnimSequence* MakeRootMotionSequence(USkeleton* Skeleton, float RootSpeed)
	{
		UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
		Sequence->SetSkeleton(Skeleton);
		Sequence->bEnableRootMotion = true;

		TArray<FVector3f> Positions;
		TArray<FQuat4f> Rotations;
		TArray<FVector3f> Scales;
		for (int32 Key = 0; Key <= FrameRate; ++Key)
		{
			Positions.Add(FVector3f(RootSpeed * static_cast<float>(Key) / static_cast<float>(FrameRate), 0.0f, 0.0f));
			Rotations.Add(FQuat4f::Identity);
			Scales.Add(FVector3f::OneVector);
		}

		IAnimationDataController& Controller = Sequence->GetController();
		Controller.OpenBracket(NSLOCTEXT("AnimCompositeRootMotionTest", "Sequence", "Create sequence"), false);
		Controller.InitializeModel();
		Controller.SetFrameRate(FFrameRate(FrameRate, 1), false);
		Controller.SetNumberOfFrames(FrameRate, false);
		Controller.AddBoneCurve(TEXT("Root"), false);
		Controller.SetBoneTrackKeys(TEXT("Root"), Positions, Rotations, Scales, false);
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);

		Sequence->CacheDerivedDataForCurrentPlatform();
		Sequence->WaitOnExistingCompression();
		return Sequence;
	}

	static void AddSegment(UAnimComposite* Composite, UAnimSequence* Sequence, float StartPos)
	{
		FAnimSegment& Segment = Composite->AnimationTrack.AnimSegments.AddDefaulted_GetRef();
		Segment.SetAnimReference(Sequence);
		Segment.StartPos = StartPos;
		Segment.AnimStartTime = 0.0f;
		Segment.AnimEndTime = Sequence->GetPlayLength();
		Segment.AnimPlayRate = 1.0f;
		Segment.LoopingCount = 1;
	}

	/**
	 * A two second composite. The root moves 10 units per second in [0, 1] and 20 units per second in [1, 2].
	 */
	struct FFixture
	{
		FScopedLegacyAnimDataModel LegacyModel;
		TStrongObjectPtr<USkeleton> Skeleton{NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient)};
		TStrongObjectPtr<UAnimComposite> Composite{NewObject<UAnimComposite>(GetTransientPackage(), NAME_None, RF_Transient)};

		FFixture()
		{
			{
				// The modifier rebuilds the reference skeleton when it goes out of scope, which must happen before
				// a sequence on this skeleton compresses
				FReferenceSkeletonModifier Modifier(Skeleton.Get());
				Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
			}

			Composite->SetSkeleton(Skeleton.Get());
			AddSegment(Composite.Get(), MakeRootMotionSequence(Skeleton.Get(), 10.0f), 0.0f);
			AddSegment(Composite.Get(), MakeRootMotionSequence(Skeleton.Get(), 20.0f), 1.0f);

			IAnimationDataController& Controller = Composite->GetController();
			Controller.OpenBracket(NSLOCTEXT("AnimCompositeRootMotionTest", "Composite", "Create composite"), false);
			Controller.InitializeModel();
			Controller.SetFrameRate(FFrameRate(FrameRate, 1), false);
			Controller.SetNumberOfFrames(2 * FrameRate, false);
			Controller.NotifyPopulated();
			Controller.CloseBracket(false);
		}
	};

	static double ExtractRootMotionX(const UAnimComposite* Composite, float CurrentTime, float DeltaTime, bool bLooping)
	{
		// UAnimComposite does not export its override, so call it through the base class virtual
		const UAnimSequenceBase* Animation = Composite;
		const FAnimExtractContext Context(static_cast<double>(CurrentTime), true, FDeltaTimeRecord(DeltaTime), bLooping);
		return Animation->ExtractRootMotion(Context).GetTranslation().X;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimCompositeExtractRootMotionTest, "System.Engine.Animation.AnimComposite.ExtractRootMotion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// UAnimSequenceBase::ExtractRootMotion reads DeltaTimeRecord.Delta as a delta from CurrentTime, as UAnimSequence does.
// A composite must give the same root motion as a sequence that plays the same range.
bool FAnimCompositeExtractRootMotionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Anim::CompositeRootMotionTest;

	FFixture Fixture;
	const UAnimComposite* Composite = Fixture.Composite.Get();
	if (!TestEqual(TEXT("The composite plays both segments"), Composite->GetPlayLength(), 2.0f))
	{
		return false;
	}

	constexpr double Tolerance = 0.01;
	TestEqual(TEXT("A forward delta inside one segment"), ExtractRootMotionX(Composite, 0.5f, 0.25f, false), 2.5, Tolerance);
	TestEqual(TEXT("A forward delta across the segment boundary"), ExtractRootMotionX(Composite, 0.75f, 0.5f, false), 7.5, Tolerance);
	TestEqual(TEXT("A backward delta across the segment boundary"), ExtractRootMotionX(Composite, 1.25f, -0.5f, false), -7.5, Tolerance);
	TestEqual(TEXT("A delta past the end stops at the end when not looping"), ExtractRootMotionX(Composite, 1.9f, 0.2f, false), 2.0, Tolerance);
	TestEqual(TEXT("A delta past the end wraps to the start when looping"), ExtractRootMotionX(Composite, 1.9f, 0.2f, true), 3.0, Tolerance);
	TestEqual(TEXT("A backward delta past the start wraps to the end when looping"), ExtractRootMotionX(Composite, 0.1f, -0.2f, true), -3.0, Tolerance);
	TestEqual(TEXT("A zero delta gives no root motion"), ExtractRootMotionX(Composite, 0.5f, 0.0f, true), 0.0, Tolerance);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
