// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AISystem.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense_Sight.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

/**
 * UE-416661: world cleanup must remove the perception system's end-play binding from every stimuli source.
 *
 * OnEndPlay is a non-transient UPROPERTY, so a binding left on a live actor is written when the actor is saved,
 * and the saved package then references the world's AI system.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUE416661_CleanupUnbindsStimuliSources,
	"System.AI.Perception.UE416661_CleanupUnbindsStimuliSources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUE416661_CleanupUnbindsStimuliSources::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
	if (!TestNotNull(TEXT("Editor world"), World))
	{
		return false;
	}

	if (World->GetAISystem() == nullptr)
	{
		World->CreateAISystem();
	}

	AActor* Actor = nullptr;
	UAISystem* AISystem = Cast<UAISystem>(World->GetAISystem());
	if (TestNotNull(TEXT("World AI system"), AISystem))
	{
		UAIPerceptionSystem* PerceptionSystem = AISystem->GetPerceptionSystem();
		if (TestNotNull(TEXT("Perception system"), PerceptionSystem))
		{
			Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
			if (TestNotNull(TEXT("Spawned actor"), Actor))
			{
				// The next perception tick binds StimuliSourceEndPlayDelegate into Actor->OnEndPlay
				// (UAIPerceptionSystem::PerformSourceRegistration).
				PerceptionSystem->RegisterSourceForSenseClass(UAISense_Sight::StaticClass(), *Actor);
				PerceptionSystem->Tick(0.f);
				TestTrue(TEXT("OnEndPlay is bound after source registration"), Actor->OnEndPlay.IsBound());
			}
		}
	}

	// DestroyWorld runs CleanupWorld(bSessionEnded=true, bCleanupResources=true); a separate CleanupWorld call
	// before it would warn about a double cleanup. No GC runs in between, so Actor is still safe to read.
	World->DestroyWorld(/*bInformEngineOfWorld*/ false);

	if (Actor)
	{
		TestFalse(TEXT("OnEndPlay is unbound after world cleanup"), Actor->OnEndPlay.IsBound());
	}

	return true;
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
