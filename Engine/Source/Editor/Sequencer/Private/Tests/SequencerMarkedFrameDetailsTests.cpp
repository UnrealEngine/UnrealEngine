// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "ISequencer.h"
#include "ISequencerModule.h"
#include "LevelSequence.h"
#include "Layout/Children.h"
#include "Math/Vector2D.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneMarkedFrame.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Rendering/DrawElements.h"
#include "Sequencer.h"
#include "Styling/WidgetStyle.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SMarkedFrameEdit.h"
#include "Widgets/SWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Sidebar/SMarkedFrameDetails.h"

namespace UE::Sequencer::Tests
{

/** A Sequencer on a transient level sequence with no editor host, closed again on destruction */
struct FMarkedFrameTestSequencer
{
	FMarkedFrameTestSequencer()
	{
		Sequence.Reset(NewObject<ULevelSequence>(GetTransientPackage()));
		Sequence->Initialize();

		FSequencerInitParams InitParams;
		InitParams.RootSequence = Sequence.Get();
		InitParams.PlaybackContext = GEditor->GetEditorWorldContext().World();
		InitParams.ViewParams.UniqueName = TEXT("SequencerMarkedFrameDetailsTest");
		Sequencer = StaticCastSharedRef<FSequencer>(FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer")).CreateSequencer(InitParams));
	}

	~FMarkedFrameTestSequencer()
	{
		Sequencer->Close();
	}

	UMovieScene* GetMovieScene() const
	{
		return Sequence->GetMovieScene();
	}

	TStrongObjectPtr<ULevelSequence> Sequence;
	TSharedPtr<FSequencer> Sequencer;
};

/** The edit dialog's hosted details panel, found by walking its widget tree */
TSharedPtr<SMarkedFrameDetails> FindHostedDetails(const TSharedRef<SWidget>& InWidget)
{
	if (InWidget->GetType() == TEXT("SMarkedFrameDetails"))
	{
		return StaticCastSharedRef<SMarkedFrameDetails>(InWidget);
	}

	FChildren* const Children = InWidget->GetChildren();
	for (int32 ChildIndex = 0; Children && ChildIndex < Children->Num(); ++ChildIndex)
	{
		if (const TSharedPtr<SMarkedFrameDetails> Found = FindHostedDetails(Children->GetChildAt(ChildIndex)))
		{
			return Found;
		}
	}

	return nullptr;
}

/** Test that the dialog hosts a details panel for the expected mark, and whether its frame rows are enabled */
void TestDialogFrameRows(FAutomationTestBase& InTest, const FString& InWhat, const TSharedRef<SMarkedFrameEdit>& InDialog
	, const int32 InExpectedMarkedFrameIndex, const bool bInExpectedEnabled)
{
	const TSharedPtr<SMarkedFrameDetails> Details = FindHostedDetails(InDialog);
	if (!InTest.TestTrue(InWhat + TEXT(": the dialog hosts a details panel"), Details.IsValid()))
	{
		return;
	}

	InTest.TestEqual(InWhat + TEXT(": the panel edits the expected mark"), Details->GetMarkedFrameIndex(), InExpectedMarkedFrameIndex);
	InTest.TestEqual(InWhat, Details->CanEditMarkedFrame(), bInExpectedEnabled);
}

/** Build an add or edit dialog for the given mark, then test whether its frame rows are enabled */
void TestNewDialogFrameRows(FAutomationTestBase& InTest, const FString& InWhat, const TSharedRef<FSequencer>& InSequencer
	, const int32 InMarkedFrameIndex, const bool bInAdding, const bool bInExpectedEnabled)
{
	const TSharedRef<SMarkedFrameEdit> Dialog = SNew(SMarkedFrameEdit, InSequencer)
		.MarkedFrameIndex(InMarkedFrameIndex)
		.IsAdding(bInAdding);

	TestDialogFrameRows(InTest, InWhat, Dialog, InMarkedFrameIndex, bInExpectedEnabled);
}

/** Paint the window once without a renderer, which runs the active timers of the widgets in it */
void PaintWindowOnce(const TSharedRef<SWindow>& InWindow)
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	FSlateWindowElementList DrawElements(InWindow);
	InWindow->SlatePrepass(SlateApplication.GetApplicationScale());
	InWindow->PaintWindow(SlateApplication.GetCurrentTime(), SlateApplication.GetDeltaTime(), DrawElements, FWidgetStyle(), /*bParentEnabled=*/true);
}

} // namespace UE::Sequencer::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSequencerMarkedFrameDetailsLockIgnoredForNewMarkTest
	, "System.Engine.Sequencer.MarkedFrames.Details.LockIgnoredForNewMark"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSequencerMarkedFrameDetailsLockIgnoredForNewMarkTest::RunTest(const FString& InParameters)
{
	using namespace UE::Sequencer;
	using namespace UE::Sequencer::Tests;

	const FMarkedFrameTestSequencer Fixture;
	const TSharedRef<FSequencer> Sequencer = Fixture.Sequencer.ToSharedRef();
	UMovieScene* const MovieScene = Fixture.GetMovieScene();

	const int32 ExistingIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10));
	const int32 NewIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(30));

	TestNewDialogFrameRows(*this, TEXT("Unlocked: the edit dialog's frame rows are enabled")
		, Sequencer, ExistingIndex, /*bInAdding=*/false, /*bInExpectedEnabled=*/true);

	MovieScene->SetMarkedFramesLocked(true);

	const TSharedRef<SMarkedFrameDetails> SidebarDetails = SNew(SMarkedFrameDetails, ExistingIndex, Fixture.Sequencer.ToWeakPtr());
	TestFalse(TEXT("Locked: the sidebar panel's frame rows are disabled"), SidebarDetails->CanEditMarkedFrame());
	TestTrue(TEXT("Locked: the rest of the sidebar panel stays enabled"), SidebarDetails->CanEditMarkedFrameIgnoringLock());

	TestNewDialogFrameRows(*this, TEXT("Locked: the edit dialog's frame rows are disabled for an existing mark")
		, Sequencer, ExistingIndex, /*bInAdding=*/false, /*bInExpectedEnabled=*/false);
	TestNewDialogFrameRows(*this, TEXT("Locked: the add dialog's frame rows are enabled for the mark being created")
		, Sequencer, NewIndex, /*bInAdding=*/true, /*bInExpectedEnabled=*/true);

	MovieScene->SetReadOnly(true);
	TestNewDialogFrameRows(*this, TEXT("Read-only: the add dialog's frame rows are disabled")
		, Sequencer, NewIndex, /*bInAdding=*/true, /*bInExpectedEnabled=*/false);
	MovieScene->SetReadOnly(false);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSequencerMarkedFrameDetailsLockReappliedOnRetargetTest
	, "System.Engine.Sequencer.MarkedFrames.Details.LockReappliedOnRetarget"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSequencerMarkedFrameDetailsLockReappliedOnRetargetTest::RunTest(const FString& InParameters)
{
	using namespace UE::Sequencer;
	using namespace UE::Sequencer::Tests;

	/** Kept alive across the frames the retarget takes */
	struct FRetargetState
	{
		FMarkedFrameTestSequencer Fixture;
		TSharedPtr<SMarkedFrameEdit> AddDialog;
		TSharedPtr<SWindow> Window;
		int32 ExistingIndex = INDEX_NONE;
		int32 FramesWaited = 0;
	};

	const TSharedRef<FRetargetState> State = MakeShared<FRetargetState>();
	const TSharedRef<FSequencer> Sequencer = State->Fixture.Sequencer.ToSharedRef();
	UMovieScene* const MovieScene = State->Fixture.GetMovieScene();

	const TSharedPtr<FSequencerSelection> Selection = Sequencer->GetViewModel()->GetSelection();
	if (!TestTrue(TEXT("The Sequencer has a selection"), Selection.IsValid()))
	{
		return false;
	}

	State->ExistingIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10));
	const int32 NewIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(30));
	MovieScene->SetMarkedFramesLocked(true);

	const TSharedRef<SMarkedFrameEdit> AddDialog = SNew(SMarkedFrameEdit, Sequencer)
		.MarkedFrameIndex(NewIndex)
		.IsAdding(true);
	State->AddDialog = AddDialog;

	// The dialog retargets from an active timer, which only runs when the widget is painted. The window is never
	// added to the application, so the latent command below paints it each frame, after the application tick has
	// flagged the timer pending. With no native window, SWindow's ClientSize argument is never applied, so size it
	// with Resize; a zero-sized window paints nothing.
	const TSharedRef<SWindow> Window = SNew(SWindow)
		[
			AddDialog
		];
	Window->Resize(FVector2f(600.f, 400.f));
	State->Window = Window;

	TestDialogFrameRows(*this, TEXT("Locked: the add dialog's frame rows are enabled for the mark being created")
		, AddDialog, NewIndex, /*bInExpectedEnabled=*/true);

	Selection->MarkedFrames.Select(State->ExistingIndex);

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
		{
			static constexpr int32 MaxFramesToWait = 30;

			PaintWindowOnce(State->Window.ToSharedRef());

			const TSharedPtr<SMarkedFrameDetails> Details = FindHostedDetails(State->AddDialog.ToSharedRef());
			const bool bRetargeted = Details.IsValid() && Details->GetMarkedFrameIndex() == State->ExistingIndex;
			if (!bRetargeted && ++State->FramesWaited < MaxFramesToWait)
			{
				return false;
			}

			TestDialogFrameRows(*this, TEXT("Locked: the dialog retargeted to an existing mark has its frame rows disabled")
				, State->AddDialog.ToSharedRef(), State->ExistingIndex, /*bInExpectedEnabled=*/false);

			if (const TSharedPtr<FSequencerSelection> LatentSelection = State->Fixture.Sequencer->GetViewModel()->GetSelection())
			{
				LatentSelection->MarkedFrames.Empty();
			}

			return true;
		}));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
