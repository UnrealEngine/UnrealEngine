// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSequencerEditorLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tests/ControlRigEditorSequencerTestUtilities.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorSequencerReferenceTest,
	"AI.ControlRigEditorSequencer.Reference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorSequencerReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests;
	FControlRigSequenceFixture Fixture;
	if (!TestTrue(TEXT("Fixture is open with an FK Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}

	TArray<FString> Errors = CaptureScriptErrors([this, &Fixture]()
	{
		const FControlRigAssetStrongReference Reference = UControlRigSequencerEditorLibrary::MakeControlRigReference(TEXT("/Script/ControlRig.FKControlRig"));
		TestTrue(TEXT("A Control Rig class path makes a valid reference"), Reference.IsValid());

		const TArray<FControlRigSequencerBindingProxy> Matches = UControlRigSequencerEditorLibrary::FindControlRigTracks(Fixture.Sequence.Get(), Reference);
		TestEqual(TEXT("One Control Rig track matches"), Matches.Num(), 1);
		if (Matches.Num() == 1)
		{
			TestTrue(TEXT("The match is the fixture track"), Matches[0].Track == Fixture.Track && Matches[0].ControlRig == Fixture.ControlRig);
			TestTrue(TEXT("The match carries the fixture binding"), Matches[0].Proxy.BindingID == Fixture.Binding.BindingID);
		}

		UMovieSceneTrack* Found = UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(Fixture.World, Fixture.Sequence.Get(), Reference, Fixture.Binding);
		TestEqual(TEXT("The reference finds the existing track"), Found, static_cast<UMovieSceneTrack*>(Fixture.Track));
	});
	TestEqual(TEXT("Reference success paths raise nothing"), Errors.Num(), 0);

	Errors = CaptureScriptErrors([]()
	{
		UControlRigSequencerEditorLibrary::MakeControlRigReference(TEXT("/Script/Engine.Actor"));
	});
	TestTrue(TEXT("A class that is not a Control Rig raises"), IsSingleError(Errors, TEXT("is not a Control Rig asset or Control Rig class")));

	Errors = CaptureScriptErrors([]()
	{
		UControlRigSequencerEditorLibrary::MakeControlRigReference(TEXT("/Game/Automation/ControlRigEditorSequencer/NoSuchRig"));
	});
	TestTrue(TEXT("A missing asset raises"), IsSingleError(Errors, TEXT("is not a Control Rig asset or Control Rig class")));

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::FindControlRigTracks(Fixture.Sequence.Get(), FControlRigAssetStrongReference());
	});
	TestTrue(TEXT("An invalid reference raises"), IsSingleError(Errors, TEXT("FindControlRigTracks: The Control Rig reference is not a valid")));

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::LoadAnimSequenceIntoControlRigSectionWithRange(Fixture.Section, nullptr, nullptr, FFrameNumber(0), false, FFrameNumber(0), FFrameNumber(0));
	});
	TestTrue(TEXT("Loading without an animation raises before resolving the skeletal mesh"), IsSingleError(Errors, TEXT("The animation sequence is null")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorSequencerControlsTest,
	"AI.ControlRigEditorSequencer.Controls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorSequencerControlsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests;
	FControlRigSequenceFixture Fixture;
	if (!TestTrue(TEXT("Fixture is open with an FK Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}

	TArray<FString> Errors = CaptureScriptErrors([this, &Fixture]()
	{
		const TArray<FControlRigSequencerControlInfo> Controls = UControlRigSequencerEditorLibrary::GetControlRigControls(Fixture.ControlRig);
		TestTrue(TEXT("The control list includes the fixture control"), Controls.ContainsByPredicate([&Fixture](const FControlRigSequencerControlInfo& Info) { return Info.ControlName == Fixture.ControlName; }));

		UControlRigSequencerEditorLibrary::SelectControlRigControls(Fixture.ControlRig, { Fixture.ControlName });
		TestEqual(TEXT("Only the fixture control is selected"), UControlRigSequencerEditorLibrary::GetSelectedControlRigControls(Fixture.ControlRig), TArray<FName>{ Fixture.ControlName });

		UControlRigSequencerEditorLibrary::SelectControlRigControls(Fixture.ControlRig, { Fixture.ControlName }, false, false);
		TestEqual(TEXT("Deselecting clears the selection"), UControlRigSequencerEditorLibrary::GetSelectedControlRigControls(Fixture.ControlRig).Num(), 0);
	});
	TestEqual(TEXT("Control success paths raise nothing"), Errors.Num(), 0);

	Errors = CaptureScriptErrors([&Fixture]()
	{
		UControlRigSequencerEditorLibrary::SelectControlRigControls(Fixture.ControlRig, { TEXT("NoSuchControl") });
	});
	TestTrue(TEXT("Selecting an unknown control raises"), IsSingleError(Errors, TEXT("Controls do not exist on Control Rig")));

	Errors = CaptureScriptErrors([]()
	{
		UControlRigSequencerEditorLibrary::GetControlRigControls(nullptr);
	});
	TestTrue(TEXT("A null rig raises"), IsSingleError(Errors, TEXT("GetControlRigControls: The Control Rig is null")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
