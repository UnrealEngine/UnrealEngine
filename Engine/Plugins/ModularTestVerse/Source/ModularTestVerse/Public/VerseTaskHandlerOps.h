// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "E2E/MTFActorHandle.h"
#include "MTFVerseTaskOps.h"

#include "VerseTaskHandlerOps.generated.h"

namespace verse
{
	class verse_task_handler;
}

// Drives a verse_task_handler subclass server-side by name, generically for any spawned actor.
UCLASS(MinimalAPI, Abstract)
class UMTFVerseTaskHandlerOps : public UMTFVerseTaskOps
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "MTF|VerseTask")
	MODULARTESTVERSE_API bool StartVerseTaskOnActor(const FActorHandle& Handle, FName TaskName);

protected:
	MODULARTESTVERSE_API virtual bool DispatchStart(UObject* Component, FName TaskName, FVerseTask& OutTask) override;
	MODULARTESTVERSE_API virtual FMTFVerseTaskResult MarshalResult(const FVerseTask& Task, FName TaskName) override;

private:
	bool StartVerseTaskOnActor_Impl(const FActorHandle& Handle, FName TaskName);

	TWeakObjectPtr<verse::verse_task_handler> CurrentHandler;
};
