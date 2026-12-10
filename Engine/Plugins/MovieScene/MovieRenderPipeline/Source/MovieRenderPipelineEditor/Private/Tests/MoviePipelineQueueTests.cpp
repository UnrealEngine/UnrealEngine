// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieGraphEditorTestUtilities.h"

#include "MoviePipelineQueue.h"
#include "Widgets/MoviePipelineQueuePanelUtils.h"
#include "Widgets/SMoviePipelineJobNameBox.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "IDetailsView.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UObject/Package.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::MovieGraph::Private::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoviePipelineQueueJobIndexTest, "VirtualProduction.MoviePipelineQueue.JobIndexTest", (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter));
	bool FMoviePipelineQueueJobIndexTest::RunTest(const FString& Parameters)
	{
		SetupTest(this);

		UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage());
		UMoviePipelineQueue* OtherQueue = NewObject<UMoviePipelineQueue>(GetTransientPackage());

		UMoviePipelineExecutorJob* JobA = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		UMoviePipelineExecutorJob* JobB = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		UMoviePipelineExecutorJob* JobC = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		UMoviePipelineExecutorJob* OtherQueueJob = OtherQueue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());

		using FJobs = TArray<UMoviePipelineExecutorJob*>;

		TestEqual(TEXT("GetJobIndex returns the first job's index"), Queue->GetJobIndex(JobA), 0);
		TestEqual(TEXT("GetJobIndex returns the last job's index"), Queue->GetJobIndex(JobC), 2);

		// Index is an insertion point in the job list from before the move
		Queue->SetJobIndex(JobA, 2);
		TestTrue(TEXT("Moving a job forward places it before the job at Index"), Queue->GetJobs() == FJobs{ JobB, JobA, JobC });
		TestEqual(TEXT("GetJobIndex reflects the move"), Queue->GetJobIndex(JobA), 1);

		Queue->SetJobIndex(JobB, Queue->GetJobs().Num());
		TestTrue(TEXT("Index GetJobs().Num() moves the job to the end"), Queue->GetJobs() == FJobs{ JobA, JobC, JobB });

		Queue->SetJobIndex(JobB, 0);
		TestTrue(TEXT("Moving a job back places it at Index"), Queue->GetJobs() == FJobs{ JobB, JobA, JobC });

		// Invalid input changes nothing. Outside of a script call RaiseScriptError is a no-op, so only the outcome is checked here.
		TestEqual(TEXT("GetJobIndex of a null job is INDEX_NONE"), Queue->GetJobIndex(nullptr), static_cast<int32>(INDEX_NONE));
		TestEqual(TEXT("GetJobIndex of a job in another queue is INDEX_NONE"), Queue->GetJobIndex(OtherQueueJob), static_cast<int32>(INDEX_NONE));

		Queue->SetJobIndex(nullptr, 0);
		Queue->SetJobIndex(OtherQueueJob, 0);
		Queue->SetJobIndex(JobA, -1);
		Queue->SetJobIndex(JobA, Queue->GetJobs().Num() + 1);
		TestTrue(TEXT("SetJobIndex with invalid input leaves the queue alone"), Queue->GetJobs() == FJobs{ JobB, JobA, JobC });
		TestTrue(TEXT("SetJobIndex with invalid input leaves the other queue alone"), OtherQueue->GetJobs() == FJobs{ OtherQueueJob });

		return true;
	}

	namespace JobNameTestUtils
	{
		/** Undo history length, excluding undone (redo) entries that the next transaction discards. */
		int32 GetNumUndoableTransactions()
		{
			return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
		}

		/** Depth-first search of a widget hierarchy for the first widget of the given Slate type. */
		TSharedPtr<SWidget> FindWidgetOfType(const TSharedRef<SWidget>& InRoot, const FName InType)
		{
			if (InRoot->GetType() == InType)
			{
				return InRoot;
			}

			FChildren* Children = InRoot->GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				if (TSharedPtr<SWidget> Found = FindWidgetOfType(Children->GetChildAt(Index), InType))
				{
					return Found;
				}
			}

			return nullptr;
		}

		/**
		 * Widgets cache bound attributes and refresh them during the Slate prepass, which tests don't get from a frame tick. Two passes let a
		 * switcher prepass the child it just switched to.
		 */
		void RefreshWidget(const TSharedRef<SWidget>& InWidget)
		{
			InWidget->SlatePrepass(1.f);
			InWidget->SlatePrepass(1.f);
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoviePipelineQueueJobDisplayNameTest, "VirtualProduction.MoviePipelineQueue.JobName.DisplayName", (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter));
	bool FMoviePipelineQueueJobDisplayNameTest::RunTest(const FString& Parameters)
	{
		using namespace UE::MovieRenderPipelineEditor::Private;

		SetupTest(this);

		UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage());
		UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());

		TestEqual(TEXT("A job with no name and no sequence displays None"), GetJobDisplayName(Job).ToString(), FString(TEXT("None")));

		Job->Sequence = FSoftObjectPath(TEXT("/Game/Cinematics/MySequence.MySequence"));
		TestEqual(TEXT("A job with no name displays its sequence's asset name"), GetJobDisplayName(Job).ToString(), FString(TEXT("MySequence")));

		Job->JobName = TEXT("Hero Shot");
		TestEqual(TEXT("A job with a name displays its name"), GetJobDisplayName(Job).ToString(), FString(TEXT("Hero Shot")));
		TestTrue(TEXT("A null job displays nothing"), GetJobDisplayName(nullptr).IsEmpty());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoviePipelineQueueVerifyJobNameTest, "VirtualProduction.MoviePipelineQueue.JobName.Verify", (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter));
	bool FMoviePipelineQueueVerifyJobNameTest::RunTest(const FString& Parameters)
	{
		using namespace UE::MovieRenderPipelineEditor::Private;

		SetupTest(this);

		FText ErrorMessage;
		TestFalse(TEXT("An empty name is rejected"), VerifyJobName(FText::GetEmpty(), ErrorMessage));
		TestFalse(TEXT("The empty-name rejection has a message"), ErrorMessage.IsEmpty());

		ErrorMessage = FText::GetEmpty();
		TestFalse(TEXT("A whitespace-only name is rejected"), VerifyJobName(FText::FromString(TEXT(" \t ")), ErrorMessage));
		TestFalse(TEXT("The whitespace rejection has a message"), ErrorMessage.IsEmpty());

		ErrorMessage = FText::GetEmpty();
		TestFalse(TEXT("A name longer than the limit is rejected"), VerifyJobName(FText::FromString(FString::ChrN(MaxJobNameLength + 1, TEXT('a'))), ErrorMessage));
		TestFalse(TEXT("The too-long rejection has a message"), ErrorMessage.IsEmpty());

		TestTrue(TEXT("A name at the limit is accepted, ignoring surrounding whitespace"),
			VerifyJobName(FText::FromString(TEXT("  ") + FString::ChrN(MaxJobNameLength, TEXT('a')) + TEXT("  ")), ErrorMessage));
		TestTrue(TEXT("None is accepted"), VerifyJobName(FText::FromString(TEXT("None")), ErrorMessage));
		TestTrue(TEXT("A normal name is accepted"), VerifyJobName(FText::FromString(TEXT("Shot 010 - Final")), ErrorMessage));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoviePipelineQueueRenameJobTest, "VirtualProduction.MoviePipelineQueue.JobName.RenameJob", (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter));
	bool FMoviePipelineQueueRenameJobTest::RunTest(const FString& Parameters)
	{
		using namespace UE::MovieRenderPipelineEditor::Private;
		using namespace JobNameTestUtils;

		SetupTest(this);

		if (!TestNotNull(TEXT("The editor transaction buffer exists"), GEditor ? GEditor->Trans.Get() : nullptr))
		{
			return false;
		}

		UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage());
		UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		Job->Sequence = FSoftObjectPath(TEXT("/Game/Cinematics/MySequence.MySequence"));

		// The fallback name is what the UI shows for an unnamed job, so committing it unedited must not write JobName
		const int32 NumTransactionsBeforeNoOps = GetNumUndoableTransactions();
		TestFalse(TEXT("Committing the fallback name of an unnamed job does nothing"), RenameJob(Job, FText::FromString(TEXT("MySequence"))));
		TestTrue(TEXT("Committing the fallback name leaves JobName empty"), Job->JobName.IsEmpty());
		TestFalse(TEXT("An empty name is refused"), RenameJob(Job, FText::GetEmpty()));
		TestFalse(TEXT("A whitespace-only name is refused"), RenameJob(Job, FText::FromString(TEXT("   "))));
		TestFalse(TEXT("A too-long name is refused"), RenameJob(Job, FText::FromString(FString::ChrN(MaxJobNameLength + 1, TEXT('a')))));
		TestFalse(TEXT("A null job is refused"), RenameJob(nullptr, FText::FromString(TEXT("Name"))));
		TestTrue(TEXT("Refused renames leave JobName empty"), Job->JobName.IsEmpty());
		TestEqual(TEXT("Refused renames record no undo entries"), GetNumUndoableTransactions(), NumTransactionsBeforeNoOps);

		TestTrue(TEXT("A new name is applied"), RenameJob(Job, FText::FromString(TEXT("  First Name  "))));
		TestEqual(TEXT("The new name is trimmed"), Job->JobName, FString(TEXT("First Name")));
		TestEqual(TEXT("A rename records one undo entry"), GetNumUndoableTransactions(), NumTransactionsBeforeNoOps + 1);
		TestEqual(TEXT("The undo entry is labelled Rename Job"), GEditor->Trans->GetUndoContext().Title.ToString(), FString(TEXT("Rename Job")));

		TestFalse(TEXT("Committing the current name does nothing"), RenameJob(Job, FText::FromString(TEXT("First Name "))));
		TestEqual(TEXT("Committing the current name records no undo entry"), GetNumUndoableTransactions(), NumTransactionsBeforeNoOps + 1);

		TestTrue(TEXT("A case-only change is applied"), RenameJob(Job, FText::FromString(TEXT("first name"))));
		TestEqual(TEXT("The case-only change is stored"), Job->JobName, FString(TEXT("first name")));

		TestTrue(TEXT("The case-only change can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the previous name"), Job->JobName, FString(TEXT("First Name")));
		TestTrue(TEXT("The first rename can be undone"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the empty name, so the sequence name shows again"), Job->JobName.IsEmpty());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoviePipelineQueueJobNameBoxTest, "VirtualProduction.MoviePipelineQueue.JobName.JobNameBox", (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter));
	bool FMoviePipelineQueueJobNameBoxTest::RunTest(const FString& Parameters)
	{
		using namespace UE::MovieRenderPipelineEditor::Private;
		using namespace JobNameTestUtils;

		SetupTest(this);

		UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage());
		UMoviePipelineExecutorJob* JobA = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		UMoviePipelineExecutorJob* JobB = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		JobA->JobName = TEXT("Job A");
		JobB->JobName = TEXT("Job B");

		UMoviePipelineExecutorShot* ShotA = NewObject<UMoviePipelineExecutorShot>(JobA);
		ShotA->OuterName = TEXT("Outer");
		ShotA->InnerName = TEXT("Inner");
		UMoviePipelineExecutorShot* ShotB = NewObject<UMoviePipelineExecutorShot>(JobA);

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ObjectsUseNameArea;
		const TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
		DetailsView->SetObjects(TArray<UObject*>{ JobA });

		const TSharedRef<SMoviePipelineJobNameBox> NameBox = SNew(SMoviePipelineJobNameBox).DetailsView(DetailsView);
		RefreshWidget(NameBox);

		const TSharedPtr<SEditableTextBox> TextBox = StaticCastSharedPtr<SEditableTextBox>(FindWidgetOfType(NameBox, FName("SEditableTextBox")));
		const TSharedPtr<SWidgetSwitcher> Switcher = StaticCastSharedPtr<SWidgetSwitcher>(FindWidgetOfType(NameBox, FName("SWidgetSwitcher")));
		if (!TestTrue(TEXT("The name box has a text box and a switcher"), TextBox.IsValid() && Switcher.IsValid()))
		{
			return false;
		}

		TestTrue(TEXT("The name box is visible for a single job"), NameBox->GetVisibility().IsVisible());
		TestEqual(TEXT("A single job shows the text box"), Switcher->GetActiveWidgetIndex(), 0);
		TestEqual(TEXT("The text box shows the job's name"), TextBox->GetText().ToString(), FString(TEXT("Job A")));
		TestFalse(TEXT("The text box is editable while nothing renders"), TextBox->IsReadOnly());

		JobA->JobName.Empty();
		RefreshWidget(NameBox);
		TestEqual(TEXT("The box follows the job, showing the fallback name"), TextBox->GetText().ToString(), FString(TEXT("None")));

		// Regression: when the bound text changes during the Slate prepass, SEditableTextBox broadcasts a text change, and with
		// OnVerifyTextChanged bound it verified the text and called SetError. The default popup error then opened or closed a menu mid-prepass
		// and crashed the editor. A name that changes underneath the box (undo, scripts) must not be verified or touch the error state, and
		// errors must be reported inline.
		TestTrue(TEXT("The text box reports errors inline rather than in a popup"), FindWidgetOfType(NameBox, FName("SErrorText")).IsValid());

		JobA->JobName = TEXT("   ");
		RefreshWidget(NameBox);
		TestEqual(TEXT("The box shows a whitespace-only name set by a script"), TextBox->GetText().ToString(), FString(TEXT("   ")));
		TestFalse(TEXT("A whitespace-only name set by a script shows no error"), TextBox->HasError());

		JobA->JobName = FString::ChrN(MaxJobNameLength + 45, TEXT('a'));
		RefreshWidget(NameBox);
		TestFalse(TEXT("A too-long name set by a script shows no error"), TextBox->HasError());

		JobA->JobName = TEXT("Job A");
		RefreshWidget(NameBox);
		TestFalse(TEXT("Restoring a valid name (like an undo) shows no error"), TextBox->HasError());

		// An error the user left showing, followed by a name change underneath the box: the prepass refresh must leave the error alone
		TextBox->SetError(FText::FromString(TEXT("Simulated user error")));
		JobA->JobName = FString::ChrN(MaxJobNameLength + 45, TEXT('b'));
		RefreshWidget(NameBox);
		TestEqual(TEXT("A name change underneath the box updates its text"), TextBox->GetText().ToString().Len(), MaxJobNameLength + 45);
		TestTrue(TEXT("A name change underneath the box leaves the existing error state alone"), TextBox->HasError());
		TextBox->SetError(FText::GetEmpty());
		JobA->JobName = TEXT("Job A");
		RefreshWidget(NameBox);
		TestFalse(TEXT("The cleared error stays cleared"), TextBox->HasError());

		JobA->JobName.Empty();
		RefreshWidget(NameBox);

		// Several jobs are never renamed at once, so no multi-object selection gets the editable box (or any name)
		DetailsView->SetObjects(TArray<UObject*>{ JobA, JobB });
		RefreshWidget(NameBox);
		TestFalse(TEXT("The name box collapses for several jobs"), NameBox->GetVisibility().IsVisible());

		DetailsView->SetObjects(TArray<UObject*>{ ShotA, ShotB });
		RefreshWidget(NameBox);
		TestFalse(TEXT("The name box collapses for several shots"), NameBox->GetVisibility().IsVisible());

		DetailsView->SetObjects(TArray<UObject*>{ JobA, ShotA });
		RefreshWidget(NameBox);
		TestFalse(TEXT("The name box collapses for a mixed job and shot selection"), NameBox->GetVisibility().IsVisible());

		DetailsView->SetObjects(TArray<UObject*>{ Queue });
		RefreshWidget(NameBox);
		TestFalse(TEXT("The name box collapses for objects that are not jobs or shots"), NameBox->GetVisibility().IsVisible());

		DetailsView->SetObjects(TArray<UObject*>{ ShotA });
		RefreshWidget(NameBox);
		const TSharedPtr<SWidget> ShotLabelWidget = Switcher->GetWidget(1);
		TestTrue(TEXT("The name box is visible for a single shot"), NameBox->GetVisibility().IsVisible());
		TestEqual(TEXT("A single shot shows the read-only label"), Switcher->GetActiveWidgetIndex(), 1);
		if (TestTrue(TEXT("The shot label is a text block"), ShotLabelWidget.IsValid() && ShotLabelWidget->GetType() == FName("STextBlock")))
		{
			TestEqual(TEXT("The shot label matches the shot name sink"), StaticCastSharedPtr<STextBlock>(ShotLabelWidget)->GetText().ToString(), FString(TEXT("Outer Inner")));
		}

		// The predicate the graph editor uses to choose between this box and the engine's name area
		TestTrue(TEXT("GetSingleJobOrShot returns a single job"), GetSingleJobOrShot({ JobA }) == JobA);
		TestTrue(TEXT("GetSingleJobOrShot returns a single shot"), GetSingleJobOrShot({ ShotA }) == ShotA);
		TestNull(TEXT("GetSingleJobOrShot rejects several jobs"), GetSingleJobOrShot({ JobA, JobB }));
		TestNull(TEXT("GetSingleJobOrShot rejects a mixed selection"), GetSingleJobOrShot({ JobA, ShotA }));
		TestNull(TEXT("GetSingleJobOrShot rejects other objects"), GetSingleJobOrShot({ Queue }));
		TestNull(TEXT("GetSingleJobOrShot rejects an empty array"), GetSingleJobOrShot({}));

		return true;
	}
}
