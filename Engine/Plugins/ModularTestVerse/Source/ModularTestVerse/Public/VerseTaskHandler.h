// Copyright Epic Games, Inc. All Rights Reserved.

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
};

namespace verse
{
	class verse_task_handler : public AVerseTaskHandler
	{
		VERSE_TASK_HANDLER_DEF();
	};
}
