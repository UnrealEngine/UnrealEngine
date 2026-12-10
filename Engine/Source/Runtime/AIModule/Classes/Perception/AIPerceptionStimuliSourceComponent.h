// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Templates/SubclassOf.h"
#include "Components/ActorComponent.h"
#include "Perception/AISense.h"

#include "AIPerceptionStimuliSourceComponent.generated.h"

/** Gives owning actor a way to auto-register as perception system's sense stimuli source */
UCLASS(ClassGroup = AI, HideCategories = (Activation, Collision), meta = (BlueprintSpawnableComponent), config = Game, MinimalAPI)
class UAIPerceptionStimuliSourceComponent : public UActorComponent
{
	GENERATED_BODY()

protected:
	UPROPERTY(EditAnywhere, Category = "AI Perception", BlueprintReadOnly, config)
	uint32 bAutoRegisterAsSource : 1;

	uint32 bSuccessfullyRegistered : 1;

	UPROPERTY(EditAnywhere, Category = "AI Perception", BlueprintReadOnly)
	TArray<TSubclassOf<UAISense> > RegisterAsSourceForSenses;

	AIMODULE_API virtual void OnRegister() override;
public:

	AIMODULE_API UAIPerceptionStimuliSourceComponent(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	AIMODULE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

	/** Registers owning actor as source of stimuli for senses specified in RegisterAsSourceForSenses. 
	 *	Note that you don't have to do it if bAutoRegisterAsSource == true */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void RegisterWithPerceptionSystem();

	/** Registers owning actor as source for specified sense class */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void RegisterForSense(TSubclassOf<UAISense> SenseClass);

	/**
	 * Unregister owning actor from being a source of sense stimuli.
	 * Covers only the senses in RegisterAsSourceForSenses, and only once this component has registered the owner.
	 * UnregisterFromSense covers every other registration.
	 * Like UnregisterFromSense, has no effect on event-driven senses such as Hearing, Damage or Touch.
	 */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void UnregisterFromPerceptionSystem();

	/**
	 * Unregisters owning actor from sources list of a specified sense class.
	 * Removes the owner's existing registration however it was made, a sense's pawn auto-registration included,
	 * so adding this component at runtime unregisters an actor that never had one.
	 * Only senses that override UAISense::UnregisterSource consult source registration; of the engine senses that is Sight alone.
	 * Event-driven senses such as Hearing, Damage and Touch deliver every reported event regardless of its Instigator's registration,
	 * so the only way to keep an actor out of them is to not report events for it.
	 */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void UnregisterFromSense(TSubclassOf<UAISense> SenseClass);
};
