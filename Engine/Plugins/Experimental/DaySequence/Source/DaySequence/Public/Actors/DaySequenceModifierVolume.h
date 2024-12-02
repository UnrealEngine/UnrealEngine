// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "DaySequenceModifierVolume.generated.h"

class ADaySequenceActor;
class APawn;

class UBoxComponent;
class UDaySequenceModifierComponent;

UCLASS(Blueprintable)
class DAYSEQUENCE_API ADaySequenceModifierVolume : public AActor
{
	GENERATED_BODY()

public:
	ADaySequenceModifierVolume(const FObjectInitializer& Init);

	UFUNCTION(BlueprintImplementableEvent)
	void OnDaySequenceActorBound(ADaySequenceActor* InActor);
	
protected:
	//~ Begin AActor interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnConstruction(const FTransform& Transform) override;
	//~ End AActor interface
	
	/** Primary initialization entry point to clarify initialization control flow and to consolidate editor and runtime initialization. */
	void Initialize();
	void Deinitialize();
	
	/** Wrapper for SetupDaySequenceSubsystemCallbacks and BindToDaySequenceActor. */
	void DaySequenceActorSetup();

	/** Registers a callback that calls BindToDaySequenceActor when the world's current Day Sequence Actor changes. */
	void SetupDaySequenceSubsystemCallbacks();

	/** Binds all modifier components to the world's current Day Sequence Actor. */
	void BindToDaySequenceActor();
	
	/** Initializes a modifier component for this player controller. Will create an additional component if necessary. */
	void CreatePlayer(APlayerController* InPC);
	
protected:
	UPROPERTY(VisibleAnywhere, Category = "Day Sequence", BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UDaySequenceModifierComponent> DaySequenceModifier;

	UPROPERTY(VisibleAnywhere, Category = "Day Sequence", BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UBoxComponent> DefaultBox;
	
	UPROPERTY(Transient, DuplicateTransient)
    TObjectPtr<ADaySequenceActor> DaySequenceActor;
	
	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<APlayerController> CachedPlayerController;
	
	FDelegateHandle ReplayScrubbedHandle;

private:
	bool IsSplitscreenSupported() const;
	
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Day Sequence", DisplayName = "Enable Experimental Splitscreen Support")
	bool bEnableSplitscreenSupport;

	/** Transient modifier components associated with additional local players (primarily for split screen support) */
	UPROPERTY(Transient, DuplicateTransient)
	TMap<TObjectPtr<APlayerController>, TObjectPtr<UDaySequenceModifierComponent>> AdditionalPlayers;

	FDelegateHandle ActorSpawnedHandle;
};
