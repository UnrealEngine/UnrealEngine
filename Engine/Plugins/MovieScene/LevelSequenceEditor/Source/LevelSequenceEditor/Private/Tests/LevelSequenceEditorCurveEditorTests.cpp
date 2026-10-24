// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerCurveEditorObject.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CurveEditor.h"
#include "CurveEditorSelection.h"
#include "CurveEditorTypes.h"
#include "Curves/RichCurve.h"
#include "ICurveEditorBounds.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Math/Range.h"
#include "Misc/AutomationTest.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameRate.h"
#include "Misc/Guid.h"
#include "MovieScene.h"
#include "RichCurveEditorModel.h"
#include "SCurveEditorPanel.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::LevelSequenceEditor::Tests
{

/**
 * A level sequence with two seconds of playback, opened in Sequencer together with its Curve Editor scripting object
 * and closed again on destruction.
 */
struct FOpenCurveEditorSequence
{
	static constexpr double PlaybackSeconds = 2.0;

	FOpenCurveEditorSequence()
	{
		const FString PackagePath = FString::Printf(TEXT("/Game/Automation/LevelSequenceEditorCurveEditor/Sequence_%s"), *FGuid::NewGuid().ToString());
		Package.Reset(CreatePackage(*PackagePath));
		Sequence.Reset(NewObject<ULevelSequence>(Package.Get(), TEXT("Sequence"), RF_Public | RF_Standalone | RF_Transactional));
		Sequence->Initialize();

		UMovieScene* const MovieScene = Sequence->GetMovieScene();
		MovieScene->SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), MovieScene->GetTickResolution().AsFrameNumber(PlaybackSeconds)));
		MovieScene->SetWorkingRange(-1.0, 5.0);
		MovieScene->SetViewRange(-1.0, 5.0);
		Package->SetDirtyFlag(false);

		if (ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(Sequence.Get()))
		{
			// Bound to the Sequencer just opened, not to whichever one the subsystem lists first
			TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
			CurveEditorObject.Reset(NewObject<USequencerCurveEditorObject>(GetTransientPackage()));
			CurveEditorObject->SetSequencer(Sequencer);
		}
	}

	~FOpenCurveEditorSequence()
	{
		if (CurveEditorObject.IsValid())
		{
			ULevelSequenceEditorBlueprintLibrary::CloseLevelSequence();
		}

		Sequence->ClearFlags(RF_Public | RF_Standalone);
		Package->SetDirtyFlag(false);
	}

	TStrongObjectPtr<UPackage> Package;
	TStrongObjectPtr<ULevelSequence> Sequence;
	TStrongObjectPtr<USequencerCurveEditorObject> CurveEditorObject;
};

} // namespace UE::LevelSequenceEditor::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorViewModeTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.ViewMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorViewModeTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code.
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);

	const FOpenCurveEditorSequence Fixture;
	USequencerCurveEditorObject* const CurveEditorObject = Fixture.CurveEditorObject.Get();
	if (!TestNotNull(TEXT("Sequence opens with a Curve Editor"), CurveEditorObject))
	{
		return false;
	}

	TestTrue(TEXT("A new Curve Editor starts in Absolute"), CurveEditorObject->GetViewMode() == ESequencerCurveEditorViewMode::Absolute);

	// The panel holds the mode whether or not the Curve Editor tab is open
	CurveEditorObject->CloseCurveEditor();
	CurveEditorObject->SetViewMode(ESequencerCurveEditorViewMode::Stacked);
	TestTrue(TEXT("Stacked is set while closed"), CurveEditorObject->GetViewMode() == ESequencerCurveEditorViewMode::Stacked);

	CurveEditorObject->OpenCurveEditor();
	TestTrue(TEXT("Stacked survives opening"), CurveEditorObject->GetViewMode() == ESequencerCurveEditorViewMode::Stacked);
	CurveEditorObject->SetViewMode(ESequencerCurveEditorViewMode::Normalized);
	TestTrue(TEXT("Normalized is set while open"), CurveEditorObject->GetViewMode() == ESequencerCurveEditorViewMode::Normalized);
	CurveEditorObject->SetViewMode(ESequencerCurveEditorViewMode::Absolute);
	TestTrue(TEXT("Absolute is set again"), CurveEditorObject->GetViewMode() == ESequencerCurveEditorViewMode::Absolute);

	// A view mode outside the three built-ins can only arrive through the panel's own setter
	const TSharedPtr<SCurveEditorPanel> Panel = CurveEditorObject->GetCurveEditor()->GetPanel();
	Panel->SetViewMode(ECurveEditorViewID::CUSTOM_START);
	AddExpectedErrorPlain(TEXT("GetViewMode found a view mode that is not Absolute, Stacked or Normalized"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->GetViewMode();
	Panel->SetViewMode(ECurveEditorViewID::Absolute);
	TestTrue(TEXT("Absolute reads again after a custom mode"), CurveEditorObject->GetViewMode() == ESequencerCurveEditorViewMode::Absolute);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorFramingTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.Framing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorFramingTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code.
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);

	const FOpenCurveEditorSequence Fixture;
	USequencerCurveEditorObject* const CurveEditorObject = Fixture.CurveEditorObject.Get();
	if (!TestNotNull(TEXT("Sequence opens with a Curve Editor"), CurveEditorObject))
	{
		return false;
	}

	CurveEditorObject->CloseCurveEditor();
	if (!TestFalse(TEXT("Curve Editor starts closed"), CurveEditorObject->IsCurveEditorOpen()))
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("FrameAll requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->FrameAll();
	AddExpectedErrorPlain(TEXT("FrameSelection requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->FrameSelection();

	CurveEditorObject->OpenCurveEditor();
	if (!TestTrue(TEXT("Curve Editor opens"), CurveEditorObject->IsCurveEditorOpen()))
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("FrameSelection requires selected keys"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->FrameSelection();

	// With no curve shown, framing falls back to the time slider's bounds, which Sequencer binds to the playback range
	const TSharedPtr<FCurveEditor> CurveEditor = CurveEditorObject->GetCurveEditor();
	ICurveEditorBounds& Bounds = CurveEditor->GetBounds();
	Bounds.SetInputBounds(0.5, 1.0);
	CurveEditorObject->FrameAll();
	double InputMin = 0.0;
	double InputMax = 0.0;
	Bounds.GetInputBounds(InputMin, InputMax);
	TestTrue(TEXT("FrameAll frames the playback range with padding"),
		InputMin <= 0.0 && InputMin > -FOpenCurveEditorSequence::PlaybackSeconds
		&& InputMax >= FOpenCurveEditorSequence::PlaybackSeconds && InputMax < 2.0 * FOpenCurveEditorSequence::PlaybackSeconds);

	// A curve of the test's own, since showing a Sequencer channel needs the outliner to sync over a tick.
	// It is removed again before the local FRichCurve dies.
	FRichCurve RichCurve;
	const FKeyHandle FirstKey = RichCurve.AddKey(0.5f, 1.f);
	const FKeyHandle SecondKey = RichCurve.AddKey(1.0f, 2.f);
	RichCurve.AddKey(1.5f, 3.f);
	const FCurveModelID CurveID = CurveEditor->AddCurve(MakeUnique<FRichCurveEditorModelRaw>(&RichCurve, Fixture.Sequence.Get()));

	CurveEditorObject->FrameAll();
	Bounds.GetInputBounds(InputMin, InputMax);
	TestTrue(TEXT("FrameAll stays on the playback range with a curve shown"),
		InputMin <= 0.0 && InputMin > -FOpenCurveEditorSequence::PlaybackSeconds
		&& InputMax >= FOpenCurveEditorSequence::PlaybackSeconds && InputMax < 2.0 * FOpenCurveEditorSequence::PlaybackSeconds);

	CurveEditor->GetSelection().Add(CurveID, ECurvePointType::Key, { FirstKey, SecondKey });
	CurveEditorObject->FrameSelection();
	Bounds.GetInputBounds(InputMin, InputMax);
	TestTrue(TEXT("FrameSelection frames the selected keys"), InputMin <= 0.5 && InputMin >= 0.25 && InputMax >= 1.0 && InputMax <= 1.25);

	CurveEditor->RemoveCurve(CurveID);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorNoSequencerTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.NoSequencer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorNoSequencerTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code.
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);

	// Keep the scripting object past its Sequencer, as a Python reference does once the sequence closes
	TStrongObjectPtr<USequencerCurveEditorObject> CurveEditorObject;
	{
		const FOpenCurveEditorSequence Fixture;
		if (!TestNotNull(TEXT("Sequence opens with a Curve Editor"), Fixture.CurveEditorObject.Get()))
		{
			return false;
		}

		CurveEditorObject = Fixture.CurveEditorObject;
	}

	AddExpectedErrorPlain(TEXT("SetViewMode requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SetViewMode(ESequencerCurveEditorViewMode::Stacked);
	AddExpectedErrorPlain(TEXT("GetViewMode requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->GetViewMode();
	AddExpectedErrorPlain(TEXT("FrameAll requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->FrameAll();
	AddExpectedErrorPlain(TEXT("FrameSelection requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->FrameSelection();

	return true;
}

#endif
