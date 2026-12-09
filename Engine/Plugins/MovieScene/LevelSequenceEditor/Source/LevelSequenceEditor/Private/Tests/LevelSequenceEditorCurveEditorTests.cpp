// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SequencerCurveEditorObject.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "CurveEditor.h"
#include "CurveEditorSelection.h"
#include "CurveEditorTypes.h"
#include "Curves/CurveFloat.h"
#include "Curves/RichCurve.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "ICurveEditorBounds.h"
#include "ICurveEditorModule.h"
#include "KeyParams.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "LevelSequenceEditorSubsystem.h"
#include "Math/Range.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameRate.h"
#include "Misc/Guid.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "RichCurveEditorModel.h"
#include "SCurveEditorPanel.h"
#include "ScopedTransaction.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tree/CurveEditorTree.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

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

/** A curve whose owning object is not its section and whose section comes from GetOwningObjectOrOuter, as on time warp curves. */
class FSectionOuterCurveModel final : public FRichCurveEditorModelRaw
{
public:
	FSectionOuterCurveModel(FRichCurve* InRichCurve, UObject* InOwner, UMovieSceneSection* InSection)
		: FRichCurveEditorModelRaw(InRichCurve, InOwner)
		, Section(InSection)
	{
	}

	using FRichCurveEditorModelRaw::GetOwningObjectOrOuter;

	virtual UObject* GetOwningObjectOrOuter(UClass* Class) const override
	{
		UMovieSceneSection* const SectionObject = Section.Get();
		return SectionObject && SectionObject->IsA(Class) ? SectionObject : FRichCurveEditorModelRaw::GetOwningObjectOrOuter(Class);
	}

private:
	TWeakObjectPtr<UMovieSceneSection> Section;
};

/** A curve that cannot create a buffered copy of itself, as Event and Constraint channel curves cannot */
class FUnbufferableCurveModel final : public FRichCurveEditorModelRaw
{
public:
	FUnbufferableCurveModel(FRichCurve* const InRichCurve, UObject* const InOwner)
		: FRichCurveEditorModelRaw(InRichCurve, InOwner)
	{
	}

	virtual TUniquePtr<IBufferedCurveModel> CreateBufferedCurveCopy() const override
	{
		return nullptr;
	}
};

/**
 * A curve that removes keys without modifying its owner first, so the owner's first Modify() during an apply comes
 * from AddKeys, after its keys are gone
 */
class FLateModifyCurveModel final : public FRichCurveEditorModelRaw
{
public:
	FLateModifyCurveModel(FRichCurve* const InRichCurve, UObject* const InOwner)
		: FRichCurveEditorModelRaw(InRichCurve, InOwner)
	{
	}

	virtual void RemoveKeys(const TArrayView<const FKeyHandle> InKeys, const double InCurrentTime) override
	{
		FRichCurve& Curve = GetRichCurve();
		for (const FKeyHandle& Key : InKeys)
		{
			if (Curve.IsKeyHandleValid(Key))
			{
				Curve.DeleteKey(Key);
			}
		}
	}
};

/**
 * Gives the editor a transaction buffer of the test's own for as long as this lives. The transactions a test makes hold
 * its curves and sequence, and this keeps them out of the editor's undo and redo history altogether. Create it only
 * while the editor has no transaction open, since the first one recorded here would take GUndo from it. The editor's
 * undo clients listen to its own buffer, so an undo here restores the recorded data without telling them. A test can
 * check that data, but not what those clients do after an undo.
 */
class FScopedPrivateTransactionBuffer final
{
public:
	FScopedPrivateTransactionBuffer()
		: EditorBuffer(GEditor->Trans.Get())
		, PrivateBuffer(NewObject<UTransBuffer>(GetTransientPackage()))
	{
		PrivateBuffer->Initialize(MaxMemory);
		GEditor->Trans = PrivateBuffer.Get();
	}

	~FScopedPrivateTransactionBuffer()
	{
		GEditor->Trans = EditorBuffer.Get();
		PrivateBuffer->Reset(FText::FromString(TEXT("Private test buffer")));
	}

	/** The number of transactions recorded in this buffer */
	int32 GetNumTransactions() const
	{
		return PrivateBuffer->GetQueueLength();
	}

	/** Undo the newest transaction recorded in this buffer, which can only be one the test made */
	bool UndoNewest()
	{
		return PrivateBuffer->Undo();
	}

	UE_NONCOPYABLE(FScopedPrivateTransactionBuffer)

private:
	static constexpr SIZE_T MaxMemory = 1024 * 1024;

	// GEditor stops referencing its own buffer while the private one is installed, so it is kept alive here
	const TStrongObjectPtr<UTransactor> EditorBuffer;
	const TStrongObjectPtr<UTransBuffer> PrivateBuffer;
};

/**
 * Makes the same call the Curve Editor context menu makes for the count in its Apply and Swap entries. The menu builder
 * is private to the CurveEditor module, so this checks the count rather than the menu itself.
 */
static int32 GetNumBufferedCurvesToApplyToSelection(const FCurveEditor& CurveEditor)
{
	return CurveEditor.GetNumBufferedCurvesToApply(CurveEditor.GetSelectionFromTreeAndKeys());
}

/** Adds a rich curve with the given long display name to the Curve Editor */
static FCurveModelID AddNamedCurve(FCurveEditor& CurveEditor, FRichCurve& RichCurve, UObject* const Owner, const TCHAR* const LongDisplayName)
{
	TUniquePtr<FRichCurveEditorModelRaw> CurveModel = MakeUnique<FRichCurveEditorModelRaw>(&RichCurve, Owner);
	CurveModel->SetLongDisplayName(FText::FromString(LongDisplayName));
	// Curves of the same name and owner would otherwise be given the same ID
	CurveModel->InitCurveId();
	return CurveEditor.AddCurve(MoveTemp(CurveModel));
}

