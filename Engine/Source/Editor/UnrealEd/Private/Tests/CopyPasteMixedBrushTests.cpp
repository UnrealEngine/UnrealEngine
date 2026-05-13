// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "UnrealEdCopyPasteTestActor.h"

#include "Editor.h"
#include "Engine/Brush.h"
#include "Engine/Selection.h"
#include "Engine/TriggerVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Tests/AutomationEditorCommon.h"

#define LOCTEXT_NAMESPACE "EditorCopyPasteMixedBrushTests"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCopyPasteMixedBrushAndActorTest, "System.Editor.UnrealEd.CopyPaste.MixedBrushAndActor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCopyPasteMixedBrushAndActorTest::RunTest(const FString& Parameters)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("CreateNewMap returned a world"), World))
	{
		return false;
	}

	AUnrealEdCopyPasteTestActor* TestActor = World->SpawnActor<AUnrealEdCopyPasteTestActor>();
	ATriggerVolume* Brush = World->SpawnActor<ATriggerVolume>();

	if (!TestNotNull(TEXT("Spawned non-brush test actor"), TestActor))
	{
		return false;
	}
	if (!TestNotNull(TEXT("Spawned brush"), Brush))
	{
		return false;
	}

	TestActor->TestTag = TEXT("NonBrush");

	GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true, /*WarnAboutManyActors=*/false);
	GEditor->SelectActor(TestActor, /*bInSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);
	GEditor->SelectActor(Brush, /*bInSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);

	FString T3DText;
	GEditor->CopySelectedActorsToClipboard(World, /*bShouldCut=*/false, /*bIsMove=*/false, /*bWarnAboutReferences=*/false, &T3DText);
	if (!TestTrue(TEXT("Copied T3D is non-empty"), !T3DText.IsEmpty()))
	{
		return false;
	}

	GEditor->edactPasteSelected(World, /*bDuplicate=*/false, /*bOffsetLocations=*/false, /*bWarnIfHidden=*/false, &T3DText);

	AUnrealEdCopyPasteTestActor* PastedTestActor = nullptr;
	ATriggerVolume* PastedBrush = nullptr;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Candidate = *It;
		if (Candidate == TestActor || Candidate == Brush)
		{
			continue;
		}

		if (AUnrealEdCopyPasteTestActor* AsTestActor = Cast<AUnrealEdCopyPasteTestActor>(Candidate))
		{
			PastedTestActor = AsTestActor;
		}
		else if (ATriggerVolume* AsBrush = Cast<ATriggerVolume>(Candidate))
		{
			PastedBrush = AsBrush;
		}
	}

	if (!TestNotNull(TEXT("Pasted non-brush actor located"), PastedTestActor))
	{
		return false;
	}
	if (!TestNotNull(TEXT("Pasted brush located"), PastedBrush))
	{
		return false;
	}

	// Non-brush path (Pass 1a create + Pass 1b properties): TestTag must round-trip.
	TestEqual(TEXT("Pasted non-brush retained TestTag"), PastedTestActor->TestTag, FName(TEXT("NonBrush")));

	// Non-brush sub-object: constructor ran on the pasted instance.
	TestNotNull(TEXT("Pasted non-brush has TestComponent"), PastedTestActor->TestComponent.Get());

	// Brush path (legacy single-pass inside Pass 1a, skipped by Pass 1b): brush must still be a brush.
	TestTrue(TEXT("Pasted brush is still an ABrush"), PastedBrush->IsA<ABrush>());

	return true;
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_TESTS
