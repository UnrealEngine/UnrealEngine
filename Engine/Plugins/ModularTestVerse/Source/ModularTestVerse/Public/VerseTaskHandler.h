// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "GameFramework/Actor.h"
#include "VerseInteropTypes.h"
#include "VerseVM/VVMCoroutine.h"

#include "ModularTestVerse.verse_task_handler_base.gen.h"
#include "ModularTestVerse.verse_task_handler.gen.h"

#include "VerseTaskHandler.generated.h"

// Server-side host for a Verse-authored E2E task; a content plugin overrides RunNamedTask, driven server-side by name.
UCLASS(MinimalAPI, Abstract)
class AVerseTaskHandler : public AActor
{
	GENERATED_BODY()

protected:
	// The actor this task operates on, written by MTF (SetActorObjectProperty) before the task starts.
	UPROPERTY(Transient)
	TObjectPtr<AActor> TargetActor;
};

namespace verse
{
	class verse_task_handler : public AVerseTaskHandler
	{
		VERSE_TASK_HANDLER_DEF();

	public:
		// Non-fatal: recorded and readable via GetFailures, RunNamedTask's own return value still decides the task.
		MODULARTESTVERSE_API void AssertTrue(verse::string const& What, bool Condition);

		const TArray<FString>& GetFailures() const { return Failures; }

		// Called once per dispatch, before RunNamedTask, so failures don't carry over between task runs on the same actor.
		void ResetFailures() { Failures.Reset(); }

	private:
		TArray<FString> Failures;
	};
}