/** Selects every key of the given curves, replacing the current key selection */
static void SelectAllCurveKeys(FCurveEditor& CurveEditor, const TConstArrayView<FCurveModelID> CurveIDs)
{
	CurveEditor.GetSelection().Clear();
	for (const FCurveModelID& CurveID : CurveIDs)
	{
		CurveEditor.GetSelection().Add(CurveID, ECurvePointType::Key, CurveEditor.FindCurve(CurveID)->GetAllKeys());
	}
}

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorBufferedCurvesTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.BufferedCurves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorBufferedCurvesTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);

	// A transaction the editor has open would take what the fixture below records, and would stop recording once the
	// test's own buffer took GUndo
	if (!TestFalse(TEXT("The editor has no transaction open"), GEditor->Trans->IsActive()))
	{
		return false;
	}

	const FOpenCurveEditorSequence Fixture;
	USequencerCurveEditorObject* const CurveEditorObject = Fixture.CurveEditorObject.Get();
	if (!TestNotNull(TEXT("Sequence opens with a Curve Editor"), CurveEditorObject))
	{
		return false;
	}

	// Apply and Swap leave transactions that hold this test's curves and sequence. They go into a buffer of the test's
	// own, so the editor's undo and redo history is never touched and nothing has to be undone afterwards.
	FScopedPrivateTransactionBuffer PrivateTransactionBuffer;

	CurveEditorObject->CloseCurveEditor();
	AddExpectedErrorPlain(TEXT("BufferCurves requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->BufferCurves();
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();

	CurveEditorObject->OpenCurveEditor();
	if (!TestTrue(TEXT("Curve Editor opens"), CurveEditorObject->IsCurveEditorOpen()))
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("BufferCurves requires selected curves"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->BufferCurves();

	const TSharedPtr<FCurveEditor> CurveEditor = CurveEditorObject->GetCurveEditor();
	FCurveEditorSelection& Selection = CurveEditor->GetSelection();
	const TArray<TUniquePtr<IBufferedCurveModel>>& BufferedCurves = CurveEditor->GetBufferedCurves();
	ULevelSequence* const Sequence = Fixture.Sequence.Get();

	// A buffered curve's value at a time, found by the name it was buffered under, or 0 when no buffered curve has
	// that name
	const auto EvaluateBufferedCurve = [&BufferedCurves](const TCHAR* const InName, const double InTime)
	{
		double Value = 0.0;
		for (const TUniquePtr<IBufferedCurveModel>& BufferedCurve : BufferedCurves)
		{
			if (BufferedCurve.IsValid() && BufferedCurve->GetLongDisplayName() == InName)
			{
				BufferedCurve->Evaluate(InTime, Value);
			}
		}

		return Value;
	};

	FRichCurve RichCurveA;
	const FKeyHandle KeyA0 = RichCurveA.AddKey(0.5f, 1.f);
	const FKeyHandle KeyA1 = RichCurveA.AddKey(1.0f, 2.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelA = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveA, Sequence);
	ModelA->SetShortDisplayName(FText::FromString(TEXT("CurveA")));
	const FCurveModelID CurveIDA = CurveEditor->AddCurve(MoveTemp(ModelA));

	FRichCurve RichCurveB;
	const FKeyHandle KeyB0 = RichCurveB.AddKey(0.5f, 3.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelB = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveB, Sequence);
	ModelB->SetShortDisplayName(FText::FromString(TEXT("CurveB")));
	const FCurveModelID CurveIDB = CurveEditor->AddCurve(MoveTemp(ModelB));

	Selection.Add(CurveIDA, ECurvePointType::Key, { KeyA0, KeyA1 });

	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves requires buffered curves"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves requires buffered curves"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();

	CurveEditorObject->BufferCurves();
	TestEqual(TEXT("Buffering stores one curve"), CurveEditorObject->GetNumBufferedCurves(), 1);

	// Apply and Swap replace every key of the target curve (remove then re-add from the buffered positions), which
	// hands the remaining keys new handles. KeyA0 and KeyA1 are only good up to the first Apply or Swap below, so
	// values are written and read by time from here on rather than through those handles.
	RichCurveA.UpdateOrAddKey(0.5f, 11.f);
	RichCurveA.UpdateOrAddKey(1.0f, 12.f);
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("Apply restores the buffered value at the first key"), RichCurveA.Eval(0.5f), 1.f);
	TestEqual(TEXT("Apply restores the buffered value at the second key"), RichCurveA.Eval(1.0f), 2.f);
	TestEqual(TEXT("Apply leaves the buffer untouched"), EvaluateBufferedCurve(TEXT("CurveA"), 0.5), 1.0);

	RichCurveA.UpdateOrAddKey(0.5f, 21.f);
	RichCurveA.UpdateOrAddKey(1.0f, 22.f);
	CurveEditorObject->SwapBufferedCurves();
	TestEqual(TEXT("Swap restores the buffered value at the first key"), RichCurveA.Eval(0.5f), 1.f);
	TestEqual(TEXT("Swap restores the buffered value at the second key"), RichCurveA.Eval(1.0f), 2.f);

	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("A second apply returns the swapped-in value at the first key"), RichCurveA.Eval(0.5f), 21.f);
	TestEqual(TEXT("A second apply returns the swapped-in value at the second key"), RichCurveA.Eval(1.0f), 22.f);

	// Buffer a second, distinctly-named curve so the buffer holds two names neither of which is the third
	// curve's: with the selection and buffer counts also disagreeing, ApplyBufferedCurves has no intent match
	// and nothing to fall back to
	Selection.Clear();
	Selection.Add(CurveIDB, ECurvePointType::Key, { KeyB0 });
	CurveEditorObject->BufferCurves();
	TestEqual(TEXT("Buffering the second curve keeps both"), CurveEditorObject->GetNumBufferedCurves(), 2);

	FRichCurve RichCurveC;
	const FKeyHandle KeyC0 = RichCurveC.AddKey(0.5f, 5.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelC = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveC, Sequence);
	ModelC->SetShortDisplayName(FText::FromString(TEXT("CurveC")));
	const FCurveModelID CurveIDC = CurveEditor->AddCurve(MoveTemp(ModelC));

	Selection.Clear();
	Selection.Add(CurveIDC, ECurvePointType::Key, { KeyC0 });
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves could not match the buffered curves to the selected curves"), EAutomationExpectedErrorFlags::Contains, 1);
	const int32 NumTransactionsBeforeNoMatch = PrivateTransactionBuffer.GetNumTransactions();
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("An apply that matches nothing leaves no undo entry"), PrivateTransactionBuffer.GetNumTransactions(), NumTransactionsBeforeNoMatch);

	// The same call inside a caller's own transaction has to leave that transaction alone, since cancelling a nested
	// transaction cancels the whole of it. Modify() gives the sequence a new signature, so the caller's transaction
	// holds a change and is kept when it ends.
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves could not match the buffered curves to the selected curves"), EAutomationExpectedErrorFlags::Contains, 1);
	{
		const FScopedTransaction CallerTransaction(FText::FromString(TEXT("Caller transaction")));
		Sequence->Modify();
		CurveEditorObject->SwapBufferedCurves();
	}

	TestEqual(TEXT("A swap that matches nothing leaves its caller's transaction in place"), PrivateTransactionBuffer.GetNumTransactions(), NumTransactionsBeforeNoMatch + 1);

	// A curve that cannot create a buffered copy of itself (as Event and Constraint channel curves cannot).
	// BufferCurves raises before even trying, since FCurveEditor::AddBufferedCurves would otherwise only log a
	// warning and silently buffer nothing for it. Apply and Swap now also raise as a write target, since applying a
	// generic buffered curve onto one could discard type-specific payload its keys carry (as event channel keys do).
	FRichCurve RichCurveD;
	const FKeyHandle KeyD0 = RichCurveD.AddKey(0.5f, 7.f);
	TUniquePtr<FUnbufferableCurveModel> ModelD = MakeUnique<FUnbufferableCurveModel>(&RichCurveD, Sequence);
	ModelD->SetShortDisplayName(FText::FromString(TEXT("CurveD")));
	const FCurveModelID CurveIDD = CurveEditor->AddCurve(MoveTemp(ModelD));

	Selection.Clear();
	Selection.Add(CurveIDD, ECurvePointType::Key, { KeyD0 });
	AddExpectedErrorPlain(TEXT("BufferCurves cannot buffer 'CurveD', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->BufferCurves();

	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves cannot write to 'CurveD', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves cannot write to 'CurveD', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();

	// A curve that also cannot create a buffered copy of itself, but matched by intent to the existing "CurveA"
	// buffered slot rather than CurveD's unmatched case. Scripting rejects it through the same write-target check as
	// CurveD. Because it matches, an apply that got past that check would write the buffered CurveA onto it, which the
	// unchanged check below would catch. A swap would still be stopped by the engine, as the direct call further down
	// shows. A distinct channel name keeps FCurveEditor::AddCurve from treating this as a re-add of CurveA, whose ID is
	// still live: FCurveMetaDataIdentifiers also compares owner and channel name, not just display name.
	FRichCurve RichCurveE;
	const FKeyHandle KeyE0 = RichCurveE.AddKey(0.25f, 9.f);
	TUniquePtr<FUnbufferableCurveModel> ModelE = MakeUnique<FUnbufferableCurveModel>(&RichCurveE, Sequence);
	ModelE->SetShortDisplayName(FText::FromString(TEXT("CurveA")));
	ModelE->SetChannelName(TEXT("CurveE"));
	const FCurveModelID CurveIDE = CurveEditor->AddCurve(MoveTemp(ModelE));

	Selection.Clear();
	Selection.Add(CurveIDE, ECurvePointType::Key, { KeyE0 });
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves cannot write to 'CurveA', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("A rejected apply leaves the unbufferable target's own curve unchanged"), RichCurveE.Eval(0.25f), 9.f);
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves cannot write to 'CurveA', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();
	TestEqual(TEXT("A rejected swap leaves the unbufferable target's own curve unchanged"), RichCurveE.Eval(0.25f), 9.f);

	// The interactive Swap command has no write-target check and calls FCurveEditor::ApplyBufferedCurves directly,
	// so exercise that engine path here too, bypassing the scripting guard above. A swap needs the target's keys for
	// the buffer, so it has to leave a target that cannot give a copy of them, and the buffered curve it matched,
	// as they are.
	AddExpectedMessagePlain(TEXT("Failed to swap buffered curve, curve model did not provide a copy."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	CurveEditor->ApplyBufferedCurves(CurveEditor->GetSelectionFromTreeAndKeys(), /*bInSwapBufferCurves*/ true);
	TestEqual(TEXT("A swap leaves a target that cannot give a copy unchanged"), RichCurveE.Eval(0.25f), 9.f);

	bool bBufferHasNullEntry = false;
	for (const TUniquePtr<IBufferedCurveModel>& BufferedCurve : BufferedCurves)
	{
		bBufferHasNullEntry |= !BufferedCurve.IsValid();
	}

	TestFalse(TEXT("A rejected swap-back leaves the matched buffer slot intact"), bBufferHasNullEntry);

	// Writing channel data requires a writable owner: lock the Level Sequence's movie scene and confirm both Apply
	// and Swap raise instead of reaching FCurveEditor::ApplyBufferedCurves. The curve borrows CurveB's name to match
	// its buffered slot, so a write that got through would change it.
	FRichCurve RichCurveF;
	const FKeyHandle KeyF0 = RichCurveF.AddKey(0.5f, 13.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelF = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveF, Sequence);
	ModelF->SetShortDisplayName(FText::FromString(TEXT("CurveB")));
	ModelF->SetChannelName(TEXT("CurveF"));
	const FCurveModelID CurveIDF = CurveEditor->AddCurve(MoveTemp(ModelF));

	Selection.Clear();
	Selection.Add(CurveIDF, ECurvePointType::Key, { KeyF0 });
	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	MovieScene->SetReadOnly(true);
	AddExpectedErrorPlain(TEXT("The owning movie scene is read-only"), EAutomationExpectedErrorFlags::Contains, 2);
	CurveEditorObject->ApplyBufferedCurves();
	CurveEditorObject->SwapBufferedCurves();
	MovieScene->SetReadOnly(false);
	TestEqual(TEXT("A rejected write leaves the target curve unchanged"), RichCurveF.Eval(0.5f), 13.f);

	// A curve whose model is itself read-only while its owner is writable. FCurveEditor::ApplyBufferedCurves leaves such
	// a curve as it is and does not list it as applied, so Apply raises before reaching it and names the reason.
	static_cast<FRichCurveEditorModelRaw*>(CurveEditor->FindCurve(CurveIDF))->SetIsReadOnly(true);
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves cannot write to 'CurveB', which is read-only"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("A read-only curve is left unchanged"), RichCurveF.Eval(0.5f), 13.f);

	// The interactive Swap command has no read-only check of its own. FCurveEditor::ApplyBufferedCurves has to leave a
	// read-only curve as it is and keep the buffered curve it matched, rather than replace that with the curve's keys.
	// The curve borrows CurveB's name to match its buffered slot. It is passed in directly, as a tree selection would
	// give it, since FCurveEditorSelection::Add takes no keys of a read-only curve.
	FRichCurve RichCurveN;
	RichCurveN.AddKey(0.5f, 77.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelN = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveN, Sequence);
	ModelN->SetShortDisplayName(FText::FromString(TEXT("CurveB")));
	ModelN->SetChannelName(TEXT("CurveN"));
	ModelN->SetIsReadOnly(true);
	const FCurveModelID CurveIDN = CurveEditor->AddCurve(MoveTemp(ModelN));

	CurveEditor->ApplyBufferedCurves({ CurveIDN }, /*bInSwapBufferCurves*/ true);
	TestEqual(TEXT("A swap leaves a read-only curve unchanged"), RichCurveN.Eval(0.5f), 77.f);
	double BufferedValueB = 0.0;
	for (const TUniquePtr<IBufferedCurveModel>& BufferedCurve : BufferedCurves)
	{
		if (BufferedCurve.IsValid() && BufferedCurve->GetLongDisplayName() == TEXT("CurveB"))
		{
			BufferedCurve->Evaluate(0.5, BufferedValueB);
		}
	}

	TestEqual(TEXT("A swap onto a read-only curve keeps the buffered curve it matched"), BufferedValueB, 3.0);

	// Two curves sharing one intent, matched to the same single buffered slot. Verifies the swap applies the
	// original buffered value to both rather than one target's pre-swap value leaking onto the other, which
	// FCurveEditor::ApplyBufferedCurves used to do by re-fetching the mutated slot mid-loop.
	FRichCurve RichCurveG;
	const FKeyHandle KeyG0 = RichCurveG.AddKey(0.5f, 31.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelG = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveG, Sequence);
	ModelG->SetShortDisplayName(FText::FromString(TEXT("CurveA")));
	ModelG->SetChannelName(TEXT("CurveG"));
	const FCurveModelID CurveIDG = CurveEditor->AddCurve(MoveTemp(ModelG));

	FRichCurve RichCurveH;
	const FKeyHandle KeyH0 = RichCurveH.AddKey(0.5f, 41.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelH = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveH, Sequence);
	ModelH->SetShortDisplayName(FText::FromString(TEXT("CurveA")));
	ModelH->SetChannelName(TEXT("CurveH"));
	const FCurveModelID CurveIDH = CurveEditor->AddCurve(MoveTemp(ModelH));

	Selection.Clear();
	Selection.Add(CurveIDG, ECurvePointType::Key, { KeyG0 });
	Selection.Add(CurveIDH, ECurvePointType::Key, { KeyH0 });
	AddExpectedMessagePlain(TEXT("Multiple selected curves matched the same buffered curve"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();
	TestEqual(TEXT("Both same-intent targets receive the original buffered value, not each other's"), RichCurveG.Eval(0.5f), 21.f);
	TestEqual(TEXT("Both same-intent targets receive the original buffered value, not each other's"), RichCurveH.Eval(0.5f), 21.f);

	// The slot both targets matched keeps the keys of one of them, and which one is not defined
	const double BufferedValueAAfterSwap = EvaluateBufferedCurve(TEXT("CurveA"), 0.5);
	TestTrue(TEXT("The slot two same-intent targets matched keeps one target's swapped-out value"), BufferedValueAAfterSwap == 31.0 || BufferedValueAAfterSwap == 41.0);

	// G and H are still selected and share the name "CurveA". FCurveEditor::AddBufferedCurves keeps one buffered curve
	// per name, so buffering both would keep only one of them while still reporting success. BufferCurves raises instead.
	AddExpectedErrorPlain(TEXT("BufferCurves cannot buffer several selected curves named 'CurveA'"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->BufferCurves();
	TestEqual(TEXT("A rejected buffer of same-named curves leaves the buffered curve as it was"), EvaluateBufferedCurve(TEXT("CurveA"), 0.5), BufferedValueAAfterSwap);

	// A curve buffered under its own distinct name, then selected alongside two unrelated curves with their own
	// distinct names that match nothing in the buffer. ProcessBufferedCurves still reports overall success (it matched
	// at least one), so FCurveEditor::ApplyBufferedCurves returns true even though two of the three selected curves
	// were skipped. Only a GUI notification reports that, which scripting can't see, so the scripted call raises.
	FRichCurve RichCurveI;
	const FKeyHandle KeyI0 = RichCurveI.AddKey(0.5f, 51.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelI = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveI, Sequence);
	ModelI->SetShortDisplayName(FText::FromString(TEXT("CurveI")));
	const FCurveModelID CurveIDI = CurveEditor->AddCurve(MoveTemp(ModelI));

	Selection.Clear();
	Selection.Add(CurveIDI, ECurvePointType::Key, { KeyI0 });
	CurveEditorObject->BufferCurves();
	TestEqual(TEXT("Buffering the third distinctly-named curve adds a third slot"), CurveEditorObject->GetNumBufferedCurves(), 3);

	RichCurveI.UpdateOrAddKey(0.5f, 99.f);

	FRichCurve RichCurveJ;
	const FKeyHandle KeyJ0 = RichCurveJ.AddKey(0.5f, 61.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelJ = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveJ, Sequence);
	ModelJ->SetShortDisplayName(FText::FromString(TEXT("CurveJ")));
	const FCurveModelID CurveIDJ = CurveEditor->AddCurve(MoveTemp(ModelJ));

	FRichCurve RichCurveK;
	const FKeyHandle KeyK0 = RichCurveK.AddKey(0.5f, 71.f);
	TUniquePtr<FRichCurveEditorModelRaw> ModelK = MakeUnique<FRichCurveEditorModelRaw>(&RichCurveK, Sequence);
	ModelK->SetShortDisplayName(FText::FromString(TEXT("CurveK")));
	const FCurveModelID CurveIDK = CurveEditor->AddCurve(MoveTemp(ModelK));

	Selection.Clear();
	Selection.Add(CurveIDI, ECurvePointType::Key, { KeyI0 });
	Selection.Add(CurveIDJ, ECurvePointType::Key, { KeyJ0 });
	Selection.Add(CurveIDK, ECurvePointType::Key, { KeyK0 });
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves matched only 1 of 3 selected curves, leaving 'CurveJ', 'CurveK' unmatched"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("The one matched curve still receives its buffered value despite the overall raise"), RichCurveI.Eval(0.5f), 51.f);

	// An unbufferable curve with no owning object, as an event channel curve is. The bufferability check runs before
	// the owner check, so each call must report that the curve does not support buffering rather than that a curve
	// owner is required.
	FRichCurve RichCurveL;
	const FKeyHandle KeyL0 = RichCurveL.AddKey(0.5f, 81.f);
	TUniquePtr<FUnbufferableCurveModel> ModelL = MakeUnique<FUnbufferableCurveModel>(&RichCurveL, nullptr);
	ModelL->SetShortDisplayName(FText::FromString(TEXT("CurveL")));
	const FCurveModelID CurveIDL = CurveEditor->AddCurve(MoveTemp(ModelL));

	Selection.Clear();
	Selection.Add(CurveIDL, ECurvePointType::Key, { KeyL0 });
	AddExpectedErrorPlain(TEXT("BufferCurves cannot buffer 'CurveL', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->BufferCurves();

	// ApplyBufferedCurves and SwapBufferedCurves order the same two checks in their own shared copy
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves cannot write to 'CurveL', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves cannot write to 'CurveL', which does not support buffering"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();

	// A curve whose keys live in an owner that is not a section and is first modified after the keys were replaced, as
	// the owner of a relative time warp channel is when an apply grows its section's start. Undo restores each object
	// to its first capture in the transaction, so the owner has to be captured before the apply or undo brings back the
	// emptied curve. The curve borrows CurveI's name to match its buffered slot.
	UCurveFloat* const CurveAsset = NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transactional);
	const FKeyHandle KeyM0 = CurveAsset->FloatCurve.AddKey(0.5f, 91.f);
	TUniquePtr<FLateModifyCurveModel> ModelM = MakeUnique<FLateModifyCurveModel>(&CurveAsset->FloatCurve, CurveAsset);
	ModelM->SetShortDisplayName(FText::FromString(TEXT("CurveI")));
	ModelM->SetChannelName(TEXT("CurveM"));
	const FCurveModelID CurveIDM = CurveEditor->AddCurve(MoveTemp(ModelM));

	Selection.Clear();
	Selection.Add(CurveIDM, ECurvePointType::Key, { KeyM0 });
	const int32 NumTransactions = PrivateTransactionBuffer.GetNumTransactions();
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("Apply writes the buffered value into the owner-held curve"), CurveAsset->FloatCurve.Eval(0.5f), 51.f);

	// The undo below takes the newest transaction in the test's own buffer, so the apply has to be the one added since
	TestEqual(TEXT("The apply is the newest transaction"), PrivateTransactionBuffer.GetNumTransactions(), NumTransactions + 1);
	TestTrue(TEXT("The apply can be undone"), PrivateTransactionBuffer.UndoNewest());
	TestEqual(TEXT("Undo restores the keys of a curve whose owner is first modified after they were replaced"), CurveAsset->FloatCurve.Eval(0.5f), 91.f);

	// An apply that puts keys at other times leaves a curve with no selected keys. The curve still counts as selected,
	// as it does for the interactive commands, so a swap straight after needs no new selection.
	CurveEditorObject->EmptySelection();
	const FKeyHandle KeyI1 = RichCurveI.FindKey(0.5f);
	RichCurveI.SetKeyTime(KeyI1, 0.75f);
	Selection.Add(CurveIDI, ECurvePointType::Key, { KeyI1 });
	CurveEditorObject->ApplyBufferedCurves();
	TestEqual(TEXT("An apply that moves every selected key leaves no key selected"), Selection.Count(), 0);
	RichCurveI.UpdateOrAddKey(0.5f, 99.f);
	CurveEditorObject->SwapBufferedCurves();
	TestEqual(TEXT("A swap straight after that apply still reaches the curve"), RichCurveI.Eval(0.5f), 51.f);

	// FCurveEditorSelection::Clear() does nothing to a selection whose curves all hold no keys, so EmptySelection takes
	// them out
	Selection.Clear();
	TestTrue(TEXT("The curve is still in the key selection"), Selection.FindForCurve(CurveIDI) != nullptr);
	CurveEditorObject->EmptySelection();
	TestEqual(TEXT("EmptySelection takes out a curve with no selected keys"), CurveEditor->GetSelectionFromTreeAndKeys().Num(), 0);

	CurveEditor->RemoveCurve(CurveIDA);
	CurveEditor->RemoveCurve(CurveIDB);
	CurveEditor->RemoveCurve(CurveIDC);
	CurveEditor->RemoveCurve(CurveIDD);
	CurveEditor->RemoveCurve(CurveIDE);
	CurveEditor->RemoveCurve(CurveIDF);
	CurveEditor->RemoveCurve(CurveIDG);
	CurveEditor->RemoveCurve(CurveIDH);
	CurveEditor->RemoveCurve(CurveIDI);
	CurveEditor->RemoveCurve(CurveIDJ);
	CurveEditor->RemoveCurve(CurveIDK);
	CurveEditor->RemoveCurve(CurveIDL);
	CurveEditor->RemoveCurve(CurveIDM);
	CurveEditor->RemoveCurve(CurveIDN);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorTreeTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.Tree",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorTreeTest::RunTest(const FString& Parameters)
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
	const FSequencerChannelProxy NoChannel;
	AddExpectedErrorPlain(TEXT("ExpandAllNodes requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ExpandAllNodes();
	AddExpectedErrorPlain(TEXT("CollapseAllNodes requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->CollapseAllNodes();
	AddExpectedErrorPlain(TEXT("SortAllNodes requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SortAllNodes();
	AddExpectedErrorPlain(TEXT("PinCurve requires the Curve Editor to be open"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->PinCurve(NoChannel, true);

	CurveEditorObject->OpenCurveEditor();
	if (!TestTrue(TEXT("Curve Editor opens"), CurveEditorObject->IsCurveEditorOpen()))
	{
		return false;
	}

	// The tree view expands and collapses its rows when the tree broadcasts these
	const TSharedPtr<FCurveEditor> CurveEditor = CurveEditorObject->GetCurveEditor();
	FCurveEditorTree* const Tree = CurveEditor->GetTree();
	int32 ExpandCount = 0;
	int32 CollapseCount = 0;
	const FDelegateHandle ExpandHandle = Tree->GetOnExpandAllNodes().AddLambda([&ExpandCount]() { ++ExpandCount; });
	const FDelegateHandle CollapseHandle = Tree->GetOnCollapseAllNodes().AddLambda([&CollapseCount]() { ++CollapseCount; });
	CurveEditorObject->ExpandAllNodes();
	CurveEditorObject->CollapseAllNodes();
	CurveEditorObject->SortAllNodes();
	Tree->GetOnExpandAllNodes().Remove(ExpandHandle);
	Tree->GetOnCollapseAllNodes().Remove(CollapseHandle);
	TestEqual(TEXT("ExpandAllNodes expands the tree"), ExpandCount, 1);
	TestEqual(TEXT("CollapseAllNodes collapses the tree"), CollapseCount, 1);

	AddExpectedErrorPlain(TEXT("PinCurve found no Curve Editor tree item for channel"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->PinCurve(NoChannel, true);
	TestFalse(TEXT("A channel with no curve is not pinned"), CurveEditorObject->IsCurvePinned(NoChannel));
	TestEqual(TEXT("Nothing is pinned at first"), CurveEditorObject->GetPinnedChannels().Num(), 0);

	// A pinned curve that does not come from a Sequencer section is not a channel
	FRichCurve RichCurve;
	RichCurve.AddKey(0.5f, 1.f);
	const FCurveModelID CurveID = CurveEditor->AddCurve(MakeUnique<FRichCurveEditorModelRaw>(&RichCurve, Fixture.Sequence.Get()));
	CurveEditor->PinCurve(CurveID);
	TestEqual(TEXT("A pinned curve without a section lists no channel"), CurveEditorObject->GetPinnedChannels().Num(), 0);
	CurveEditor->UnpinCurve(CurveID);
	CurveEditor->RemoveCurve(CurveID);

	// A time warp curve's owning object is its getter, outered to the sequence rather than its section
	UMovieScene* const MovieScene = Fixture.Sequence->GetMovieScene();
	UMovieSceneFloatTrack* const FloatTrack = MovieScene->AddTrack<UMovieSceneFloatTrack>();
	UMovieSceneSection* const Section = FloatTrack->CreateNewSection();
	FloatTrack->AddSection(*Section);
	TUniquePtr<FSectionOuterCurveModel> SectionOuterModel = MakeUnique<FSectionOuterCurveModel>(&RichCurve, Fixture.Sequence.Get(), Section);
	SectionOuterModel->SetChannelName(TEXT("TimeWarp"));
	const FCurveModelID SectionOuterCurveID = CurveEditor->AddCurve(MoveTemp(SectionOuterModel));
	CurveEditor->PinCurve(SectionOuterCurveID);
	const TArray<FSequencerChannelProxy> PinnedChannels = CurveEditorObject->GetPinnedChannels();
	if (TestEqual(TEXT("A pinned curve with an outer section lists one channel"), PinnedChannels.Num(), 1))
	{
		TestTrue(TEXT("The listed channel is the curve's section and name"), PinnedChannels[0].Section == Section && PinnedChannels[0].ChannelName == FName(TEXT("TimeWarp")));
		TestTrue(TEXT("IsCurvePinned agrees with GetPinnedChannels"), CurveEditorObject->IsCurvePinned(PinnedChannels[0]));
	}
	CurveEditor->UnpinCurve(SectionOuterCurveID);
	CurveEditor->RemoveCurve(SectionOuterCurveID);
	MovieScene->RemoveTrack(*FloatTrack);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorKeyInterpolationTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.KeyInterpolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorKeyInterpolationTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code.
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);

	// A transaction the editor has open would take what the fixture below records, and would stop recording once the
	// test's own buffer took GUndo
	if (!TestFalse(TEXT("The editor has no transaction open"), GEditor->Trans->IsActive()))
	{
		return false;
	}

	ULevelSequenceEditorSubsystem* const Subsystem = GEditor->GetEditorSubsystem<ULevelSequenceEditorSubsystem>();
	const FOpenCurveEditorSequence Fixture;
	USequencerCurveEditorObject* const CurveEditorObject = Fixture.CurveEditorObject.Get();
	TestNotNull(TEXT("The Level Sequence Editor subsystem exists"), Subsystem);
	TestNotNull(TEXT("Sequence opens with a Curve Editor"), CurveEditorObject);
	if (!Subsystem || !CurveEditorObject)
	{
		return false;
	}

	// The key changes leave transactions that hold this test's curve and sequence. They go into a buffer of the test's
	// own, so the editor's undo and redo history is never touched.
	FScopedPrivateTransactionBuffer PrivateTransactionBuffer;

	CurveEditorObject->OpenCurveEditor();
	const TSharedPtr<FCurveEditor> CurveEditor = CurveEditorObject->GetCurveEditor();
	if (!TestTrue(TEXT("Curve Editor opens"), CurveEditorObject->IsCurveEditorOpen()) || !CurveEditor.IsValid())
	{
		return false;
	}

	// A curve of the test's own, removed again before the local FRichCurve dies. Its keys are made cubic, since a new
	// key is linear and a call that wrongly set Linear on it would not show.
	FRichCurve RichCurve;
	const FKeyHandle FirstKey = RichCurve.AddKey(0.5f, 1.f);
	const FKeyHandle MiddleKey = RichCurve.AddKey(1.0f, 2.f);
	const FKeyHandle LastKey = RichCurve.AddKey(1.5f, 3.f);
	for (const FKeyHandle Key : { FirstKey, MiddleKey, LastKey })
	{
		RichCurve.SetKeyInterpMode(Key, RCIM_Cubic);
	}
	const FCurveModelID CurveID = CurveEditor->AddCurve(MakeUnique<FRichCurveEditorModelRaw>(&RichCurve, Fixture.Sequence.Get()));

	// With no key selected in the Curve Editor or Sequencer, each call raises and changes no key, where the Curve
	// Editor's own commands would change every curve
	CurveEditor->GetSelection().Clear();
	const TArray<FRichCurveKey> KeysBefore = RichCurve.GetConstRefOfKeys();
	AddExpectedErrorPlain(TEXT("SetSelectedKeysInterpolation requires selected keys in the Curve Editor or Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	Subsystem->SetSelectedKeysInterpolation(EMovieSceneKeyInterpolation::Linear);
	TestTrue(TEXT("SetSelectedKeysInterpolation with nothing selected changes no key"), RichCurve.GetConstRefOfKeys() == KeysBefore);
	AddExpectedErrorPlain(TEXT("SetSelectedKeysTangentWeighted requires selected keys in the Curve Editor or Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	Subsystem->SetSelectedKeysTangentWeighted(true);
	TestTrue(TEXT("SetSelectedKeysTangentWeighted with nothing selected changes no key"), RichCurve.GetConstRefOfKeys() == KeysBefore);
	AddExpectedErrorPlain(TEXT("FlattenSelectedKeyTangents requires selected keys in the Curve Editor or Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	Subsystem->FlattenSelectedKeyTangents();
	TestTrue(TEXT("FlattenSelectedKeyTangents with nothing selected changes no key"), RichCurve.GetConstRefOfKeys() == KeysBefore);

	CurveEditor->GetSelection().Add(CurveID, ECurvePointType::Key, MiddleKey);
	Subsystem->SetSelectedKeysInterpolation(EMovieSceneKeyInterpolation::Linear);
	TestTrue(TEXT("Linear makes the selected key linear"), RichCurve.GetKeyRef(MiddleKey).InterpMode == RCIM_Linear);
	TestTrue(TEXT("Linear leaves the other keys cubic"),
		RichCurve.GetKeyRef(FirstKey).InterpMode == RCIM_Cubic && RichCurve.GetKeyRef(LastKey).InterpMode == RCIM_Cubic);

	Subsystem->SetSelectedKeysInterpolation(EMovieSceneKeyInterpolation::Auto);
	TestTrue(TEXT("Auto makes the selected key cubic with Auto tangents"),
		RichCurve.GetKeyRef(MiddleKey).InterpMode == RCIM_Cubic && RichCurve.GetKeyRef(MiddleKey).TangentMode == RCTM_Auto);

	Subsystem->SetSelectedKeysTangentWeighted(true);
	TestTrue(TEXT("Weighting on weights the selected key"), RichCurve.GetKeyRef(MiddleKey).TangentWeightMode != RCTWM_WeightedNone);
	TestTrue(TEXT("Weighting on leaves the other keys unweighted"),
		RichCurve.GetKeyRef(FirstKey).TangentWeightMode == RCTWM_WeightedNone && RichCurve.GetKeyRef(LastKey).TangentWeightMode == RCTWM_WeightedNone);

	// Auto again gives the key the slope of this rising curve, so flattening has a tangent to zero
	Subsystem->SetSelectedKeysInterpolation(EMovieSceneKeyInterpolation::Auto);
	TestFalse(TEXT("The Auto key has a sloped tangent before flattening"), FMath::IsNearlyZero(RichCurve.GetKeyRef(MiddleKey).LeaveTangent));
	Subsystem->FlattenSelectedKeyTangents();
	TestEqual(TEXT("Flatten zeroes the arrive tangent"), RichCurve.GetKeyRef(MiddleKey).ArriveTangent, 0.f);
	TestEqual(TEXT("Flatten zeroes the leave tangent"), RichCurve.GetKeyRef(MiddleKey).LeaveTangent, 0.f);

	CurveEditor->GetSelection().Clear();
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
	AddExpectedErrorPlain(TEXT("BufferCurves requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->BufferCurves();
	AddExpectedErrorPlain(TEXT("ApplyBufferedCurves requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ApplyBufferedCurves();
	AddExpectedErrorPlain(TEXT("SwapBufferedCurves requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SwapBufferedCurves();
	AddExpectedErrorPlain(TEXT("GetNumBufferedCurves requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->GetNumBufferedCurves();
	const FSequencerChannelProxy NoChannel;
	AddExpectedErrorPlain(TEXT("PinCurve requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->PinCurve(NoChannel, true);
	AddExpectedErrorPlain(TEXT("IsCurvePinned requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->IsCurvePinned(NoChannel);
	AddExpectedErrorPlain(TEXT("GetPinnedChannels requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->GetPinnedChannels();
	AddExpectedErrorPlain(TEXT("ExpandAllNodes requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->ExpandAllNodes();
	AddExpectedErrorPlain(TEXT("CollapseAllNodes requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->CollapseAllNodes();
	AddExpectedErrorPlain(TEXT("SortAllNodes requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	CurveEditorObject->SortAllNodes();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorKeyInterpolationNoSequencerTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.KeyInterpolationNoSequencer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorKeyInterpolationNoSequencerTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code.
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);

	ULevelSequenceEditorSubsystem* const Subsystem = GEditor->GetEditorSubsystem<ULevelSequenceEditorSubsystem>();
	TestNotNull(TEXT("The Level Sequence Editor subsystem exists"), Subsystem);
	if (!Subsystem)
	{
		return false;
	}

	// Opening a sequence closes any other Level Sequence editor, and closing it leaves no Sequencer active
	{
		const FOpenCurveEditorSequence Fixture;
		if (!TestNotNull(TEXT("Sequence opens with a Curve Editor"), Fixture.CurveEditorObject.Get()))
		{
			return false;
		}
	}

	AddExpectedErrorPlain(TEXT("SetSelectedKeysInterpolation requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	Subsystem->SetSelectedKeysInterpolation(EMovieSceneKeyInterpolation::Linear);
	AddExpectedErrorPlain(TEXT("SetSelectedKeysTangentWeighted requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	Subsystem->SetSelectedKeysTangentWeighted(true);
	AddExpectedErrorPlain(TEXT("FlattenSelectedKeyTangents requires an active Sequencer"), EAutomationExpectedErrorFlags::Contains, 1);
	Subsystem->FlattenSelectedKeyTangents();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelSequenceEditorCurveEditorBufferedCurvesMenuCountTest,
	"Sequencer.LevelSequenceEditor.CurveEditor.BufferedCurvesMenuCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelSequenceEditorCurveEditorBufferedCurvesMenuCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelSequenceEditor::Tests;

	// A transaction the editor has open would stop recording once the private transaction buffer below took GUndo
	if (!TestFalse(TEXT("The editor has no transaction open"), GEditor->Trans->IsActive()))
	{
		return false;
	}

	// The menu and the command only need the Curve Editor model, so this does not open a Sequencer or a panel
	const TSharedRef<FCurveEditor> CurveEditor = MakeShared<FCurveEditor>();
	CurveEditor->InitCurveEditor(FCurveEditorInitParams());
	if (!TestEqual(TEXT("A new Curve Editor has no buffered curves"), CurveEditor->GetNumBufferedCurves(), 0))
	{
		return false;
	}

	// Curves of the test's own, removed again before the local FRichCurves die
	FRichCurve LocationX;
	LocationX.AddKey(0.f, 0.f);
	LocationX.AddKey(1.f, 100.f);
	LocationX.AddKey(2.f, 0.f);
	FRichCurve LocationY;
	LocationY.AddKey(0.f, 50.f);
	LocationY.AddKey(2.f, 50.f);
	FRichCurve LocationZ;
	LocationZ.AddKey(0.f, 25.f);
	FRichCurve OtherLocationX;
	OtherLocationX.AddKey(0.f, 75.f);

	UObject* const Owner = GetTransientPackage();
	const FCurveModelID LocationXID = AddNamedCurve(*CurveEditor, LocationX, Owner, TEXT("Cube.Location.X"));
	const FCurveModelID LocationYID = AddNamedCurve(*CurveEditor, LocationY, Owner, TEXT("Cube.Location.Y"));
	const FCurveModelID LocationZID = AddNamedCurve(*CurveEditor, LocationZ, Owner, TEXT("Cube.Location.Z"));
	const FCurveModelID OtherLocationXID = AddNamedCurve(*CurveEditor, OtherLocationX, Owner, TEXT("Cube.Location.X"));

	SelectAllCurveKeys(*CurveEditor, { LocationXID });
	CurveEditor->AddBufferedCurves(CurveEditor->GetSelectionFromTreeAndKeys());
	TestEqual(TEXT("One curve is buffered"), CurveEditor->GetNumBufferedCurves(), 1);

	// Same name: matched by intent
	TestEqual(TEXT("The menu counts the buffered curve for a target of the same name"), GetNumBufferedCurvesToApplyToSelection(*CurveEditor), 1);

	// Intent 1-to-many: both targets reuse the one buffered curve
	SelectAllCurveKeys(*CurveEditor, { LocationXID, OtherLocationXID });
	TestEqual(TEXT("The menu counts one buffered curve applied to two targets of the same name"), GetNumBufferedCurvesToApplyToSelection(*CurveEditor), 1);

	// The applies below record their transactions here rather than in the editor's undo history
	FScopedPrivateTransactionBuffer PrivateTransactionBuffer;

	// No intent match and more targets than buffered curves: the command applies nothing
	SelectAllCurveKeys(*CurveEditor, { LocationYID, LocationZID });
	TestEqual(TEXT("The menu counts no buffered curve when nothing can be matched"), GetNumBufferedCurvesToApplyToSelection(*CurveEditor), 0);
	TestFalse(TEXT("Nothing is applied when nothing can be matched"), CurveEditor->ApplyBufferedCurves(CurveEditor->GetSelectionFromTreeAndKeys(), false));

	// Different name, one target: the 1:1 fallback applies the buffered curve. This is the case the old name-only count
	// got wrong (it counted 0).
	SelectAllCurveKeys(*CurveEditor, { LocationYID });
	TestEqual(TEXT("The menu counts the buffered curve the 1:1 fallback applies"), GetNumBufferedCurvesToApplyToSelection(*CurveEditor), 1);
	TSet<FCurveModelID> CurvesApplied;
	TestTrue(TEXT("The buffered curve is applied to a target of a different name"), CurveEditor->ApplyBufferedCurves(CurveEditor->GetSelectionFromTreeAndKeys(), false, &CurvesApplied));
	TestEqual(TEXT("The apply changes the one selected curve"), CurvesApplied.Num(), 1);
	if (TestEqual(TEXT("The target takes the buffered curve's keys"), LocationY.GetNumKeys(), 3))
	{
		TestEqual(TEXT("The target's middle key takes the buffered value"), LocationY.Eval(1.f), 100.f);
	}
	if (TestEqual(TEXT("The apply is one undo step"), PrivateTransactionBuffer.GetNumTransactions(), 1))
	{
		TestTrue(TEXT("The apply can be undone"), PrivateTransactionBuffer.UndoNewest());
		TestEqual(TEXT("Undo restores the target's keys"), LocationY.GetNumKeys(), 2);
		TestEqual(TEXT("Undo restores the target's values"), LocationY.Eval(1.f), 50.f);
	}

	CurveEditor->GetSelection().Clear();
	CurveEditor->RemoveCurve(LocationXID);
	CurveEditor->RemoveCurve(LocationYID);
	CurveEditor->RemoveCurve(LocationZID);
	CurveEditor->RemoveCurve(OtherLocationXID);

	return true;
}

#endif
