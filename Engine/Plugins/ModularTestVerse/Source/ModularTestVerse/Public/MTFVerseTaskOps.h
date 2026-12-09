// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMCoroutine.h"

#include "E2E/MTFObjectHandle.h"
#include "E2E/MTFOpRegistry.h"

#include "MTFVerseTaskOps.generated.h"

USTRUCT(BlueprintType)
struct FMTFVerseTaskResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTask")
	bool bSuccess = false;

	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTask")
	FString Message;

	// FInstancedStruct opts out of the wire-safety walker via STRUCT_SerializeNative.
	UPROPERTY(BlueprintReadOnly, Category = "MTF|VerseTask")
	FInstancedStruct TypedPayload;
};

// 3-op flow: StartVerseTask -> IsVerseTaskComplete (TickUntil predicate) -> GetVerseTaskResult. Subclasses override DispatchStart + MarshalResult.
UCLASS(MinimalAPI, Abstract)
class UMTFVerseTaskOps : public UMTFServerOpHandler
{
	GENERATED_BODY()

public:
	MODULARTESTVERSE_API virtual void BeginDestroy() override;

	static MODULARTESTVERSE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	UFUNCTION(BlueprintCallable, Category = "MTF|VerseTask")
	MODULARTESTVERSE_API bool StartVerseTask(const FMTFObjectHandle& Component, FName TaskName);

	UFUNCTION(BlueprintCallable, Category = "MTF|VerseTask")
	MODULARTESTVERSE_API bool IsVerseTaskComplete();

	UFUNCTION(BlueprintCallable, Category = "MTF|VerseTask")
	MODULARTESTVERSE_API FMTFVerseTaskResult GetVerseTaskResult();

protected:
	// C++-only override points; Verse/Python/BP op handlers must subclass UMTFServerOpHandler directly.
	virtual bool DispatchStart(UObject* Component, FName TaskName, FVerseTask& OutTask);
	// The handler caches the result until the next task, a matching world cleanup or its destruction. A game feature plugin
	// can unload without a world cleanup, so a TypedPayload must not reference that plugin's content.
	virtual FMTFVerseTaskResult MarshalResult(const FVerseTask& Task, FName TaskName);

private:
	// Terminates the scope through the deferred path instead of letting the last reference drop inside a GC purge.
	void ReleaseContentScope();

	// A finished task's frame still references the objects it ran against, so a handler that outlives the test would keep an
	// unloading plugin's content reachable. Marshal the result once and drop the task.
	void CaptureCompletedResult();

	bool StartVerseTask_Impl(const FMTFObjectHandle& Component, FName TaskName);
	bool IsVerseTaskComplete_Impl();
	FMTFVerseTaskResult GetVerseTaskResult_Impl();

	// Outlives each op so a suspended task's scope is not terminated when StartVerseTask returns.
	TSharedPtr<verse::FContentScope> ContentScope;

	FVerseTask CurrentTask;
	FName CurrentTaskName;
	TOptional<FMTFVerseTaskResult> CompletedResult;
	bool bTaskStarted = false;
};
