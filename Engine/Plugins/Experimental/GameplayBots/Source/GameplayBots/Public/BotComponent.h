// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotTypes.h"
#include "Components/ActorComponent.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectKey.h"
#include "BotComponent.generated.h"

class AAIController;
class AController;
class APawn;
class UBotBehavior;
class UBotConfiguration;
class UBotDecisionPolicy;
class UBotFeature;
class UBotGameAdapter;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnBotBehaviorEnded, UBotComponent*, Bot, const FBotBehaviorResult&, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnBotContextChanged, UBotComponent*, Bot, UObject*, NewContext);

/**
 * Makes any controller a bot: follows the configuration of its current context and runs its behaviors.
 * Runs its own copy of every feature on the game adapter (movement, combat, ...) and lets each release what a behavior left running.
 * A manually driven bot runs no behaviors: tools and tests command its features directly.
 */
UCLASS(ClassGroup = AI, meta = (BlueprintSpawnableComponent))
class GAMEPLAYBOTS_API UBotComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bots", meta = (ClampMin = "0.05"))
	float ReplanInterval = 0.5f;

	/** Wait after a behavior fails before it may start again; doubles with each failure in a row, up to MaxFailureBackoffSeconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bots", meta = (ClampMin = "0"))
	float FailureBackoffSeconds = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bots", meta = (ClampMin = "0"))
	float MaxFailureBackoffSeconds = 8.f;

	UPROPERTY(BlueprintAssignable, Category = "Bots")
	FOnBotBehaviorEnded OnBehaviorEnded;

	UPROPERTY(BlueprintAssignable, Category = "Bots")
	FOnBotContextChanged OnContextChanged;

	UBotComponent();

	/** bInAdopted: the controller existed before (a player taken over, an NPC); it is given back rather than removed. */
	void InitializeBot(int32 InBotIndex, bool bInAdopted = false);

	/** Seamless travel: drops everything owned by the old world; the bot waits until RejoinWorld. */
	void PrepareForTravel();

	/** After seamless travel: resolves the new world's configuration and resumes. */
	void RejoinWorld();

	UFUNCTION(BlueprintPure, Category = "Bots")
	bool IsAdopted() const { return bAdopted; }

	UFUNCTION(BlueprintPure, Category = "Bots")
	int32 GetBotIndex() const { return BotIndex; }

	UFUNCTION(BlueprintPure, Category = "Bots")
	AController* GetController() const;

	UFUNCTION(BlueprintPure, Category = "Bots")
	AAIController* GetAIController() const;

	UFUNCTION(BlueprintPure, Category = "Bots")
	APawn* GetPawn() const;

	UFUNCTION(BlueprintPure, Category = "Bots")
	UObject* GetContext() const { return Context; }

	UFUNCTION(BlueprintPure, Category = "Bots")
	UBotGameAdapter* GetGameAdapter() const { return GameAdapter; }

	UFUNCTION(BlueprintPure, Category = "Bots")
	UBotConfiguration* GetActiveConfiguration() const { return ActiveConfiguration; }

	UFUNCTION(BlueprintPure, Category = "Bots")
	UBotBehavior* GetCurrentBehavior() const { return CurrentBehavior; }

	/** This bot's copy of the configuration's decision policy. */
	UFUNCTION(BlueprintPure, Category = "Bots")
	UBotDecisionPolicy* GetDecisionPolicy() const { return DecisionPolicy; }

	/** World time the behavior last started on this bot; -1 if never. */
	UFUNCTION(BlueprintPure, Category = "Bots")
	double GetLastStartTime(const UBotBehavior* Behavior) const;

	UFUNCTION(BlueprintPure, Category = "Bots")
	const TArray<FBotBehaviorResult>& GetRecentResults() const { return RecentResults; }

	/** This bot's copy of the game adapter's feature of that class; null when the game has none. */
	UFUNCTION(BlueprintPure, Category = "Bots", meta = (DeterminesOutputType = "FeatureClass"))
	UBotFeature* GetFeature(TSubclassOf<UBotFeature> FeatureClass) const;

	template <typename FeatureType>
	FeatureType* FindFeature() const
	{
		return Cast<FeatureType>(GetFeature(FeatureType::StaticClass()));
	}

	/** Re-resolves the configuration and context. A new configuration interrupts the running behavior; a new context of the same configuration doesn't. */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	void RefreshContext();

	/** Ends the running behavior now (a feature that can't go on, a game event); does nothing without one. */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	void EndCurrentBehavior(EBotBehaviorStatus Status, const FString& Reason);

	/**
	 * On: the bot stops its behavior and runs none until switched off; tools and tests command its features (move, aim, fire, ...).
	 * Off: stops what the commands left running and goes back to behaviors. Overrides the configuration's bManualDrive.
	 */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	void SetManualDrive(bool bManual);

	UFUNCTION(BlueprintPure, Category = "Bots")
	bool IsManualDrive() const;

	double GetNow() const;

	FString DescribeState() const;

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void ApplyConfiguration(UBotConfiguration* NewConfiguration, UObject* NewContext);
	void ApplyGameAdapter(UBotGameAdapter* NewAdapter);
	void ShutdownFeatures();
	bool CanAct() const;
	void TickCurrentBehavior(float DeltaTime, double Now);
	void InterruptForHigherPriority(double Now);
	UBotBehavior* PickBehavior(double Now, float MinimumPriorityExclusive);
	bool IsReady(const UBotBehavior* Behavior, double Now) const;
	void StartBehavior(UBotBehavior* Behavior, double Now);
	void ReleaseFeatures();
	void ResetSchedule();
	void ResetFirstPawnRetry();
	void RetryFirstPawn(double Now);
	float GetContextRefreshInterval() const;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBotBehavior>> Behaviors;

	UPROPERTY(Transient)
	TObjectPtr<UBotBehavior> CurrentBehavior;

	UPROPERTY(Transient)
	TObjectPtr<UBotDecisionPolicy> DecisionPolicy;

	UPROPERTY(Transient)
	TObjectPtr<UBotConfiguration> ActiveConfiguration;

	UPROPERTY(Transient)
	TObjectPtr<UObject> Context;

	UPROPERTY(Transient)
	TObjectPtr<UBotGameAdapter> GameAdapter;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBotFeature>> Features;

	UPROPERTY(Transient)
	TArray<FBotBehaviorResult> RecentResults;

	TMap<TObjectKey<UBotBehavior>, double> LastStartTimes;
	TMap<TObjectKey<UBotBehavior>, double> ReadyTimes;
	TSet<TObjectKey<UBotBehavior>> BehaviorsWarnedMissingFeatures;
	TMap<TObjectKey<UBotBehavior>, int32> ConsecutiveFailures;
	TOptional<bool> ManualDriveOverride;
	double CurrentStartTime = 0.0;
	double NextContextRefreshTime = 0.0;
	double NextReplanTime = 0.0;
	double NextFirstPawnRetryTime = 0.0;
	int32 BotIndex = INDEX_NONE;
	int32 FirstPawnRetries = 0;
	bool bCouldAct = false;
	/** Had a pawn since joining or arriving in this map; before that the first pawn is asked for again a few times. */
	bool bHadFirstPawn = false;
	bool bAdopted = false;
	bool bCurrentServicesStarted = false;
	bool bAwaitingWorld = false;
};
