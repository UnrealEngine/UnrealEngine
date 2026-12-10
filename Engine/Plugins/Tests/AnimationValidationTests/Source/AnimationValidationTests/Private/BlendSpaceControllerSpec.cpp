// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceControllerSpec.h"

#include "Animation/AimOffsetBlendSpace.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/Skeleton.h"
#include "BlendSpaceController.h"
#include "BlendSpaceScriptingLibrary.h"
#include "BlendSpaceTestFixtures.h"
#include "Editor.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "UObject/Package.h"

#include <limits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendSpaceControllerSpec)

using namespace UE::AnimationValidation::Tests;
using namespace UE::AnimationValidation::Tests::BlendSpace;

FText UAnimationValidationSpec_BlendSpaceController::GetDisplayName_Implementation() const
{
	return FText::AsCultureInvariant(TEXT("BlendSpace.Controller"));
}

FString UAnimationValidationSpec_BlendSpaceController::GetTags_Implementation() const
{
	return TEXT("[AnimationValidation][BlendSpace][Controller]");
}

void UAnimationValidationSpec_BlendSpaceController::Define()
{
	DescribedFunctions.Reset();

	// The module's shared sequences, read by every It and written by none; an It that writes takes a copy (SequenceA.Clone())
	const FAnimSequenceHandle SequenceA = Shared::TestSequence(FName("A"));
	const FAnimSequenceHandle SequenceB = Shared::TestSequence(FName("B"));

	BeforeEach([this, SequenceA, SequenceB]()
	{
		SetupFixture();
		Fixture->BlendSpace
			.Sample(SequenceA, FVector(0.0, 0.0, 0.0))
			.Sample(SequenceB, FVector(100.0, 0.0, 0.0))
			.Rebuild();
		Recorder->Clear();
	});

	AfterEach([this]()
	{
		TeardownFixture();
	});

	DescribeFunction(TEXT("GetBlendSpace"), [this, SequenceA]()
	{
		It(TEXT("returns the owning blend space"), [this]()
		{
			AssertTrue(TEXT("GetBlendSpace returns the owning blend space"), Controller().GetBlendSpace() == &BlendSpace());
		});
		It(TEXT("is null on a controller a script constructed, whose every operation is refused with one line"), [this, SequenceA]()
		{
			UBlendSpaceController* EmptyController = NewObject<UBlendSpaceController>(GetTransientPackage());
			AssertTrue(TEXT("an empty controller has no blend space"), EmptyController->GetBlendSpace() == nullptr);

			// One line per operation, so a function without the guard shows up as a count mismatch (or a crash)
			ExpectRejection(TEXT("no blend space"), 11);
			AssertEqual_Int(TEXT("AddSample"), EmptyController->AddSample(FBlendSample()), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("AddAnimationSample"), EmptyController->AddAnimationSample(SequenceA, FVector::ZeroVector), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("DuplicateSample"), EmptyController->DuplicateSample(0, FVector::ZeroVector), static_cast<int32>(INDEX_NONE));
			AssertFalse(TEXT("MoveSample"), EmptyController->MoveSample(0, FVector::ZeroVector));
			AssertFalse(TEXT("RemoveSample"), EmptyController->RemoveSample(0));
			AssertFalse(TEXT("ReplaceSampleAnimation"), EmptyController->ReplaceSampleAnimation(0, SequenceA));
			AssertFalse(TEXT("UpdateSample"), EmptyController->UpdateSample(0, FBlendSample()));
			AssertFalse(TEXT("SetAxisParameter"), EmptyController->SetAxisParameter(0, FBlendParameter()));
			AssertFalse(TEXT("ClearSamples"), EmptyController->ClearSamples());
			EmptyController->OpenBracket(FText::GetEmpty());
			EmptyController->CloseBracket();
		});
		It(TEXT("is not handed out for the class default object"), [this]()
		{
			UBlendSpace* DefaultObject = GetMutableDefault<UBlendSpace>(BlendSpace().GetClass());
			AssertTrue(TEXT("the default object has no controller"), UBlendSpaceScriptingLibrary::GetController(DefaultObject) == nullptr);
		});
	});

	DescribeFunction(TEXT("AddSample"), [this]()
	{
		It(TEXT("adds the sample with its settings"), [this]()
		{
			// Settings the validator accepts together: a held frame ignores the rate scale, and a mirror needs a mirror table
			FBlendSample HeldSample = Sample(0);
			HeldSample.SampleValue = FVector(50.0, 0.0, 0.0);
			HeldSample.bUseSingleFrameForBlending = true;
			HeldSample.FrameIndexToSample = 10;
			HeldSample.bIncludeInAnalyseAll = false;

			FBlendSample FastSample = Sample(0);
			FastSample.SampleValue = FVector(75.0, 0.0, 0.0);
			FastSample.RateScale = 2.0f;

			AssertEqual_Int(TEXT("the new index"), Controller().AddSample(HeldSample), 2);
			AssertEqual_Int(TEXT("the second new index"), Controller().AddSample(FastSample), 3);

			AssertTrue(TEXT("the single frame flag"), Sample(2).bUseSingleFrameForBlending);
			AssertEqual_Int(TEXT("the frame index"), Sample(2).FrameIndexToSample, 10);
			AssertFalse(TEXT("the analyse-all flag"), Sample(2).bIncludeInAnalyseAll);
			AssertEqual_Float(TEXT("the rate scale"), Sample(3).RateScale, 2.0f);
			AssertEqual_Int(TEXT("SampleAdded broadcasts"), Recorder->Count(EBlendSpaceNotifyType::SampleAdded), 2);
		});
		It(TEXT("rejects a rate scale outside the clamp with BLENDSPACE-0011"), [this]()
		{
			FBlendSample NewSample = Sample(0);
			NewSample.SampleValue = FVector(50.0, 0.0, 0.0);
			NewSample.RateScale = 100.0f;

			ExpectRejection(TEXT("AddSample: BLENDSPACE-0011"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddSample(NewSample), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});
		It(TEXT("rejects a held frame its animation does not have with BLENDSPACE-0009"), [this]()
		{
			FBlendSample NewSample = Sample(0);
			NewSample.SampleValue = FVector(50.0, 0.0, 0.0);
			NewSample.bUseSingleFrameForBlending = true;
			NewSample.FrameIndexToSample = 99;

			ExpectRejection(TEXT("AddSample: BLENDSPACE-0009"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddSample(NewSample), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			FBlendSample NewSample = Sample(0);
			NewSample.SampleValue = FVector(50.0, 0.0, 0.0);
			NewSample.RateScale = 2.0f;
			Controller().AddSample(NewSample);

			AssertTrue(TEXT("undo takes the sample away"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
			AssertTrue(TEXT("redo brings it back with its settings"), GEditor->RedoTransaction() && BlendSpace().GetNumSamples() == 3 && Sample(2).RateScale == 2.0f);
		});
	});

	// Builds a default sample and adds it through AddSample, so the gates below cover both
	DescribeFunction(TEXT("AddAnimationSample"), [this, SequenceA, SequenceB]()
	{
		It(TEXT("returns the new index, grows the list and rebuilds the runtime data"), [this, SequenceA]()
		{
			const int32 AddedIndex = Controller().AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0));
			AssertEqual_Int(TEXT("the new index"), AddedIndex, 2);
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 3);
			AssertTrue(TEXT("the added sample is valid"), BlendSpace().IsSampleValid(AddedIndex));
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("broadcasts SampleAdded once"), [this, SequenceA]()
		{
			Controller().AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0));
			AssertEqual_Int(TEXT("SampleAdded broadcasts"), Recorder->Count(EBlendSpaceNotifyType::SampleAdded), 1);
		});
		It(TEXT("keeps the animation on a transient blend space that no animation blueprint owns"), [this, SequenceA]()
		{
			UBlendSpace* TransientBlendSpace = NewObject<UBlendSpace>(GetTransientPackage(), NAME_None, RF_Transient);
			TransientBlendSpace->SetSkeleton(BlendSpace().GetSkeleton());

			const int32 AddedIndex = UBlendSpaceScriptingLibrary::GetController(TransientBlendSpace)->AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0), false);
			AssertEqual_Int(TEXT("the new index"), AddedIndex, 0);
			AssertTrue(TEXT("the sample keeps its animation"), TransientBlendSpace->GetBlendSample(0).Animation == static_cast<const UAnimSequence*>(SequenceA));
		});
		It(TEXT("rejects a coinciding value with BLENDSPACE-0004"), [this, SequenceB]()
		{
			ExpectRejection(TEXT("AddSample: BLENDSPACE-0004"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(0.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects a sequence on another skeleton with BLENDSPACE-0102"), [this]()
		{
			UAnimSequence* ForeignSequence = Fixture->Add<UAnimSequence>(TEXT("Seq_Foreign"), Fixture->Add<USkeleton>(TEXT("SK_Other")).SingleBone());
			ExpectRejection(TEXT("BLENDSPACE-0102"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(ForeignSequence, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});
		It(TEXT("rejects an additive type the other samples do not share with BLENDSPACE-0013"), [this]()
		{
			UAnimSequence* Additive = Fixture->Add<UAnimSequence>(TEXT("Seq_Additive"), Fixture->BlendSpace->GetSkeleton(), 30, AAT_LocalSpaceBase);
			ExpectRejection(TEXT("BLENDSPACE-0013"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(Additive, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});
		It(TEXT("rejects a non-additive animation on an aim offset with BLENDSPACE-0010"), [this, SequenceA]()
		{
			FFixture AimOffset(UAimOffsetBlendSpace::StaticClass());
			FixtureTypes::SetupEmptyBlendSpace(AimOffset, Shared::TestSkeleton());
			ExpectRejection(TEXT("BLENDSPACE-0010"));
			AssertEqual_Int(TEXT("the returned index"), UBlendSpaceScriptingLibrary::GetController(AimOffset.BlendSpace.Get())->AddAnimationSample(SequenceA, FVector(0.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});
		It(TEXT("rejects a null animation with BLENDSPACE-0008"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0008"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(nullptr, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});
		It(TEXT("rejects a NaN value with BLENDSPACE-0003"), [this, SequenceB]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0003"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});
		It(TEXT("rejects a value on an axis the class does not show with BLENDSPACE-0005"), [this, SequenceB]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0005"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(25.0, 0.0, 192.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});
		It(TEXT("rejects a value outside the axis range with BLENDSPACE-0003 instead of growing the axis"), [this, SequenceB]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0003"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(150.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Float(TEXT("the axis is untouched"), BlendSpace().GetAxisParameter(0).Max, 100.0f);
			AssertEqual_Int(TEXT("the grid is untouched"), BlendSpace().GetAxisParameter(0).GridNum, 4);
		});
		It(TEXT("rejects a position between grid points while the blend space interpolates on its grid with BLENDSPACE-0025"), [this, SequenceB]()
		{
			// The editor puts every placement on a grid point in this mode, so only a script can ask for the state
			Fixture->BlendSpace.UseGridInterpolation();
			ExpectRejection(TEXT("BLENDSPACE-0025"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(30.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("a grid point is accepted"), Controller().AddAnimationSample(SequenceB, FVector(50.0, 0.0, 0.0)), 2);
		});
		It(TEXT("rejects a position between grid points of an axis that snaps with BLENDSPACE-0021"), [this, SequenceB]()
		{
			// The editor snaps every placement on such an axis, and the engine's snap would move the sample on its next validation
			Fixture->BlendSpace.Axis(0).bSnapToGrid = true;
			ExpectRejection(TEXT("BLENDSPACE-0021"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(30.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("a grid point is accepted"), Controller().AddAnimationSample(SequenceB, FVector(50.0, 0.0, 0.0)), 2);
		});
		It(TEXT("rejects an axis stored without a grid with BLENDSPACE-0014"), [this, SequenceB]()
		{
			// A scripted property write stores it; the rebuild would assert in FBlendSpaceGrid::GenerateGridElements
			bExpectValidAsset = false;
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			ExpectRejection(TEXT("BLENDSPACE-0014"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});
		It(TEXT("rejects an axis stored above the grid cap with BLENDSPACE-0015"), [this, SequenceB]()
		{
			bExpectValidAsset = false;
			Fixture->BlendSpace.Axis(0).GridNum = FBlendParameter::MaxGridNum + 1;
			ExpectRejection(TEXT("BLENDSPACE-0015"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});
		It(TEXT("accepts a sample on a 1D blend space whose hidden second axis excludes zero: the bounds check reads the shown axis only"), [this]()
		{
			FFixture OneDimensional(UBlendSpace1D::StaticClass());
			const FixtureTypes::FTwoSampleBlendSpaceFixture Sequences = FixtureTypes::SetupTwoSampleBlendSpace(OneDimensional);
			OneDimensional.BlendSpace.Axis(1).Min = 5.0f;
			OneDimensional.BlendSpace.Axis(1).Max = 10.0f;
			AssertEqual_Int(TEXT("the returned index"), UBlendSpaceScriptingLibrary::GetController(OneDimensional.BlendSpace.Get())->AddAnimationSample(Sequences.SequenceA, FVector(25.0, 0.0, 0.0)), 2);
			AssertTrue(TEXT("the new sample is valid"), OneDimensional.BlendSpace->IsSampleValid(2));
		});
		It(TEXT("rejects a range its grid collapses at float precision with BLENDSPACE-0019"), [this, SequenceB]()
		{
			// Half a unit at a million, over 37 cells: a cell is below the float spacing there and never moves a bound
			bExpectValidAsset = false;
			Fixture->BlendSpace.Axis(1).Min = 1000000.0f;
			Fixture->BlendSpace.Axis(1).Max = 1000000.5f;
			Fixture->BlendSpace.Axis(1).GridNum = 37;
			ExpectRejection(TEXT("BLENDSPACE-0019"));
			AssertEqual_Int(TEXT("the returned index"), Controller().AddAnimationSample(SequenceB, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});

		It(TEXT("is undone and redone as one step"), [this, SequenceA]()
		{
			Controller().AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0));

			AssertTrue(TEXT("undo takes the sample away"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
			AssertEqual_Int(TEXT("UndoRedo broadcasts after the undo"), Recorder->Count(EBlendSpaceNotifyType::UndoRedo), 1);
			AssertTrue(TEXT("redo brings it back"), GEditor->RedoTransaction() && BlendSpace().GetNumSamples() == 3);
		});
	});

	DescribeFunction(TEXT("DuplicateSample"), [this, SequenceA]()
	{
		It(TEXT("adds a copy of the sample, settings included, at the new value"), [this, SequenceA]()
		{
			FBlendSample Faster = Sample(0);
			Faster.RateScale = 2.0f;
			Controller().UpdateSample(0, Faster);

			const int32 DuplicateIndex = Controller().DuplicateSample(0, FVector(25.0, 0.0, 0.0));
			AssertEqual_Int(TEXT("the new index"), DuplicateIndex, 2);
			const FBlendSample Duplicate = Sample(DuplicateIndex);
			AssertTrue(TEXT("the duplicate plays the source animation"), Duplicate.Animation.Get() == SequenceA);
			AssertEqual_Float(TEXT("the duplicate sits at the new value"), static_cast<float>(Duplicate.SampleValue.X), 25.0f);
			AssertEqual_Float(TEXT("the duplicate copies the source rate scale"), Duplicate.RateScale, 2.0f);
			AssertEqual_Int(TEXT("SampleAdded broadcasts for the duplicate"), Recorder->Count(EBlendSpaceNotifyType::SampleAdded), 1);
		});
		It(TEXT("resets a frame index the animation lacks on the copy, with a BLENDSPACE-0009 warning, and refuses a rate scale it would refuse itself, with BLENDSPACE-0011"), [this]()
		{
			// Settings a property write stored: the frame index is a user mistake the copy repairs and reports, the rate scale is refused by name.
			// The source keeps its bad index, so the validation pass after the copy logs the engine's own line for it.
			AddExpectedError(TEXT("single frame blending index is out of bounds"), 0);
			Fixture->BlendSpace.Samples()[0].bUseSingleFrameForBlending = true;
			Fixture->BlendSpace.Samples()[0].FrameIndexToSample = 99;
			ExpectRejection(TEXT("BLENDSPACE-0009"));
			const int32 CopyIndex = Controller().DuplicateSample(0, FVector(25.0, 0.0, 0.0));
			AssertTrue(TEXT("a frame the animation lacks is copied with the index reset"), CopyIndex != INDEX_NONE);
			AssertEqual_Int(TEXT("the copy's frame index"), CopyIndex != INDEX_NONE ? Sample(CopyIndex).FrameIndexToSample : -1, 0);

			Fixture->BlendSpace.Samples()[1].RateScale = std::numeric_limits<float>::quiet_NaN();
			ExpectRejection(TEXT("BLENDSPACE-0011"));
			AssertEqual_Int(TEXT("a NaN rate scale is not copied"), Controller().DuplicateSample(1, FVector(75.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("only the repaired copy was added"), BlendSpace().GetNumberOfBlendSamples(), 3);

			Fixture->BlendSpace.Samples()[0].bUseSingleFrameForBlending = false;
			Fixture->BlendSpace.Samples()[0].FrameIndexToSample = 0;
			Fixture->BlendSpace.Samples()[1].RateScale = 1.0f;
			Fixture->BlendSpace.Rebuild();
		});
		It(TEXT("rejects a missing sample"), [this]()
		{
			ExpectRejection(TEXT("does not exist"));
			AssertEqual_Int(TEXT("the returned index"), Controller().DuplicateSample(99, FVector(30.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects a coinciding value with BLENDSPACE-0004"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0004"));
			AssertEqual_Int(TEXT("the returned index"), Controller().DuplicateSample(0, FVector(100.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
		});
		It(TEXT("rejects a source sample without an animation with BLENDSPACE-0008 instead of crashing the engine primitive"), [this]()
		{
			// A scripted property write can clear the animation; UBlendSpace::ValidateAnimationSequence dereferences it
			bExpectValidAsset = false;
			Fixture->BlendSpace.Samples()[0].Animation = nullptr;
			ExpectRejection(TEXT("BLENDSPACE-0008"));
			AssertEqual_Int(TEXT("the returned index"), Controller().DuplicateSample(0, FVector(25.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			Controller().DuplicateSample(0, FVector(25.0, 0.0, 0.0));

			AssertTrue(TEXT("undo takes the copy away"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
			AssertTrue(TEXT("redo brings it back"), GEditor->RedoTransaction() && BlendSpace().GetNumSamples() == 3);
		});
	});

	DescribeFunction(TEXT("MoveSample"), [this]()
	{
		It(TEXT("moves the sample and rebuilds the runtime data"), [this]()
		{
			AssertTrue(TEXT("MoveSample succeeds"), Controller().MoveSample(1, FVector(75.0, 0.0, 0.0)));
			AssertEqual_Float(TEXT("the new position"), static_cast<float>(Sample(1).SampleValue.X), 75.0f);
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertEqual_Int(TEXT("SampleMoved broadcasts"), Recorder->Count(EBlendSpaceNotifyType::SampleMoved), 1);
		});
		It(TEXT("rejects moving onto a neighbour with BLENDSPACE-0004"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0004"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(0.0, 0.0, 0.0)));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects a value outside the axis range with BLENDSPACE-0003"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0003"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(150.0, 0.0, 0.0)));
			AssertEqual_Float(TEXT("the sample stays where it was"), static_cast<float>(Sample(1).SampleValue.X), 100.0f);
		});
		It(TEXT("rejects a NaN value with BLENDSPACE-0003"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0003"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0)));
		});
		It(TEXT("rejects a value on an axis the class does not show with BLENDSPACE-0005"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0005"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(75.0, 0.0, 192.0)));
		});
		It(TEXT("rejects a missing sample"), [this]()
		{
			ExpectRejection(TEXT("does not exist"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(99, FVector(10.0, 0.0, 0.0)));
		});
		It(TEXT("accepts a move onto the sample's own position"), [this]()
		{
			AssertTrue(TEXT("MoveSample succeeds"), Controller().MoveSample(1, FVector(100.0, 0.0, 0.0)));
		});
		It(TEXT("rejects a position between grid points while the blend space interpolates on its grid with BLENDSPACE-0025"), [this]()
		{
			Fixture->BlendSpace.UseGridInterpolation();
			ExpectRejection(TEXT("BLENDSPACE-0025"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(30.0, 0.0, 0.0)));
			AssertTrue(TEXT("a grid point is accepted"), Controller().MoveSample(1, FVector(50.0, 0.0, 0.0)));
		});
		It(TEXT("rejects a position off the grid of a snapping axis with BLENDSPACE-0021"), [this]()
		{
			Fixture->BlendSpace.Axis(0).bSnapToGrid = true;
			ExpectRejection(TEXT("BLENDSPACE-0021"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(30.0, 0.0, 0.0)));
			AssertTrue(TEXT("a grid point is accepted"), Controller().MoveSample(1, FVector(75.0, 0.0, 0.0)));
		});
		It(TEXT("rejects a sample holding a frame its animation lacks with BLENDSPACE-0009"), [this]()
		{
			Fixture->BlendSpace.Samples()[1].bUseSingleFrameForBlending = true;
			Fixture->BlendSpace.Samples()[1].FrameIndexToSample = 99;
			ExpectRejection(TEXT("BLENDSPACE-0009"));
			AssertFalse(TEXT("MoveSample fails"), Controller().MoveSample(1, FVector(75.0, 0.0, 0.0)));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);

			Fixture->BlendSpace.Samples()[1].bUseSingleFrameForBlending = false;
			Fixture->BlendSpace.Samples()[1].FrameIndexToSample = 0;
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			Controller().MoveSample(1, FVector(75.0, 0.0, 0.0));

			AssertTrue(TEXT("undo moves the sample back"), GEditor->UndoTransaction() && FMath::IsNearlyEqual(Sample(1).SampleValue.X, 100.0));
			AssertTrue(TEXT("redo moves it again"), GEditor->RedoTransaction() && FMath::IsNearlyEqual(Sample(1).SampleValue.X, 75.0));
		});
	});

	DescribeFunction(TEXT("RemoveSample"), [this, SequenceB]()
	{
		It(TEXT("removes the sample, shifts the rest down and rebuilds the runtime data"), [this, SequenceB]()
		{
			AssertTrue(TEXT("RemoveSample succeeds"), Controller().RemoveSample(0));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 1);
			AssertTrue(TEXT("the remaining sample moved down one index"), Sample(0).Animation.Get() == SequenceB);
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertEqual_Int(TEXT("SampleRemoved broadcasts"), Recorder->Count(EBlendSpaceNotifyType::SampleRemoved), 1);
		});
		It(TEXT("rejects a missing sample"), [this]()
		{
			ExpectRejection(TEXT("does not exist"));
			AssertFalse(TEXT("RemoveSample fails"), Controller().RemoveSample(99));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects an axis stored without a grid with BLENDSPACE-0014"), [this]()
		{
			bExpectValidAsset = false;
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			ExpectRejection(TEXT("BLENDSPACE-0014"));
			AssertFalse(TEXT("RemoveSample fails"), Controller().RemoveSample(0));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			Controller().RemoveSample(0);

			AssertTrue(TEXT("undo brings the sample back"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
			AssertTrue(TEXT("redo removes it again"), GEditor->RedoTransaction() && BlendSpace().GetNumSamples() == 1);
		});
	});

	DescribeFunction(TEXT("ReplaceSampleAnimation"), [this, SequenceA, SequenceB]()
	{
		It(TEXT("refuses no animation for the blend space of a blend space graph node with BLENDSPACE-0008"), [this]()
		{
			UAnimBlueprint* AnimBlueprint = NewObject<UAnimBlueprint>(GetTransientPackage(), NAME_None, RF_Transient);
			UBlendSpace* GraphBlendSpace = NewObject<UBlendSpace>(AnimBlueprint, NAME_None, RF_Transient);
			UBlendSpaceController* GraphController = UBlendSpaceScriptingLibrary::GetController(GraphBlendSpace);
			AssertEqual_Int(TEXT("a sample without an animation is added"), GraphController->AddSample(FBlendSample()), 0);

			ExpectRejection(TEXT("a replacement needs an animation"));
			AssertFalse(TEXT("ReplaceSampleAnimation fails"), GraphController->ReplaceSampleAnimation(0, nullptr));
		});
		It(TEXT("replaces the animation of a sample"), [this, SequenceA]()
		{
			AssertTrue(TEXT("ReplaceSampleAnimation succeeds"), Controller().ReplaceSampleAnimation(1, SequenceA));
			AssertTrue(TEXT("the animation is replaced"), Sample(1).Animation.Get() == SequenceA);
			AssertEqual_Int(TEXT("SampleReplaced broadcasts"), Recorder->Count(EBlendSpaceNotifyType::SampleReplaced), 1);
		});
		It(TEXT("resets a single-frame index the new animation lacks, and says so with BLENDSPACE-0009"), [this]()
		{
			// Switching the animation before the frame index is a user mistake the controller repairs and reports, not a refusal
			UAnimSequence* ShortSequence = Fixture->Add<UAnimSequence>(TEXT("Seq_Short"), Fixture->BlendSpace->GetSkeleton(), 1);
			FBlendSample Held = Sample(1);
			Held.bUseSingleFrameForBlending = true;
			Held.FrameIndexToSample = 10;
			AssertTrue(TEXT("the sample holds frame 10"), Controller().UpdateSample(1, Held));
			ExpectRejection(TEXT("BLENDSPACE-0009"));
			AssertTrue(TEXT("ReplaceSampleAnimation succeeds"), Controller().ReplaceSampleAnimation(1, ShortSequence));
			AssertTrue(TEXT("the sample plays the replacement"), Sample(1).Animation.Get() == ShortSequence);
			AssertEqual_Int(TEXT("the frame index was reset"), Sample(1).FrameIndexToSample, 0);
			AssertTrue(TEXT("the sample is valid again"), BlendSpace().IsSampleValid(1));
		});
		It(TEXT("rejects an animation whose additive type the other samples do not share with BLENDSPACE-0013"), [this, SequenceB]()
		{
			UAnimSequence* Additive = Fixture->Add<UAnimSequence>(TEXT("Seq_Additive"), Fixture->BlendSpace->GetSkeleton(), 30, AAT_LocalSpaceBase);
			ExpectRejection(TEXT("BLENDSPACE-0013"));
			AssertFalse(TEXT("ReplaceSampleAnimation fails"), Controller().ReplaceSampleAnimation(1, Additive));
			AssertTrue(TEXT("the sample keeps its animation"), Sample(1).Animation.Get() == SequenceB);
		});
		It(TEXT("repairs a sample whose animation a property write made the wrong kind, comparing against the other samples only"), [this, SequenceB]()
		{
			// The wrong-kind sample is the only one, so a comparison that included it would refuse the repair
			UAnimSequence* Additive = Fixture->Add<UAnimSequence>(TEXT("Seq_Additive"), Fixture->BlendSpace->GetSkeleton(), 30, AAT_LocalSpaceBase);
			Fixture->BlendSpace.Samples().RemoveAt(0);
			Fixture->BlendSpace.Samples()[0].Animation = Additive;
			Fixture->BlendSpace.Rebuild();
			AssertTrue(TEXT("the right kind is accepted for the wrong-kind sample"), Controller().ReplaceSampleAnimation(0, SequenceB));
			AssertTrue(TEXT("the sample plays the replacement"), Sample(0).Animation.Get() == SequenceB);
		});
		It(TEXT("rejects a sequence on another skeleton with BLENDSPACE-0102"), [this]()
		{
			UAnimSequence* ForeignSequence = Fixture->Add<UAnimSequence>(TEXT("Seq_Foreign"), Fixture->Add<USkeleton>(TEXT("SK_Other")).SingleBone());
			ExpectRejection(TEXT("BLENDSPACE-0102"));
			AssertFalse(TEXT("ReplaceSampleAnimation fails"), Controller().ReplaceSampleAnimation(1, ForeignSequence));
		});
		It(TEXT("rejects a null animation with BLENDSPACE-0008"), [this]()
		{
			ExpectRejection(TEXT("BLENDSPACE-0008"));
			AssertFalse(TEXT("ReplaceSampleAnimation fails"), Controller().ReplaceSampleAnimation(1, nullptr));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects a missing sample"), [this, SequenceA]()
		{
			ExpectRejection(TEXT("does not exist"));
			AssertFalse(TEXT("ReplaceSampleAnimation fails"), Controller().ReplaceSampleAnimation(99, SequenceA));
		});

		It(TEXT("is undone and redone as one step"), [this, SequenceA, SequenceB]()
		{
			Controller().ReplaceSampleAnimation(1, SequenceA);

			AssertTrue(TEXT("undo restores the animation"), GEditor->UndoTransaction() && Sample(1).Animation.Get() == SequenceB.Get());
			AssertTrue(TEXT("redo replaces it again"), GEditor->RedoTransaction() && Sample(1).Animation.Get() == SequenceA.Get());
		});
	});

	DescribeFunction(TEXT("UpdateSample"), [this, SequenceA]()
	{
		It(TEXT("refuses an animation for the blend space of a blend space graph node, whose samples play their sample graphs"), [this]()
		{
			// Owned by an animation blueprint, like the blend space a blend space graph node owns
			UAnimBlueprint* AnimBlueprint = NewObject<UAnimBlueprint>(GetTransientPackage(), NAME_None, RF_Transient);
			UBlendSpace* GraphBlendSpace = NewObject<UBlendSpace>(AnimBlueprint, NAME_None, RF_Transient);
			UBlendSpaceController* GraphController = UBlendSpaceScriptingLibrary::GetController(GraphBlendSpace);
			FBlendSample GraphSample;
			AssertEqual_Int(TEXT("a sample without an animation is added"), GraphController->AddSample(GraphSample), 0);

			GraphSample.Animation = Sample(0).Animation;
			ExpectRejection(TEXT("takes no animation"));
			AssertFalse(TEXT("UpdateSample fails"), GraphController->UpdateSample(0, GraphSample));
			AssertTrue(TEXT("the sample still holds no animation"), GraphBlendSpace->GetBlendSample(0).Animation == nullptr);
		});
		It(TEXT("repairs the kind of the only sample, comparing against the other samples only"), [this]()
		{
			UAnimSequence* Additive = Fixture->Add<UAnimSequence>(TEXT("Seq_Additive"), Fixture->BlendSpace->GetSkeleton(), 30, AAT_LocalSpaceBase);
			UAnimSequence* Plain = Fixture->Add<UAnimSequence>(TEXT("Seq_Plain"), Fixture->BlendSpace->GetSkeleton());
			Fixture->BlendSpace.Samples().RemoveAt(0);
			Fixture->BlendSpace.Samples()[0].Animation = Additive;
			Fixture->BlendSpace.Rebuild();
			FBlendSample Repaired = Sample(0);
			Repaired.Animation = Plain;
			AssertTrue(TEXT("the right kind is accepted for the wrong-kind sample"), Controller().UpdateSample(0, Repaired));
			AssertTrue(TEXT("the sample plays the replacement"), Sample(0).Animation.Get() == Plain);
		});
		It(TEXT("sets a valid rate scale value"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.RateScale = 2.0f;
			AssertTrue(TEXT("UpdateSample succeeds"), Controller().UpdateSample(0, Updated));
			AssertEqual_Float(TEXT("the stored rate scale"), Sample(0).RateScale, 2.0f);
			AssertEqual_Int(TEXT("SampleUpdated broadcasts"), Recorder->Count(EBlendSpaceNotifyType::SampleUpdated), 1);
		});
		It(TEXT("stores a frame inside the animation and switches back to the whole animation"), [this]()
		{
			FBlendSample Held = Sample(0);
			Held.bUseSingleFrameForBlending = true;
			Held.FrameIndexToSample = 10;
			AssertTrue(TEXT("UpdateSample succeeds"), Controller().UpdateSample(0, Held));
			const FBlendSample Single = Sample(0);
			AssertTrue(TEXT("the sample holds a single frame"), Single.bUseSingleFrameForBlending);
			AssertEqual_Int(TEXT("the stored frame index"), Single.FrameIndexToSample, 10);

			FBlendSample WholeAnimation = Sample(0);
			WholeAnimation.bUseSingleFrameForBlending = false;
			WholeAnimation.FrameIndexToSample = 0;
			AssertTrue(TEXT("switching back succeeds"), Controller().UpdateSample(0, WholeAnimation));
			AssertFalse(TEXT("the sample plays the whole animation again"), Sample(0).bUseSingleFrameForBlending);
			AssertEqual_Int(TEXT("SampleUpdated broadcasts per accepted update"), Recorder->Count(EBlendSpaceNotifyType::SampleUpdated), 2);
		});
		It(TEXT("mirrors and unmirrors a sample"), [this]()
		{
			FBlendSample Mirrored = Sample(0);
			Mirrored.bMirror = true;
			AssertTrue(TEXT("mirroring succeeds"), Controller().UpdateSample(0, Mirrored));
			AssertTrue(TEXT("the sample is mirrored"), Sample(0).bMirror);

			FBlendSample Unmirrored = Sample(0);
			Unmirrored.bMirror = false;
			AssertTrue(TEXT("unmirroring succeeds"), Controller().UpdateSample(0, Unmirrored));
			AssertFalse(TEXT("the sample is not mirrored"), Sample(0).bMirror);
			AssertEqual_Int(TEXT("SampleUpdated broadcasts per accepted update"), Recorder->Count(EBlendSpaceNotifyType::SampleUpdated), 2);
		});
		It(TEXT("replaces the animation and the position in one write"), [this, SequenceA]()
		{
			FBlendSample Updated = Sample(1);
			Updated.Animation = Sample(0).Animation;
			Updated.SampleValue = FVector(75.0, 0.0, 0.0);
			AssertTrue(TEXT("UpdateSample succeeds"), Controller().UpdateSample(1, Updated));
			AssertTrue(TEXT("the sample plays the new animation"), Sample(1).Animation.Get() == SequenceA);
			AssertEqual_Float(TEXT("the sample sits at the new position"), static_cast<float>(Sample(1).SampleValue.X), 75.0f);
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("leaves the validity flag to the validation pass"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.bIsValid = false;
			AssertTrue(TEXT("UpdateSample succeeds"), Controller().UpdateSample(0, Updated));
			AssertTrue(TEXT("the pass after the write finds the sample valid"), Sample(0).bIsValid);
		});
		It(TEXT("rejects a rate scale which falls outside the clamp range with BLENDSPACE-0011"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.RateScale = 100.0f;
			ExpectRejection(TEXT("BLENDSPACE-0011"));
			AssertFalse(TEXT("UpdateSample fails"), Controller().UpdateSample(0, Updated));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects a NaN rate scale with BLENDSPACE-0011"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.RateScale = std::numeric_limits<float>::quiet_NaN();
			ExpectRejection(TEXT("BLENDSPACE-0011"));
			AssertFalse(TEXT("UpdateSample fails"), Controller().UpdateSample(0, Updated));
			AssertEqual_Float(TEXT("the stored rate scale is untouched"), Sample(0).RateScale, 1.0f);
		});
		It(TEXT("rejects a frame outside the animation with BLENDSPACE-0009"), [this]()
		{
			FBlendSample Held = Sample(0);
			Held.bUseSingleFrameForBlending = true;
			Held.FrameIndexToSample = 9999;
			ExpectRejection(TEXT("BLENDSPACE-0009"), 2);
			AssertFalse(TEXT("UpdateSample fails past the end"), Controller().UpdateSample(0, Held));

			Held.FrameIndexToSample = -1;
			AssertFalse(TEXT("UpdateSample fails before the start"), Controller().UpdateSample(0, Held));
			AssertFalse(TEXT("the sample still plays the whole animation"), Sample(0).bUseSingleFrameForBlending);
		});
		It(TEXT("rejects a position on another sample with BLENDSPACE-0004"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.SampleValue = FVector(100.0, 0.0, 0.0);
			ExpectRejection(TEXT("BLENDSPACE-0004"));
			AssertFalse(TEXT("UpdateSample fails"), Controller().UpdateSample(0, Updated));
			AssertEqual_Float(TEXT("the sample stays where it was"), static_cast<float>(Sample(0).SampleValue.X), 0.0f);
		});
		It(TEXT("rejects a sequence on another skeleton with BLENDSPACE-0102"), [this, SequenceA]()
		{
			FBlendSample Updated = Sample(0);
			Updated.Animation = Fixture->Add<UAnimSequence>(TEXT("Seq_Foreign"), Fixture->Add<USkeleton>(TEXT("SK_Other")).SingleBone());
			ExpectRejection(TEXT("BLENDSPACE-0102"));
			AssertFalse(TEXT("UpdateSample fails"), Controller().UpdateSample(0, Updated));
			AssertTrue(TEXT("the sample keeps its animation"), Sample(0).Animation.Get() == SequenceA);
		});
		It(TEXT("rejects a null animation with BLENDSPACE-0008"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.Animation = nullptr;
			ExpectRejection(TEXT("BLENDSPACE-0008"));
			AssertFalse(TEXT("UpdateSample fails"), Controller().UpdateSample(0, Updated));
		});
		It(TEXT("rejects a missing sample"), [this]()
		{
			ExpectRejection(TEXT("does not exist"));
			AssertFalse(TEXT("UpdateSample fails"), Controller().UpdateSample(99, Sample(0)));
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			FBlendSample Updated = Sample(0);
			Updated.RateScale = 2.0f;
			Controller().UpdateSample(0, Updated);

			AssertTrue(TEXT("undo restores the rate"), GEditor->UndoTransaction() && Sample(0).RateScale == 1.0f);
			AssertTrue(TEXT("redo sets it again"), GEditor->RedoTransaction() && Sample(0).RateScale == 2.0f);
		});
	});

	DescribeFunction(TEXT("SetAxisParameter"), [this, SequenceA]()
	{
		It(TEXT("replaces the axis and rebuilds the runtime data"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.Max = 200.0f;
			Axis.GridNum = 8;
			AssertTrue(TEXT("SetAxisParameter succeeds"), Controller().SetAxisParameter(0, Axis));
			AssertEqual_Float(TEXT("the stored range"), BlendSpace().GetAxisParameter(0).Max, 200.0f);
			AssertEqual_Int(TEXT("the stored grid divisions"), BlendSpace().GetAxisParameter(0).GridNum, 8);
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertEqual_Int(TEXT("AxisChanged broadcasts"), Recorder->Count(EBlendSpaceNotifyType::AxisChanged), 1);
		});
		It(TEXT("repairs one axis while another is still unusable, and the rebuild follows the last repair"), [this]()
		{
			// Two axes a property write left broken: each repair used to wait for the other
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			Fixture->BlendSpace.Axis(1).Max = Fixture->BlendSpace.Axis(1).Min;
			AssertFalse(TEXT("nothing can be rebuilt yet"), BlendSpace().CanRebuildRuntimeData());

			FBlendParameter First = BlendSpace().GetAxisParameter(0);
			First.GridNum = 4;
			AssertTrue(TEXT("the first repair is accepted"), Controller().SetAxisParameter(0, First));
			AssertFalse(TEXT("the other axis still blocks the rebuild"), BlendSpace().CanRebuildRuntimeData());
			AssertFalse(TEXT("the runtime data is stale until the last repair"), BlendSpace().IsRuntimeDataValidForSampleCount());

			FBlendParameter Second = BlendSpace().GetAxisParameter(1);
			Second.Max = Second.Min + 100.0f;
			AssertTrue(TEXT("the second repair is accepted"), Controller().SetAxisParameter(1, Second));
			AssertTrue(TEXT("the axes are usable again"), BlendSpace().CanRebuildRuntimeData());
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("rejects a collapsed range with BLENDSPACE-0018"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.Max = Axis.Min;
			ExpectRejection(TEXT("BLENDSPACE-0018"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
			AssertEqual_Int(TEXT("broadcasts by the rejection"), Recorder->Types.Num(), 0);
		});
		It(TEXT("rejects zero grid divisions with BLENDSPACE-0014"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.GridNum = 0;
			ExpectRejection(TEXT("BLENDSPACE-0014"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
		});
		It(TEXT("rejects more than MaxGridNum grid divisions with BLENDSPACE-0015"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.GridNum = FBlendParameter::MaxGridNum + 1;
			ExpectRejection(TEXT("BLENDSPACE-0015"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
		});
		It(TEXT("rejects a non-finite range with BLENDSPACE-0017"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.Max = std::numeric_limits<float>::infinity();
			ExpectRejection(TEXT("BLENDSPACE-0017"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
			AssertEqual_Float(TEXT("the stored range is untouched"), BlendSpace().GetAxisParameter(0).Max, 100.0f);
		});
		It(TEXT("rejects finite bounds whose width overflows with BLENDSPACE-0017"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.Min = -3.0e38f;
			Axis.Max = 3.0e38f;
			Axis.bSnapToGrid = true;
			ExpectRejection(TEXT("BLENDSPACE-0017"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
			AssertTrue(TEXT("the samples keep finite positions"), !Sample(0).SampleValue.ContainsNaN() && !Sample(1).SampleValue.ContainsNaN());
		});
		It(TEXT("rejects a range that would leave a sample outside with BLENDSPACE-0003"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.Max = 50.0f;
			ExpectRejection(TEXT("BLENDSPACE-0003"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
			AssertEqual_Float(TEXT("the stored range is untouched"), BlendSpace().GetAxisParameter(0).Max, 100.0f);
			AssertTrue(TEXT("the sample at 100 is still valid"), BlendSpace().IsSampleValid(1));
		});
		It(TEXT("snaps the samples onto the new grid points when the grid changes with snapping on"), [this, SequenceA]()
		{
			Controller().AddAnimationSample(SequenceA, FVector(75.0, 0.0, 0.0));
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.GridNum = 3;
			Axis.bSnapToGrid = true;
			AssertTrue(TEXT("SetAxisParameter succeeds"), Controller().SetAxisParameter(0, Axis));
			AssertTrue(TEXT("the sample at 75 moved to the nearest grid point, 66.7"), FMath::IsNearlyEqual(Sample(2).SampleValue.X, 200.0 / 3.0, 0.01));
		});
		It(TEXT("rejects a snapping grid on which a sample finds no free grid point with BLENDSPACE-0021"), [this, SequenceA]()
		{
			Controller().AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0));
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			const int32 OriginalGridNum = Axis.GridNum;
			Axis.GridNum = 1;
			Axis.bSnapToGrid = true;
			ExpectRejection(TEXT("BLENDSPACE-0021"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(0, Axis));
			AssertEqual_Int(TEXT("the stored grid divisions are untouched"), BlendSpace().GetAxisParameter(0).GridNum, OriginalGridNum);
			AssertTrue(TEXT("the sample at 50 stays"), FMath::IsNearlyEqual(Sample(2).SampleValue.X, 50.0));
		});
		It(TEXT("snaps the samples onto the moved grid points when the range changes with snapping on"), [this, SequenceA]()
		{
			FBlendParameter Snapping = BlendSpace().GetAxisParameter(0);
			Snapping.bSnapToGrid = true;
			AssertTrue(TEXT("snapping on"), Controller().SetAxisParameter(0, Snapping));
			Controller().AddAnimationSample(SequenceA, FVector(75.0, 0.0, 0.0));

			FBlendParameter Wider = BlendSpace().GetAxisParameter(0);
			Wider.Max = 140.0f;
			AssertTrue(TEXT("SetAxisParameter succeeds"), Controller().SetAxisParameter(0, Wider));
			AssertTrue(TEXT("the sample at 75 moved to the nearest grid point of the new range, 70"), FMath::IsNearlyEqual(Sample(2).SampleValue.X, 70.0, 0.01));
		});
		It(TEXT("accepts a 1D blend space's hidden second axis range that excludes zero: no bounds check reads that axis"), [this]()
		{
			FFixture OneDimensional(UBlendSpace1D::StaticClass());
			FixtureTypes::SetupTwoSampleBlendSpace(OneDimensional);
			UBlendSpaceController* OneDimensionalController = UBlendSpaceScriptingLibrary::GetController(OneDimensional.BlendSpace.Get());
			FBlendParameter Hidden = OneDimensional.BlendSpace->GetBlendParameter(1);
			Hidden.Min = 5.0f;
			Hidden.Max = 10.0f;
			AssertTrue(TEXT("SetAxisParameter succeeds"), OneDimensionalController->SetAxisParameter(1, Hidden));
			AssertTrue(TEXT("the samples stay valid"), OneDimensional.BlendSpace->IsSampleValid(0) && OneDimensional.BlendSpace->IsSampleValid(1));
		});
		It(TEXT("accepts a third-axis range that excludes zero: no bounds check reads that axis"), [this]()
		{
			FBlendParameter Third = BlendSpace().GetAxisParameter(2);
			Third.Min = 5.0f;
			Third.Max = 10.0f;
			AssertTrue(TEXT("SetAxisParameter succeeds"), Controller().SetAxisParameter(2, Third));
			AssertTrue(TEXT("the samples stay valid"), BlendSpace().IsSampleValid(0) && BlendSpace().IsSampleValid(1));
		});
		It(TEXT("rejects a missing axis"), [this]()
		{
			ExpectRejection(TEXT("does not exist"));
			AssertFalse(TEXT("SetAxisParameter fails"), Controller().SetAxisParameter(5, BlendSpace().GetAxisParameter(0)));
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			const float OriginalMax = Axis.Max;
			Axis.Max = 200.0f;
			Controller().SetAxisParameter(0, Axis);

			AssertTrue(TEXT("undo restores the axis"), GEditor->UndoTransaction() && BlendSpace().GetAxisParameter(0).Max == OriginalMax);
			AssertTrue(TEXT("redo sets it again"), GEditor->RedoTransaction() && BlendSpace().GetAxisParameter(0).Max == 200.0f);
		});
	});

	DescribeFunction(TEXT("ClearSamples"), [this]()
	{
		It(TEXT("empties the list and leaves no runtime indices"), [this]()
		{
			Controller().ClearSamples();
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 0);
			AssertTrue(TEXT("no stale runtime indices"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertEqual_Int(TEXT("runtime sample indices"), BlendSpace().GetRuntimeDataSampleIndices().Num(), 0);
			AssertEqual_Int(TEXT("SampleRemoved broadcasts for the whole list"), Recorder->Count(EBlendSpaceNotifyType::SampleRemoved), 1);
		});
		It(TEXT("reports an already empty list as cleared and broadcasts nothing"), [this]()
		{
			Controller().ClearSamples();
			Recorder->Types.Reset();
			AssertTrue(TEXT("ClearSamples succeeds on the empty list"), Controller().ClearSamples());
			AssertEqual_Int(TEXT("broadcasts for the empty list"), Recorder->Types.Num(), 0);
		});
		It(TEXT("clears the samples of an asset whose axis a property write left without a grid"), [this]()
		{
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			AssertTrue(TEXT("ClearSamples succeeds"), Controller().ClearSamples());
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 0);
		});

		It(TEXT("is undone and redone as one step"), [this]()
		{
			Controller().ClearSamples();

			AssertTrue(TEXT("undo brings the samples back"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
			AssertTrue(TEXT("redo clears them again"), GEditor->RedoTransaction() && BlendSpace().GetNumSamples() == 0);
		});
	});

	DescribeFunction(TEXT("OpenBracket"), [this, SequenceB]()
	{
		It(TEXT("frames several operations as one bracket pair"), [this, SequenceB]()
		{
			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Two samples")));
			Controller().AddAnimationSample(SequenceB, FVector(10.0, 0.0, 0.0));
			Controller().AddAnimationSample(SequenceB, FVector(20.0, 0.0, 0.0));
			Controller().CloseBracket();
			AssertEqual_Int(TEXT("BracketOpened broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketOpened), 1);
			AssertEqual_Int(TEXT("BracketClosed broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 1);
			AssertEqual_Int(TEXT("SampleAdded broadcasts inside the bracket"), Recorder->Count(EBlendSpaceNotifyType::SampleAdded), 2);
			AssertTrue(TEXT("the samples came before BracketClosed"), Recorder->Types.FindLast(EBlendSpaceNotifyType::SampleAdded) < Recorder->Types.Find(EBlendSpaceNotifyType::BracketClosed));
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 4);
			AssertTrue(TEXT("the runtime data is rebuilt when the bracket closes"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("frames a C++ scope through FScopedBracket"), [this, SequenceB]()
		{
			{
				const UBlendSpaceController::FScopedBracket Bracket(Controller(), FText::AsCultureInvariant(TEXT("Two samples")));
				Controller().AddAnimationSample(SequenceB, FVector(10.0, 0.0, 0.0));
				Controller().AddAnimationSample(SequenceB, FVector(20.0, 0.0, 0.0));
				AssertEqual_Int(TEXT("no BracketClosed broadcast inside the scope"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 0);
			}
			AssertEqual_Int(TEXT("BracketOpened broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketOpened), 1);
			AssertEqual_Int(TEXT("BracketClosed broadcasts when the scope ends"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 1);
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 4);
		});
		It(TEXT("nests, broadcasting one pair for the outermost bracket"), [this, SequenceB]()
		{
			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Outer")));
			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Inner")));
			Controller().AddAnimationSample(SequenceB, FVector(30.0, 0.0, 0.0));
			Controller().CloseBracket();
			AssertEqual_Int(TEXT("no BracketClosed broadcast while the outer bracket is still open"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 0);
			Controller().CloseBracket();
			AssertEqual_Int(TEXT("BracketOpened broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketOpened), 1);
			AssertEqual_Int(TEXT("BracketClosed broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 1);
			AssertTrue(TEXT("the runtime data is rebuilt when the outermost bracket closes"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("keeps its pair and its undo step around a refused operation inside it"), [this, SequenceB]()
		{
			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Two samples")));
			Controller().AddAnimationSample(SequenceB, FVector(10.0, 0.0, 0.0));
			ExpectRejection(TEXT("BLENDSPACE-0004"));
			AssertEqual_Int(TEXT("the coinciding add is refused"), Controller().AddAnimationSample(SequenceB, FVector(10.0, 0.0, 0.0)), static_cast<int32>(INDEX_NONE));
			Controller().AddAnimationSample(SequenceB, FVector(20.0, 0.0, 0.0));
			Controller().CloseBracket();
			AssertEqual_Int(TEXT("BracketClosed broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 1);
			AssertEqual_Int(TEXT("SampleAdded broadcasts for the accepted adds"), Recorder->Count(EBlendSpaceNotifyType::SampleAdded), 2);
			AssertTrue(TEXT("one undo takes both accepted samples away"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
		});

		It(TEXT("is undone and redone as one step with everything inside it"), [this, SequenceB]()
		{
			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Two samples")));
			Controller().AddAnimationSample(SequenceB, FVector(10.0, 0.0, 0.0));
			Controller().AddAnimationSample(SequenceB, FVector(20.0, 0.0, 0.0));
			Controller().CloseBracket();

			AssertTrue(TEXT("one undo takes both samples away"), GEditor->UndoTransaction() && BlendSpace().GetNumSamples() == 2);
			AssertTrue(TEXT("one redo brings both back"), GEditor->RedoTransaction() && BlendSpace().GetNumSamples() == 4);
		});
	});

	DescribeFunction(TEXT("CloseBracket"), [this]()
	{
		It(TEXT("warns and changes nothing without an open bracket"), [this]()
		{
			ExpectRejection(TEXT("CloseBracket without an open bracket"));
			Controller().CloseBracket();
			AssertEqual_Int(TEXT("BracketClosed broadcasts"), Recorder->Count(EBlendSpaceNotifyType::BracketClosed), 0);
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumSamples(), 2);
		});
	});

	Describe(TEXT("CanAddAnimation"), [this, SequenceA]()
	{
		It(TEXT("accepts a sequence AddSample takes, and names the reason for each it refuses, logging nothing"), [this, SequenceA]()
		{
			FText Reason;
			AssertTrue(TEXT("a sequence on the skeleton of the kind the samples share"), UBlendSpaceController::CanAddAnimation(BlendSpace(), SequenceA, Reason));

			Reason = FText::GetEmpty();
			AssertFalse(TEXT("null"), UBlendSpaceController::CanAddAnimation(BlendSpace(), nullptr, Reason));
			AssertFalse(TEXT("null has a reason"), Reason.IsEmpty());

			Reason = FText::GetEmpty();
			UAnimSequence* ForeignSequence = Fixture->Add<UAnimSequence>(TEXT("Seq_Foreign"), Fixture->Add<USkeleton>(TEXT("SK_Other")).SingleBone());
			AssertFalse(TEXT("another skeleton"), UBlendSpaceController::CanAddAnimation(BlendSpace(), ForeignSequence, Reason));
			AssertFalse(TEXT("another skeleton has a reason"), Reason.IsEmpty());

			Reason = FText::GetEmpty();
			UAnimSequence* Additive = Fixture->Add<UAnimSequence>(TEXT("Seq_Additive"), Fixture->BlendSpace->GetSkeleton(), 30, AAT_LocalSpaceBase);
			AssertFalse(TEXT("an additive type the samples do not share"), UBlendSpaceController::CanAddAnimation(BlendSpace(), Additive, Reason));
			AssertFalse(TEXT("the additive mismatch has a reason"), Reason.IsEmpty());
		});
	});

	DescribeCoverage({ UBlendSpaceController::StaticClass() });
}
