// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "SceneState.h"
#include "SceneStateEnums.h"
#include "SceneStateEventStream.h"
#include "SceneStateExecutionContext.h"
#include "SceneStateRange.h"
#include "UObject/Object.h"
#include "SceneStateObject.generated.h"

class USceneStateBlueprintableTask;
class USceneStateEventStream;
class USceneStateGeneratedClass;
struct FPropertyBindingDataView;
struct FSceneStateBindingDataHandle;
struct FSceneStateExecutionContext;

namespace UE::SceneState
{
	class FExecutionContextRegistry;
}

/**
 * Object instanced by USceneStateGeneratedClass.
 * Holds the execution context (and instance data) that will be used to run the Scene State the USceneStateGeneratedClass holds.
 * @see USceneStateGeneratedClass
 */
UCLASS(MinimalAPI, Blueprintable)
class USceneStateObject : public UObject
{
	GENERATED_BODY()

	friend USceneStateGeneratedClass;

public:
	SCENESTATE_API USceneStateObject();

	/** Gets the context name of the scene state player */
	SCENESTATE_API FString GetContextName() const;

	/** Gets the context object of the scene state player */
	UFUNCTION(BlueprintCallable, Category="State")
	SCENESTATE_API UObject* GetContextObject() const;

	UFUNCTION(BlueprintPure, Category="Events")
	USceneStateEventStream* GetEventStream() const
	{
		return EventStream;
	}

	/** Returns true if the object has an active root state */
	UFUNCTION(BlueprintPure, Category="State")
	SCENESTATE_API bool IsActive() const;

	/** Called by the scene state player to setup this object and the root execution context */
	void Setup();

	/** Called by the scene state player to start execution of the root state  */
	void Enter();

	/** Called by the scene state player to start ticking the root state */
	void Tick(float InDeltaSeconds);

	/** Called by the scene state player to stop the execution of the root state */
	void Exit();

	UFUNCTION(BlueprintImplementableEvent, DisplayName = "Enter", Category = "State Events")
	void ReceiveEnter();

	UFUNCTION(BlueprintImplementableEvent, DisplayName = "Tick", Category = "State Events")
	void ReceiveTick(float InDeltaSeconds);

	UFUNCTION(BlueprintImplementableEvent, DisplayName = "Exit", Category = "State Events")
	void ReceiveExit();

	TSharedRef<UE::SceneState::FExecutionContextRegistry> GetContextRegistry() const;

	//~ Begin UObject
	SCENESTATE_API virtual UWorld* GetWorld() const override final;
	SCENESTATE_API virtual void BeginDestroy() override;
	//~ End UObject

private:
	/** The class of this scene state object */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient, NonTransactional, meta=(NoBinding))
	TObjectPtr<USceneStateGeneratedClass> GeneratedClass;

	/** Runtime Event System keeping track of Active Events that have been added */
	UPROPERTY(Transient, Instanced, meta=(NoBinding))
	TObjectPtr<USceneStateEventStream> EventStream;

	/** The top-level execution context of the Scene State */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient, NonTransactional, meta=(NoBinding))
	FSceneStateExecutionContext RootExecutionContext;

	/** The registry containing all the execution contexts in this object */
	TSharedPtr<UE::SceneState::FExecutionContextRegistry> ContextRegistry;
};
