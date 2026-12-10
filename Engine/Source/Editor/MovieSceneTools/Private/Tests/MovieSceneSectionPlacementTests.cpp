// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Internationalization/Text.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "Sound/SoundWave.h"
#include "Tracks/MovieSceneAudioTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneSectionPlacementUndoTest,
	"Sequencer.SectionPlacement.UndoRestoresShiftedRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneSectionPlacementUndoTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("Editor"), GEditor))
	{
		return false;
	}

	// A project's track class filter must not make track creation fail underneath the test.
	const UMovieScene::FIsTrackClassAllowedEvent PreviousClassFilter = UMovieScene::IsTrackClassAllowedEvent;
	UMovieScene::IsTrackClassAllowedEvent.BindLambda([](UClass*)
	{
		return true;
	});
	ON_SCOPE_EXIT
	{
		UMovieScene::IsTrackClassAllowedEvent = PreviousClassFilter;
	};

	TStrongObjectPtr<ULevelSequence> Sequence(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transactional));
	Sequence->Initialize();
	TStrongObjectPtr<USoundWave> Wave(NewObject<USoundWave>(GetTransientPackage(), NAME_None, RF_Transient));
	Wave->Duration = 2.0f;

	UMovieSceneAudioTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneAudioTrack>();
	const UMovieSceneSection* First = Track->AddNewSoundOnRow(Wave.Get(), 0, INDEX_NONE);
	const UMovieSceneSection* Second = Track->AddNewSoundOnRow(Wave.Get(), 0, INDEX_NONE);
	if (!TestNotNull(TEXT("First"), First) || !TestNotNull(TEXT("Second"), Second))
	{
		return false;
	}

	// Adding onto an occupied row pushes the sections on it and below down a row.
	GEditor->BeginTransaction(FText::FromString(TEXT("Add Sound")));
	Track->Modify();
	Track->AddNewSoundOnRow(Wave.Get(), 0, 0);
	GEditor->EndTransaction();
	TestEqual(TEXT("First pushed down"), First->GetRowIndex(), 1);
	TestEqual(TEXT("Second pushed down"), Second->GetRowIndex(), 2);

	if (!TestTrue(TEXT("Undo"), GEditor->UndoTransaction()))
	{
		return false;
	}
	TestEqual(TEXT("Added section removed"), Track->GetAllSections().Num(), 2);
	TestEqual(TEXT("First back on its row"), First->GetRowIndex(), 0);
	TestEqual(TEXT("Second back on its row"), Second->GetRowIndex(), 1);
	return true;
}

#endif
