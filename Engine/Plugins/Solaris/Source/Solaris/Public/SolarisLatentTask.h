// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class FProperty;
class UClass;
class UFunction;
class UObject;
class UWorld;

/**
 * Blueprint latent functions (UFUNCTIONs with `Latent`/`LatentInfo` metadata and an FLatentActionInfo parameter) as
 * Verse `<suspends>` functions on the BPVM backend.
 *
 * A call is a task object that is its own latent callback target. The reflection bridge declares the UFunction
 * `<suspends>` with the world context and latent info parameters hidden (VerseScriptReflection.cpp). The code generator
 * (SolarisCodeGenerator.cpp) makes the task with USolarisCoroutineLibrary::TaskMakeLatent, which makes a ULatentCallTask,
 * gives it the UFunction's parameter block and the name of the world context parameter (metadata the generator can read
 * and cooked builds cannot), and writes the receiver and the Verse-visible inputs into the block; then it runs the
 * standard coroutine tail: call `Update`, record the suspend point, read the results by parameter name
 * (TaskGetLatentResult) on resume. `Update` fills the hidden parameters (the task's content scope's world context into
 * the named parameter; an FLatentActionInfo, found by its struct type, naming the task and its `OnLatentActionCompleted`),
 * invokes the UFunction on the block and suspends if an action was registered. The latent action manager's callback completes the task, which resumes the
 * Verse caller; outputs the action wrote through references are already in the block.
 *
 * The block lives as long as the task object, so an action that still runs after the task was cancelled (its removal is
 * only processed at the manager's next pass) writes into live memory. Freeing the task (cancel, terminate, completion)
 * removes a pending action. The block's object references are reported to GC while the task lives.
 */
namespace Verse::LatentTask
{
	/**
	 * Whether Function is a Blueprint latent function. Keyed on the type of its parameters (one of struct type
	 * FLatentActionInfo), which cooked builds keep, with the `Latent` metadata as confirmation where editor data exists.
	 */
	SOLARIS_API bool IsLatentFunction(const UFunction& Function);

	/** Whether Parameter is Function's FLatentActionInfo parameter. Never true for a non-latent function. */
	SOLARIS_API bool IsLatentInfoParameter(const UFunction& Function, const FProperty& Parameter);

	/** Name of the task's UFunction the latent action manager calls when the action completes (one int32 parameter, the link id). */
	SOLARIS_API extern const FName CompletedFunctionName;
}

#if WITH_VERSE_BPVM
#include "VerseTask.h"

#include "SolarisLatentTask.generated.h"

/**
 * The task of one latent call. TaskMakeLatent makes it (task_group::TaskMake with this class), gives it its function
 * (Initialize) and writes the receiver and the Verse-visible inputs into the parameter block. The block lives as long as
 * the task object and is freed in BeginDestroy; while the task lives its object references are reported to GC.
 */
UCLASS(MinimalAPI, Transient)
class ULatentCallTask : public verse::task
{
	GENERATED_BODY()

public:
	/**
	 * Gives the task the latent function it calls and the name of its world context parameter (None if it has none), and
	 * initializes the parameter block. Once, before Update.
	 */
	SOLARIS_API void Initialize(UFunction& InFunction, FName InWorldContextParameterName);

	/** The receiver of an instance method call. */
	void SetReceiver(UObject* InReceiver) { Receiver = InReceiver; }

	/** The function's parameter named Name in the parameter block, and the parameter. Null if there is none. */
	SOLARIS_API void* FindParameter(FName Name, const FProperty** OutParameter = nullptr) const;

	/** Fills the hidden parameters, calls the function, and returns Suspend (as uint64) if it registered an action. */
	UFUNCTION()
	SOLARIS_API uint64 Update();

	/** What the latent action manager calls when the action completes. */
	UFUNCTION()
	void OnLatentActionCompleted(int32 Linkage);

	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	virtual void BeginDestroy() override;

private:
	friend struct FLatentCallTaskOnFree;

	/** Removes the action if one is pending (cancel, terminate, free). The parameter block stays. */
	void RemovePendingAction();

	TObjectPtr<UFunction> Function;
	/** Function's world context parameter, named by the code generator; None if Function has none. */
	FName WorldContextParameterName;
	TObjectPtr<UObject> Receiver;
	/** Function's parameter block, for the task object's whole life. */
	uint8* Parms = nullptr;
	TWeakObjectPtr<UWorld> World;
	int32 UUID = 0;
	/** Update has called the function. */
	bool bCalled = false;
	/** An action is registered for the call and has not completed. */
	bool bPending = false;
};
#endif // WITH_VERSE_BPVM
