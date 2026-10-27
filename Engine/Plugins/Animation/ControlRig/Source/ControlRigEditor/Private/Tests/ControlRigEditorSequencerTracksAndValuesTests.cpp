// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSequencerEditorLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Misc/AutomationTest.h"
#include "Rigs/RigHierarchy.h"
#include "Tests/ControlRigEditorSequencerTestUtilities.h"

namespace UE::ControlRigEditor::Tests
{
	/** Returns the fixture control's type, or None when it has no control. */
	static ERigControlType GetFixtureControlType(const FControlRigSequenceFixture& Fixture)
	{
		FRigControlElement* Element = Fixture.ControlRig ? Fixture.ControlRig->FindControl(Fixture.ControlName) : nullptr;
		return Element ? Fixture.ControlRig->GetHierarchy()->GetControlSettingsTopology(Element).ControlType : ERigControlType::Bool;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorSequencerTracksTest,
	"AI.ControlRigEditorSequencer.Tracks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorSequencerTracksTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests;
	FControlRigSequenceFixture Fixture;
	if (!TestTrue(TEXT("Fixture is open with an FK Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}

	TArray<FString> Errors = CaptureScriptErrors([this, &Fixture]()
	{
		UMovieSceneTrack* Found = UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(Fixture.World, Fixture.Sequence.Get(),
			FControlRigAssetStrongReference(TSubclassOf<UControlRig>(UFKControlRig::StaticClass())), Fixture.Binding);
		TestEqual(TEXT("Find returns the existing track"), Found, static_cast<UMovieSceneTrack*>(Fixture.Track));

		const TArray<FControlRigSequencerBindingProxy> Proxies = UControlRigSequencerEditorLibrary::GetControlRigs(Fixture.Sequence.Get());
		TestTrue(TEXT("GetControlRigs lists the fixture rig"), Proxies.ContainsByPredicate([&Fixture](const FControlRigSequencerBindingProxy& Proxy) { return Proxy.ControlRig == Fixture.ControlRig; }));

		UControlRigSequencerEditorLibrary::SetControlRigPriorityOrder(Fixture.Track, 7);
		TestEqual(TEXT("Priority order round trips"), UControlRigSequencerEditorLibrary::GetControlRigPriorityOrder(Fixture.Track), 7);

		UControlRigSequencerEditorLibrary::SetControlsMask(Fixture.Section, { Fixture.ControlName }, false);
		TestFalse(TEXT("Masked control reports masked"), UControlRigSequencerEditorLibrary::GetControlsMask(Fixture.Section, Fixture.ControlName));
		UControlRigSequencerEditorLibrary::ShowAllControls(Fixture.Section);
		TestTrue(TEXT("ShowAllControls unmasks the control"), UControlRigSequencerEditorLibrary::GetControlsMask(Fixture.Section, Fixture.ControlName));

		TestTrue(TEXT("Fixture rig is FK"), UControlRigSequencerEditorLibrary::IsFKControlRig(Fixture.ControlRig));
		TestFalse(TEXT("Fixture rig is not layered"), UControlRigSequencerEditorLibrary::IsLayeredControlRig(Fixture.ControlRig));
	});
	TestEqual(TEXT("Track success paths raise nothing"), Errors.Num(), 0);

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::SetControlRigPriorityOrder(Fixture.Track, -3);
	});
	TestTrue(TEXT("A negative priority order raises"), IsSingleError(Errors, TEXT("SetControlRigPriorityOrder: PriorityOrder -3 is negative")));
	TestEqual(TEXT("A rejected priority order leaves the priority unchanged"), UControlRigSequencerEditorLibrary::GetControlRigPriorityOrder(Fixture.Track), 7);

	Errors = CaptureScriptErrors([&Fixture]()
	{
		FMovieSceneBindingProxy ForeignBinding = Fixture.Binding;
		ForeignBinding.Sequence = nullptr;
		UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(Fixture.World, Fixture.Sequence.Get(),
			FControlRigAssetStrongReference(TSubclassOf<UControlRig>(UFKControlRig::StaticClass())), ForeignBinding);
	});
	TestTrue(TEXT("A binding from another sequence raises"), IsSingleError(Errors, TEXT("The binding does not belong to level sequence")));

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::SetControlRigLayeredMode(Fixture.Track, false);
	});
	TestTrue(TEXT("Converting to the current mode raises"), IsSingleError(Errors, TEXT("already in absolute mode")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorSequencerValuesTest,
	"AI.ControlRigEditorSequencer.Values",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorSequencerValuesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests;
	FControlRigSequenceFixture Fixture;
	if (!TestTrue(TEXT("Fixture is open with an FK Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}
	if (GetFixtureControlType(Fixture) != ERigControlType::EulerTransform)
	{
		AddWarning(TEXT("The fixture's first control is not an EulerTransform control; value round trip skipped"));
		return true;
	}

	const FFrameNumber Frame(10);
	const FEulerTransform Expected(FVector(10.0, 20.0, 30.0), FRotator(0.0, 45.0, 0.0), FVector::OneVector);
	TArray<FString> Errors = CaptureScriptErrors([this, &Fixture, Frame, &Expected]()
	{
		const auto CountFloatKeys = [&Fixture]()
		{
			int32 NumKeys = 0;
			for (const FMovieSceneFloatChannel* Channel : Fixture.Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>())
			{
				NumKeys += Channel ? Channel->GetNumKeys() : 0;
			}
			return NumKeys;
		};
		// Reads the section's channel proxy only after the first set.
		UControlRigSequencerEditorLibrary::SetLocalControlRigEulerTransform(Fixture.Sequence.Get(), Fixture.ControlRig, Fixture.ControlName, Frame, Expected);
		const int32 KeysAfter = CountFloatKeys();
		TestTrue(TEXT("Setting a value on a new track keys the section"), KeysAfter > 0);
		const FEulerTransform Read = UControlRigSequencerEditorLibrary::GetLocalControlRigEulerTransform(Fixture.Sequence.Get(), Fixture.ControlRig, Fixture.ControlName, Frame);
		if (!TestTrue(TEXT("Keyed location round trips"), Read.GetLocation().Equals(Expected.GetLocation(), 0.01)))
		{
			AddInfo(FString::Printf(TEXT("Control '%s' read back location %s; section float keys %d"),
				*Fixture.ControlName.ToString(), *Read.GetLocation().ToString(), KeysAfter));
		}

		UControlRigSequencerEditorLibrary::KeyControlsAtFrames(Fixture.Section, { Fixture.ControlName }, { FFrameNumber(20) });
	});
	TestEqual(TEXT("Value success paths raise nothing"), Errors.Num(), 0);

	Errors = CaptureScriptErrors([&Fixture, Frame]()
	{
		UControlRigSequencerEditorLibrary::GetLocalControlRigFloat(Fixture.Sequence.Get(), Fixture.ControlRig, Fixture.ControlName, Frame);
	});
	TestTrue(TEXT("Reading with the wrong type raises"), IsSingleError(Errors, TEXT("has the wrong type for this function")));

	Errors = CaptureScriptErrors([&Fixture, Frame]()
	{
		UControlRigSequencerEditorLibrary::GetLocalControlRigEulerTransform(Fixture.Sequence.Get(), Fixture.ControlRig, TEXT("NoSuchControl"), Frame);
	});
	TestTrue(TEXT("Reading an unknown control raises"), IsSingleError(Errors, TEXT("Control 'NoSuchControl' does not exist")));

	ULevelSequence* OtherSequence = NewObject<ULevelSequence>(GetTransientPackage());
	OtherSequence->Initialize();
	Errors = CaptureScriptErrors([&Fixture, Frame, OtherSequence]()
	{
		UControlRigSequencerEditorLibrary::GetLocalControlRigEulerTransform(OtherSequence, Fixture.ControlRig, Fixture.ControlName, Frame);
	});
	TestTrue(TEXT("Reading through a sequence that is not focused raises"), IsSingleError(Errors, TEXT("is not the sequence focused in Sequencer")));

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::SetLocalControlRigEulerTransforms(Fixture.Sequence.Get(), Fixture.ControlRig, Fixture.ControlName, { FFrameNumber(1), FFrameNumber(2) }, { FEulerTransform::Identity });
	});
	TestTrue(TEXT("Mismatched frames and values raise"), IsSingleError(Errors, TEXT("the counts must match")));

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::KeyControlsAtFrames(Fixture.Section, { TEXT("NoSuchControl") }, { FFrameNumber(1) });
	});
	TestTrue(TEXT("Keying an unknown control raises"), IsSingleError(Errors, TEXT("Controls do not exist on Control Rig")));

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::GetControlValues(Fixture.Sequence.Get(), Fixture.ControlRig, { Fixture.ControlName }, {});
	});
	TestTrue(TEXT("Batch reads with no frames raise"), IsSingleError(Errors, TEXT("Frames is empty")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
