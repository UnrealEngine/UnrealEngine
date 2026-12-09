// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "Sequencer/MovieSceneGameplayCueSections.h"
#include "Sequencer/MovieSceneGameplayCueTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorGameplayCueTrackTest, "System.AbilitySystem.Sequencer.GameplayCueTrack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorGameplayCueTrackTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<ULevelSequence> Sequence(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient));
	Sequence->Initialize();
	UMovieSceneGameplayCueTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneGameplayCueTrack>();
	if (!TestNotNull(TEXT("A Gameplay Cue track can be added"), Track))
	{
		return false;
	}

	// Scripts add sections of a class the track supports (MovieSceneTrackExtensions::AddSectionOfClass), as its add-section menu offers them.
	TestTrue(TEXT("The track supports Range sections"), Track->SupportsType(UMovieSceneGameplayCueSection::StaticClass()));
	TestTrue(TEXT("and Trigger sections"), Track->SupportsType(UMovieSceneGameplayCueTriggerSection::StaticClass()));
	TestFalse(TEXT("but no other section type"), Track->SupportsType(UMovieSceneSection::StaticClass()));

#if WITH_METADATA
	TestTrue(TEXT("Scripts can make the value of a Gameplay Cue key"), FMovieSceneGameplayCueKey::StaticStruct()->HasMetaData(TEXT("PythonType")));
#endif // WITH_METADATA
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
