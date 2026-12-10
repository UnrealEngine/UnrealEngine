// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceSpec.h"

#include "Animation/AimOffsetBlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "BlendSpaceController.h"
#include "BlendSpaceScriptingLibrary.h"
#include "BlendSpaceTestFixtures.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#include <limits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendSpaceSpec)

using namespace UE::AnimationValidation::Tests;
using namespace UE::AnimationValidation::Tests::BlendSpace;

UAnimationValidationSpec_BlendSpace::UAnimationValidationSpec_BlendSpace()
{
	LogCategory = FName("LogBlendSpaceController");
}

FText UAnimationValidationSpec_BlendSpace::GetDisplayName_Implementation() const
{
	return FText::AsCultureInvariant(TEXT("BlendSpace.Asset"));
}

FString UAnimationValidationSpec_BlendSpace::GetTags_Implementation() const
{
	return TEXT("[AnimationValidation][BlendSpace][Asset]");
}

void UAnimationValidationSpec_BlendSpace::Define()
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
	});

	AfterEach([this]()
	{
		TeardownFixture();
	});

	// The scripting library's accessor, hoisted onto the blend space for Python: the controller lives in the editor module and the asset keeps it in an opaque slot
	DescribeFunction(TEXT("GetController"), [this]()
	{
		It(TEXT("returns the same controller every time, pointing back at the blend space"), [this]()
		{
			AssertTrue(TEXT("the same controller"), UBlendSpaceScriptingLibrary::GetController(&BlendSpace()) == &Controller());
			AssertTrue(TEXT("the controller's blend space"), Controller().GetBlendSpace() == &BlendSpace());
			AssertTrue(TEXT("no controller for no blend space"), UBlendSpaceScriptingLibrary::GetController(nullptr) == nullptr);
		});
	});

	// Readers

	DescribeFunction(TEXT("GetNumSamples"), [this]()
	{
		It(TEXT("counts the samples"), [this]()
		{
			AssertEqual_Int(TEXT("the two samples"), BlendSpace().GetNumSamples(), 2);
		});
	});

	DescribeFunction(TEXT("GetSample"), [this, SequenceB]()
	{
		It(TEXT("copies an existing sample and refuses a missing index"), [this, SequenceB]()
		{
			FBlendSample Copy;
			AssertTrue(TEXT("an existing sample"), BlendSpace().GetSample(1, Copy));
			AssertTrue(TEXT("the copy carries the animation"), Copy.Animation.Get() == SequenceB);
			AssertEqual_Float(TEXT("the copy carries the value"), static_cast<float>(Copy.SampleValue.X), 100.0f);
			AssertFalse(TEXT("a missing index"), BlendSpace().GetSample(5, Copy));
		});
	});

	DescribeFunction(TEXT("GetAxisParameter"), [this]()
	{
		It(TEXT("returns the axis, or a default parameter for a missing axis"), [this]()
		{
			const FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			AssertEqual_Float(TEXT("the default minimum"), Axis.Min, 0.0f);
			AssertEqual_Float(TEXT("the default maximum"), Axis.Max, 100.0f);
			AssertEqual_Int(TEXT("the default grid"), Axis.GridNum, 4);

			// Write non-default GridNum to ensure GetAxisParameter(5) correctly returns a defaulted FBlendParameter and not one of the three real axis
			for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
			{
				Fixture->BlendSpace.Axis(AxisIndex).GridNum = 7;
			}
			AssertEqual_Int(TEXT("a missing axis reads as a default parameter"), BlendSpace().GetAxisParameter(5).GridNum, FBlendParameter().GridNum);
		});
	});

	DescribeFunction(TEXT("GetDimensionIndices"), [this]()
	{
		It(TEXT("reports one dimension, X, for samples that only vary in X"), [this]()
		{
			const TArray<int32> Dimensions = BlendSpace().GetDimensionIndices();
			AssertEqual_Int(TEXT("the dimension count"), Dimensions.Num(), 1);
			AssertTrue(TEXT("the dimension is X"), Dimensions.Num() == 1 && Dimensions[0] == 0);
		});
	});

	DescribeFunction(TEXT("GetSampleWeightsAtPosition"), [this]()
	{
		It(TEXT("weighs the two samples, summing to one, three quarters on the near one"), [this]()
		{
			const TArray<FWeightedBlendSample> Weights = BlendSpace().GetSampleWeightsAtPosition(FVector(25.0, 0.0, 0.0));
			float WeightSum = 0.0f;
			float WeightOfFirst = 0.0f;
			for (const FWeightedBlendSample& Weight : Weights)
			{
				WeightSum += Weight.SampleWeight;
				if (Weight.SampleIndex == 0)
				{
					WeightOfFirst = Weight.SampleWeight;
				}
			}

			AssertEqual_Int(TEXT("the weighed samples"), Weights.Num(), 2);
			AssertEqual_Float(TEXT("the weight sum"), WeightSum, 1.0f, 0.001f);
			AssertEqual_Float(TEXT("the near sample's weight"), WeightOfFirst, 0.75f, 0.001f);
		});
	});

	DescribeFunction(TEXT("GetRuntimeDataSampleIndices"), [this]()
	{
		It(TEXT("addresses both samples through one segment"), [this]()
		{
			const TArray<int32> Indices = BlendSpace().GetRuntimeDataSampleIndices();
			AssertEqual_Int(TEXT("the index count"), Indices.Num(), 2);
			AssertTrue(TEXT("both samples are addressed"), Indices.Contains(0) && Indices.Contains(1));
		});
	});

	DescribeFunction(TEXT("GetNumGridSamples"), [this]()
	{
		It(TEXT("is empty with triangulated lookup and one element per grid point with grid lookup"), [this]()
		{
			AssertEqual_Int(TEXT("grid samples with triangulated lookup"), BlendSpace().GetNumGridSamples(), 0);
			Fixture->BlendSpace.UseGridInterpolation();
			Fixture->BlendSpace.Rebuild();
			AssertEqual_Int(TEXT("grid samples with grid lookup"), BlendSpace().GetNumGridSamples(), BlendSpace().GetAxisParameter(0).GridNum + 1);
		});
	});

	DescribeFunction(TEXT("ContainsRotationOffsetMeshSpaceSamples"), [this]()
	{
		It(TEXT("is false for plain samples and true for an aim offset's"), [this]()
		{
			AssertFalse(TEXT("plain samples"), BlendSpace().ContainsRotationOffsetMeshSpaceSamples());
			FFixture AimOffset(UAimOffsetBlendSpace::StaticClass());
			FixtureTypes::SetupTwoSampleBlendSpace(AimOffset);
			AssertTrue(TEXT("an aim offset's samples"), AimOffset.BlendSpace->ContainsRotationOffsetMeshSpaceSamples());
		});
	});

	DescribeFunction(TEXT("GetCachedAnimLength"), [this]()
	{
		It(TEXT("is the longest sample, not the first: sixty frames at thirty per second"), [this]()
		{
			UAnimSequence* Longer = Fixture->Add<UAnimSequence>(TEXT("Seq_Longer"), Fixture->BlendSpace->GetSkeleton(), 60);
			Fixture->BlendSpace.Samples()[1].Animation = Longer;
			Fixture->BlendSpace.Rebuild();
			AssertEqual_Float(TEXT("the cached length"), BlendSpace().GetCachedAnimLength(), 2.0f, 0.001f);
		});
	});

	DescribeFunction(TEXT("GetSampleIndexWithMarkers"), [this, SequenceA, SequenceB]()
	{
		It(TEXT("is none without markers and the first sample once matching markers exist"), [this, SequenceA, SequenceB]()
		{
			AssertEqual_Int(TEXT("without markers"), BlendSpace().GetSampleIndexWithMarkers(), static_cast<int32>(INDEX_NONE));
			// Copies the It may write: the samples play them, the shared originals stay as they are
			FAnimSequenceHandle OwnA = SequenceA.Clone();
			FAnimSequenceHandle OwnB = SequenceB.Clone();
			Fixture->BlendSpace.Samples()[0].Animation = OwnA.SyncMarkers({ FName("L"), FName("R") });
			Fixture->BlendSpace.Samples()[1].Animation = OwnB.SyncMarkers({ FName("L"), FName("R") });
			Fixture->BlendSpace.Rebuild();
			AssertEqual_Int(TEXT("with matching markers"), BlendSpace().GetSampleIndexWithMarkers(), 0);
		});
	});

	DescribeFunction(TEXT("IsRuntimeDataValidForSampleCount"), [this]()
	{
		It(TEXT("is true when built, false after a direct removal, true after a rebuild"), [this]()
		{
			AssertTrue(TEXT("freshly built"), BlendSpace().IsRuntimeDataValidForSampleCount());
			Fixture->BlendSpace.Samples().RemoveAt(1);
			AssertFalse(TEXT("after a direct removal"), BlendSpace().IsRuntimeDataValidForSampleCount());
			Fixture->BlendSpace.Rebuild();
			AssertTrue(TEXT("after a rebuild"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("is false when the interpolation mode changed behind the controller's back, true after a rebuild"), [this]()
		{
			Fixture->BlendSpace.UseGridInterpolation();
			AssertFalse(TEXT("grid mode without grid elements"), BlendSpace().IsRuntimeDataValidForSampleCount());
			Fixture->BlendSpace.Rebuild();
			AssertTrue(TEXT("after a rebuild"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertTrue(TEXT("grid elements exist in grid mode"), BlendSpace().GetNumGridSamples() > 0);
		});
		It(TEXT("is repaired by a notification that names no property, as a batch write sends"), [this]()
		{
			Fixture->BlendSpace.UseGridInterpolation();
			AssertFalse(TEXT("grid mode without grid elements"), BlendSpace().IsRuntimeDataValidForSampleCount());
			BlendSpace().PostEditChange();
			AssertTrue(TEXT("after the property-less notification"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("follows the axes when they are written as a whole, as a scripted write does"), [this]()
		{
			Fixture->BlendSpace.UseGridInterpolation();
			Fixture->BlendSpace.Rebuild();
			const int32 GridBefore = BlendSpace().GetNumGridSamples();
			Fixture->BlendSpace.Axis(0).GridNum = 9;
			FPropertyChangedEvent AxesWritten(UBlendSpace::StaticClass()->FindPropertyByName(FName("BlendParameters")));
			BlendSpace().PostEditChangeProperty(AxesWritten);
			AssertTrue(TEXT("the grid follows the written axes"), BlendSpace().GetNumGridSamples() > GridBefore);
			AssertTrue(TEXT("the data is valid"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("is false while the kept data indexes a sample that went invalid, and the grid of a lone valid sample indexes that sample"), [this]()
		{
			Fixture->BlendSpace.UseGridInterpolation();
			Fixture->BlendSpace.Rebuild();
			Fixture->BlendSpace.Samples()[0].Animation = nullptr;
			Fixture->BlendSpace.Samples()[0].bIsValid = false;
			AssertFalse(TEXT("grid elements still index the sample that lost its animation"), BlendSpace().IsRuntimeDataValidForSampleCount());

			// Expected: the engine's own diagnostic for the sample without an animation during the rebuild
			AddExpectedError(TEXT("has a sample with no/invalid animation"), 0);
			Fixture->BlendSpace.Rebuild();
			const TArray<int32> Indices = BlendSpace().GetRuntimeDataSampleIndices();
			AssertTrue(TEXT("rebuilt data indexes only the valid sample"), !Indices.Contains(0) && Indices.Contains(1));
			AssertTrue(TEXT("the data is valid again"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("is not rebuilt on an axis a property write left without a grid; the rebuild waits for the axis"), [this]()
		{
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			AssertFalse(TEXT("the axis blocks the rebuild"), BlendSpace().CanRebuildRuntimeData());
			BlendSpace().PostEditChange();
			Fixture->BlendSpace.Axis(0).GridNum = 4;
			AssertTrue(TEXT("the axis allows the rebuild again"), BlendSpace().CanRebuildRuntimeData());
			BlendSpace().PostEditChange();
			AssertTrue(TEXT("rebuilt once the axis is usable"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
	});

	DescribeFunction(TEXT("IsModifiedBracketOpen"), [this]()
	{
		It(TEXT("is false outside a bracket"), [this]()
		{
			AssertFalse(TEXT("no bracket"), BlendSpace().IsModifiedBracketOpen());
		});
		It(TEXT("is true from the outermost OpenBracket until its CloseBracket"), [this]()
		{
			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Outer")), false);
			AssertTrue(TEXT("the outer bracket is open"), BlendSpace().IsModifiedBracketOpen());

			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Inner")), false);
			Controller().CloseBracket();
			AssertTrue(TEXT("still open after the inner bracket closes"), BlendSpace().IsModifiedBracketOpen());

			Controller().CloseBracket();
			AssertFalse(TEXT("closed with the outer bracket"), BlendSpace().IsModifiedBracketOpen());
		});
		It(TEXT("reads open in a listener for BracketOpened and closed for BracketClosed"), [this]()
		{
			TOptional<bool> bOpenAtOpened;
			TOptional<bool> bOpenAtClosed;
			const FDelegateHandle Handle = BlendSpace().GetModifiedEvent().AddLambda([&bOpenAtOpened, &bOpenAtClosed](UBlendSpace* InBlendSpace, const EBlendSpaceNotifyType NotifyType, const FBlendSpaceNotifyPayload&)
			{
				if (NotifyType == EBlendSpaceNotifyType::BracketOpened)
				{
					bOpenAtOpened = InBlendSpace->IsModifiedBracketOpen();
				}
				else if (NotifyType == EBlendSpaceNotifyType::BracketClosed)
				{
					bOpenAtClosed = InBlendSpace->IsModifiedBracketOpen();
				}
			});

			Controller().OpenBracket(FText::AsCultureInvariant(TEXT("Bracket")), false);
			Controller().CloseBracket();
			BlendSpace().GetModifiedEvent().Remove(Handle);

			AssertTrue(TEXT("open when BracketOpened arrives"), bOpenAtOpened.Get(false));
			AssertFalse(TEXT("closed when BracketClosed arrives"), bOpenAtClosed.Get(true));
		});
	});

	DescribeFunction(TEXT("CanRebuildRuntimeData"), [this]()
	{
		It(TEXT("is true for usable axes"), [this]()
		{
			AssertTrue(TEXT("the fixture axes"), BlendSpace().CanRebuildRuntimeData());
		});
		It(TEXT("is false for a grid count outside 1 to MaxGridNum"), [this]()
		{
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			AssertFalse(TEXT("no grid"), BlendSpace().CanRebuildRuntimeData());
			Fixture->BlendSpace.Axis(0).GridNum = FBlendParameter::MaxGridNum + 1;
			AssertFalse(TEXT("above MaxGridNum"), BlendSpace().CanRebuildRuntimeData());
			Fixture->BlendSpace.Axis(0).GridNum = 4;
			AssertTrue(TEXT("repaired"), BlendSpace().CanRebuildRuntimeData());
		});
		It(TEXT("is false for a non-finite bound or a collapsed range"), [this]()
		{
			Fixture->BlendSpace.Axis(1).Max = std::numeric_limits<float>::max();
			Fixture->BlendSpace.Axis(1).Min = -std::numeric_limits<float>::max();
			AssertFalse(TEXT("a width that is not finite"), BlendSpace().CanRebuildRuntimeData());
			Fixture->BlendSpace.Axis(1).Min = Fixture->BlendSpace.Axis(1).Max = 50.0f;
			AssertFalse(TEXT("a collapsed range"), BlendSpace().CanRebuildRuntimeData());
			Fixture->BlendSpace.Axis(1).Min = 0.0f;
			Fixture->BlendSpace.Axis(1).Max = 100.0f;
			AssertTrue(TEXT("repaired"), BlendSpace().CanRebuildRuntimeData());
		});
	});

	Describe(TEXT("GetSnappedSampleValues"), [this]()
	{
		It(TEXT("leaves the samples as they are on a snapping axis without a grid"), [this]()
		{
			Fixture->BlendSpace.Axis(0).bSnapToGrid = true;
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			const TArray<FVector> SnappedValues = Fixture->BlendSpace.SnappedSampleValues();
			AssertEqual_Int(TEXT("one value per sample"), SnappedValues.Num(), BlendSpace().GetNumberOfBlendSamples());
			for (int32 SampleIndex = 0; SampleIndex < SnappedValues.Num(); ++SampleIndex)
			{
				AssertTrue(TEXT("the sample keeps its position"), SnappedValues[SampleIndex] == Sample(SampleIndex).SampleValue);
			}
		});
	});

	DescribeFunction(TEXT("IsValidBlendSampleIndex"), [this]()
	{
		It(TEXT("accepts the existing indices and refuses the rest"), [this]()
		{
			AssertTrue(TEXT("index 0"), BlendSpace().IsValidBlendSampleIndex(0));
			AssertTrue(TEXT("index 1"), BlendSpace().IsValidBlendSampleIndex(1));
			AssertFalse(TEXT("index 2"), BlendSpace().IsValidBlendSampleIndex(2));
			AssertFalse(TEXT("a negative index"), BlendSpace().IsValidBlendSampleIndex(-1));
		});
	});

	DescribeFunction(TEXT("GetClampedAndWrappedBlendInput"), [this]()
	{
		It(TEXT("clamps on a clamping axis and wraps on a wrapping axis"), [this]()
		{
			AssertEqual_Float(TEXT("clamped past the end"), static_cast<float>(BlendSpace().GetClampedAndWrappedBlendInput(FVector(150.0, 0.0, 0.0)).X), 100.0f);
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.bWrapInput = true;
			Controller().SetAxisParameter(0, Axis);
			AssertEqual_Float(TEXT("wrapped past the end"), static_cast<float>(BlendSpace().GetClampedAndWrappedBlendInput(FVector(150.0, 0.0, 0.0)).X), 50.0f);
			AssertEqual_Float(TEXT("wrapped before the start"), static_cast<float>(BlendSpace().GetClampedAndWrappedBlendInput(FVector(-25.0, 0.0, 0.0)).X), 75.0f);
		});
	});

	// Questions a script asks before it acts

	DescribeFunction(TEXT("IsAnimationCompatible"), [this, SequenceA]()
	{
		It(TEXT("accepts a sequence on the skeleton and answers no, without a log line, to another skeleton, null and a kind the class does not take"), [this, SequenceA]()
		{
			UAnimSequence* ForeignSequence = Fixture->Add<UAnimSequence>(TEXT("Seq_Foreign"), Fixture->Add<USkeleton>(TEXT("SK_Other")).SingleBone());
			AssertTrue(TEXT("a sequence on the skeleton"), BlendSpace().IsAnimationCompatible(SequenceA));
			AssertFalse(TEXT("another skeleton"), BlendSpace().IsAnimationCompatible(ForeignSequence));
			AssertFalse(TEXT("null"), BlendSpace().IsAnimationCompatible(nullptr));

			// A plain blend space takes every kind; an aim offset takes mesh-space rotation additives only
			FFixture AimOffset(UAimOffsetBlendSpace::StaticClass());
			FixtureTypes::SetupTwoSampleBlendSpace(AimOffset);
			UAnimSequence* PlainSequence = AimOffset.Add<UAnimSequence>(TEXT("Seq_Plain"), AimOffset.BlendSpace->GetSkeleton(), 30, AAT_None);
			AssertFalse(TEXT("a kind the class does not take"), AimOffset.BlendSpace->IsAnimationCompatible(PlainSequence));
		});
	});

	DescribeFunction(TEXT("IsSampleValid"), [this]()
	{
		It(TEXT("reads what the last validation pass recorded"), [this]()
		{
			// The engine reports the sample pushed out of bounds as an error of its own
			AddExpectedError(TEXT("is invalid due to being out of bounds"), 0);
			AssertTrue(TEXT("a fixture sample"), BlendSpace().IsSampleValid(0));
			AssertFalse(TEXT("a missing index"), BlendSpace().IsSampleValid(99));
			Fixture->BlendSpace.Samples()[1].SampleValue = FVector(500.0, 0.0, 0.0);
			Fixture->BlendSpace.Rebuild();
			AssertFalse(TEXT("a sample the last pass found outside the axis range"), BlendSpace().IsSampleValid(1));
			Fixture->BlendSpace.Samples()[1].SampleValue = FVector(100.0, 0.0, 0.0);
			Fixture->BlendSpace.Rebuild();
			AssertTrue(TEXT("the sample once a pass finds it back inside the range"), BlendSpace().IsSampleValid(1));
		});
	});

	// The scripting library's one-shot set-up, hoisted onto the blend space for Python
	DescribeFunction(TEXT("Setup"), [this]()
	{
		It(TEXT("replaces the axes and the samples in one step through the controller"), [this]()
		{
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.DisplayName = TEXT("Speed");
			Axis.Max = 400.0f;

			TArray<FBlendSample> Samples;
			Samples.AddDefaulted(3);
			Samples[0].Animation = Sample(0).Animation;
			Samples[0].SampleValue = FVector(0.0, 0.0, 0.0);
			Samples[1].Animation = Sample(1).Animation;
			Samples[1].SampleValue = FVector(200.0, 0.0, 0.0);
			Samples[1].RateScale = 2.0f;
			Samples[2].Animation = Sample(0).Animation;
			Samples[2].SampleValue = FVector(400.0, 0.0, 0.0);

			AssertEqual_Int(TEXT("three samples added"), UBlendSpaceScriptingLibrary::Setup(&BlendSpace(), { Axis }, Samples), 3);
			AssertEqual_Int(TEXT("the sample count"), BlendSpace().GetNumberOfBlendSamples(), 3);
			AssertEqual_Float(TEXT("the axis range"), BlendSpace().GetAxisParameter(0).Max, 400.0f);
			AssertEqual_Float(TEXT("the second sample's rate scale"), Sample(1).RateScale, 2.0f);
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertValidatesClean(BlendSpace());
		});
		It(TEXT("leaves the blend space as it was when a sample is refused"), [this]()
		{
			// The axis and the first sample are accepted before the second is refused, so the rollback has writes to undo
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.Max = 300.0f;

			TArray<FBlendSample> Samples;
			Samples.AddDefaulted(2);
			Samples[0].Animation = Sample(0).Animation;
			Samples[0].SampleValue = FVector(50.0, 0.0, 0.0);
			Samples[1].Animation = Sample(1).Animation;
			Samples[1].SampleValue = FVector(500.0, 0.0, 0.0);

			ExpectRejection(TEXT("BLENDSPACE-0003"));
			AssertEqual_Int(TEXT("Setup is refused"), UBlendSpaceScriptingLibrary::Setup(&BlendSpace(), { Axis }, Samples), static_cast<int32>(INDEX_NONE));
			AssertEqual_Float(TEXT("the original axis range"), BlendSpace().GetAxisParameter(0).Max, 100.0f);
			AssertEqual_Int(TEXT("the original samples are back"), BlendSpace().GetNumberOfBlendSamples(), 2);
			AssertEqual_Float(TEXT("the original first sample"), static_cast<float>(Sample(0).SampleValue.X), 0.0f);
			AssertEqual_Float(TEXT("the original second sample"), static_cast<float>(Sample(1).SampleValue.X), 100.0f);
		});
		It(TEXT("refuses the blend space of a blend space graph node"), [this]()
		{
			// Owned by an animation blueprint, like the blend space a blend space graph node owns
			UAnimBlueprint* AnimBlueprint = NewObject<UAnimBlueprint>(GetTransientPackage(), NAME_None, RF_Transient);
			UBlendSpace* GraphBlendSpace = NewObject<UBlendSpace>(AnimBlueprint, NAME_None, RF_Transient);
			TArray<FBlendSample> Samples;
			Samples.AddDefaulted(1);

			AssertEqual_Int(TEXT("Setup is refused"), UBlendSpaceScriptingLibrary::Setup(GraphBlendSpace, {}, Samples), static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("no sample is added"), GraphBlendSpace->GetNumberOfBlendSamples(), 0);
		});
		It(TEXT("repairs an asset whose axis a property write left without a grid"), [this]()
		{
			Fixture->BlendSpace.Axis(0).GridNum = 0;
			FBlendParameter Axis = BlendSpace().GetAxisParameter(0);
			Axis.GridNum = 4;

			TArray<FBlendSample> Samples;
			Samples.AddDefaulted(2);
			Samples[0].Animation = Sample(0).Animation;
			Samples[0].SampleValue = FVector(0.0, 0.0, 0.0);
			Samples[1].Animation = Sample(1).Animation;
			Samples[1].SampleValue = FVector(100.0, 0.0, 0.0);

			AssertEqual_Int(TEXT("two samples added"), UBlendSpaceScriptingLibrary::Setup(&BlendSpace(), { Axis }, Samples), 2);
			AssertEqual_Int(TEXT("the axis has its grid back"), BlendSpace().GetAxisParameter(0).GridNum, 4);
			AssertTrue(TEXT("the runtime data is rebuilt"), BlendSpace().IsRuntimeDataValidForSampleCount());
			AssertValidatesClean(BlendSpace());
		});
	});

	const auto MakeNotifyPayload = []<typename PayloadType>(const PayloadType& InPayload)
	{
		FBlendSpaceNotifyPayload Payload;
		Payload.Payload.InitializeAs<PayloadType>(InPayload);
		return Payload;
	};

	// The scripting library's payload readers, hoisted onto the modified event's payload for Python
	DescribeFunction(TEXT("GetSamplePayload"), [this, MakeNotifyPayload]()
	{
		It(TEXT("reads a sample payload, the sample part of a derived payload, and defaults for another type"), [this, MakeNotifyPayload]()
		{
			FBlendSpaceSamplePayload Moved;
			Moved.SampleIndex = 1;
			FBlendSpaceSampleAddedPayload Added;
			Added.SampleIndex = 2;
			const FBlendSpaceAxisPayload Axis;

			AssertEqual_Int(TEXT("a sample payload"), UBlendSpaceScriptingLibrary::GetSamplePayload(MakeNotifyPayload(Moved)).SampleIndex, 1);
			AssertEqual_Int(TEXT("an added payload"), UBlendSpaceScriptingLibrary::GetSamplePayload(MakeNotifyPayload(Added)).SampleIndex, 2);
			AssertEqual_Int(TEXT("an axis payload"), UBlendSpaceScriptingLibrary::GetSamplePayload(MakeNotifyPayload(Axis)).SampleIndex, static_cast<int32>(INDEX_NONE));
			AssertEqual_Int(TEXT("no payload"), UBlendSpaceScriptingLibrary::GetSamplePayload(FBlendSpaceNotifyPayload()).SampleIndex, static_cast<int32>(INDEX_NONE));
		});
	});

	DescribeFunction(TEXT("GetSampleAddedPayload"), [this, MakeNotifyPayload]()
	{
		It(TEXT("reads the added sample, its animation and the duplicated sample"), [this, MakeNotifyPayload]()
		{
			FBlendSpaceSampleAddedPayload Added;
			Added.SampleIndex = 2;
			Added.Animation = Sample(0).Animation;
			Added.SourceSampleIndex = 0;

			const FBlendSpaceSampleAddedPayload Read = UBlendSpaceScriptingLibrary::GetSampleAddedPayload(MakeNotifyPayload(Added));
			AssertEqual_Int(TEXT("the sample"), Read.SampleIndex, 2);
			AssertTrue(TEXT("the animation"), Read.Animation == Sample(0).Animation);
			AssertEqual_Int(TEXT("the duplicated sample"), Read.SourceSampleIndex, 0);
		});
	});

	DescribeFunction(TEXT("GetSampleReplacedPayload"), [this, MakeNotifyPayload]()
	{
		It(TEXT("reads the replaced sample and its new animation"), [this, MakeNotifyPayload]()
		{
			FBlendSpaceSampleReplacedPayload Replaced;
			Replaced.SampleIndex = 1;
			Replaced.Animation = Sample(1).Animation;

			const FBlendSpaceSampleReplacedPayload Read = UBlendSpaceScriptingLibrary::GetSampleReplacedPayload(MakeNotifyPayload(Replaced));
			AssertEqual_Int(TEXT("the sample"), Read.SampleIndex, 1);
			AssertTrue(TEXT("the animation"), Read.Animation == Sample(1).Animation);
		});
	});

	DescribeFunction(TEXT("GetAxisPayload"), [this, MakeNotifyPayload]()
	{
		It(TEXT("reads the changed axis"), [this, MakeNotifyPayload]()
		{
			FBlendSpaceAxisPayload Axis;
			Axis.AxisIndex = 1;

			AssertEqual_Int(TEXT("the axis"), UBlendSpaceScriptingLibrary::GetAxisPayload(MakeNotifyPayload(Axis)).AxisIndex, 1);
		});
	});

	// The engine behaviour behind the readers: the rebuild and the validation pass

	Describe(TEXT("the rebuild"), [this, SequenceA]()
	{
		It(TEXT("brings the derived data up to date before the modified event reaches a listener"), [this, SequenceA]()
		{
			bool bListenerSawNewSample = false;
			const FDelegateHandle Handle = BlendSpace().GetModifiedEvent().AddLambda([this, &bListenerSawNewSample](UBlendSpace*, const EBlendSpaceNotifyType NotifyType, const FBlendSpaceNotifyPayload& Payload)
			{
				if (NotifyType == EBlendSpaceNotifyType::SampleAdded)
				{
					bListenerSawNewSample = BlendSpace().GetRuntimeDataSampleIndices().Contains(Payload.GetPayload<FBlendSpaceSampleAddedPayload>().SampleIndex);
				}
			});

			const int32 NewIndex = Controller().AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0));
			BlendSpace().GetModifiedEvent().Remove(Handle);

			AssertTrue(TEXT("the sample was added"), NewIndex != INDEX_NONE);
			AssertTrue(TEXT("the listener found the new sample in the runtime data"), bListenerSawNewSample);
		});
		It(TEXT("rebuilds runtime data left stale by a direct removal on a notification that names no property"), [this]()
		{
			Fixture->BlendSpace.Samples().RemoveAt(1);
			AssertFalse(TEXT("the runtime data is stale after the direct removal"), BlendSpace().IsRuntimeDataValidForSampleCount());
			BlendSpace().PostEditChange();
			AssertTrue(TEXT("the runtime data is valid again"), BlendSpace().IsRuntimeDataValidForSampleCount());
			for (const int32 Index : BlendSpace().GetRuntimeDataSampleIndices())
			{
				AssertTrue(TEXT("every runtime index addresses a sample"), Index < BlendSpace().GetNumSamples());
			}
		});
		It(TEXT("drops a duplicate pushed behind the controller's back on a notification that names no property"), [this]()
		{
			Fixture->BlendSpace.Samples().Add(FBlendSample(Sample(0).Animation, FVector(100.0, 0.0, 0.0), true, true));
			AssertEqual_Int(TEXT("the direct push added a duplicate"), BlendSpace().GetNumSamples(), 3);
			BlendSpace().PostEditChange();
			AssertEqual_Int(TEXT("the duplicate is removed"), BlendSpace().GetNumSamples(), 2);
			AssertTrue(TEXT("the runtime data is valid"), BlendSpace().IsRuntimeDataValidForSampleCount());
		});
		It(TEXT("keeps the survivor of thousands of coinciding samples valid and in the runtime data"), [this]()
		{
			// Enough duplicates that their removal shrinks the array: the old pass kept a reference into the old block
			FBlendSample Twin;
			Twin.Animation = Sample(0).Animation;
			Twin.SampleValue = FVector(50.0, 50.0, 0.0);
			for (int32 Index = 0; Index < 3000; ++Index)
			{
				Fixture->BlendSpace.Samples().Add(Twin);
			}
			BlendSpace().ValidateSampleData();
			AssertEqual_Int(TEXT("one survivor"), BlendSpace().GetNumberOfBlendSamples(), 3);
			AssertTrue(TEXT("the survivor is valid"), Sample(2).bIsValid);
			AssertTrue(TEXT("the runtime data holds it"), BlendSpace().GetRuntimeDataSampleIndices().Contains(2));
		});
		It(TEXT("rebuilds again once ResetUnusedAxes resets a collapsed axis the class does not use"), [this]()
		{
			// Tool-written content stored a 0..0 range on an axis the class does not use: nothing evaluates it, yet it blocked every rebuild, and the editor shows no control for it.
			// A used axis is the author's and stays.
			Fixture->BlendSpace.Axis(2).Min = 0.0f;
			Fixture->BlendSpace.Axis(2).Max = 0.0f;
			AssertFalse(TEXT("a collapsed unused axis blocks the rebuild"), BlendSpace().CanRebuildRuntimeData());
			AssertTrue(TEXT("the reset restores the unused axis"), BlendSpace().ResetUnusedAxes());
			AssertTrue(TEXT("the unused axis is back on the defaults"), Fixture->BlendSpace.Axis(2).Max > Fixture->BlendSpace.Axis(2).Min && Fixture->BlendSpace.Axis(2).GridNum == FBlendParameter().GridNum);
			AssertTrue(TEXT("the rebuild is possible again"), BlendSpace().CanRebuildRuntimeData());
			AssertFalse(TEXT("a second pass resets nothing"), BlendSpace().ResetUnusedAxes());

			Fixture->BlendSpace.Axis(0).Max = Fixture->BlendSpace.Axis(0).Min;
			AssertFalse(TEXT("a collapsed used axis is left to the author"), BlendSpace().ResetUnusedAxes());
		});
	});

	DescribeCoverage({ UBlendSpace::StaticClass(), UBlendSpaceScriptingLibrary::StaticClass() });
}
