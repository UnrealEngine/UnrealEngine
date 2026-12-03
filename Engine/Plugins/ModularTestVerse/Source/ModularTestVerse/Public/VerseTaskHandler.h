// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "GameFramework/Actor.h"
#include "VerseInteropTypes.h"
#include "VerseVM/VVMCoroutine.h"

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
	UCLASS(Abstract, MinimalAPI, Verse)
	class verse_task_handler : public AVerseTaskHandler
	{
		GENERATED_BODY()

	public:
		// Implemented in Verse.  UHT generates the wrapper taking V_EXEC_CONTEXT_PARAM.
		UFUNCTION(Verse = (native_callable, no_rollback))
		TVerseTask<bool> RunNamedTask(verse::string const& TaskName);

		// Non-fatal: recorded and readable via GetFailures, RunNamedTask's own return value still decides the task.
		UFUNCTION(Verse = (verse_callable, no_rollback))
		MODULARTESTVERSE_API void AssertTrue(verse::string const& What, bool Condition);

		const TArray<FString>& GetFailures() const { return Failures; }

		// Called once per dispatch, before RunNamedTask, so failures don't carry over between task runs on the same actor.
		void ResetFailures() { Failures.Reset(); }

	private:
		TArray<FString> Failures;
	};
}
