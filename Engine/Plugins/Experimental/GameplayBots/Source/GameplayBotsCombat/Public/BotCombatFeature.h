// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotFeature.h"
#include "BotCombatFeature.generated.h"

class APawn;
class UBotComponent;

/**
 * Aims and fires for the bot, and tells friend from foe. Owns the aim and fire channels: both stop whenever a behavior ends.
 * The game overrides AreHostile, StartFire and StopFire with its own rules and weapons.
 */
UCLASS(Blueprintable, meta = (DisplayName = "Combat"))
class GAMEPLAYBOTSCOMBAT_API UBotCombatFeature : public UBotFeature
{
	GENERATED_BODY()

public:
	/**
	 * Above 0: while firing, the trigger is released and pressed again at this interval, for semi-automatic weapons that fire once
	 * per press. 0 holds it down (automatic weapons).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Combat", meta = (ClampMin = "0"))
	float RefireIntervalSeconds = 0.f;

	/** The bot's combat feature; null when its game has none. */
	static UBotCombatFeature* Get(const UBotComponent* Bot);

	UFUNCTION(BlueprintCallable, Category = "Bots|Combat")
	void SetAimTarget(AActor* Target);

	/** Aims at a point rather than an actor (manual drive, scripted tests); SetAimTarget and ClearAimTarget replace it. */
	UFUNCTION(BlueprintCallable, Category = "Bots|Combat")
	void SetAimLocation(const FVector& Location);

	UFUNCTION(BlueprintCallable, Category = "Bots|Combat")
	void ClearAimTarget();

	UFUNCTION(BlueprintPure, Category = "Bots|Combat")
	AActor* GetAimTarget() const { return AimTarget; }

	/** Starts the game's fire once per pawn; StopFiring ends it. */
	UFUNCTION(BlueprintCallable, Category = "Bots|Combat")
	void StartFiring();

	UFUNCTION(BlueprintCallable, Category = "Bots|Combat")
	void StopFiring();

	/** Presses the trigger Count times (manual drive, scripted tests), at RefireIntervalSeconds or a default pace, then stops. */
	UFUNCTION(BlueprintCallable, Category = "Bots|Combat")
	void FireShots(int32 Count);

	UFUNCTION(BlueprintPure, Category = "Bots|Combat")
	bool IsFiring() const { return FiringPawn != nullptr; }

	/** Living, hostile and in sight of the bot's pawn. */
	UFUNCTION(BlueprintPure, Category = "Bots|Combat")
	bool IsVisibleEnemy(APawn* Candidate) const;

	/** Default: different teams per the game adapter, else IGenericTeamAgentInterface attitude, else every other pawn is hostile. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	bool AreHostile(APawn* Observer, APawn* Other) const;

	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Actions")
	void StartFire(APawn* Pawn);

	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Actions")
	void StopFire(APawn* Pawn);

	virtual void TickFeature_Implementation(UBotComponent* Bot, float DeltaSeconds) override;
	virtual void ReleaseFeature_Implementation(UBotComponent* Bot) override;
	virtual void ShutdownFeature_Implementation(UBotComponent* Bot) override;
	virtual FString DescribeState() const override;

private:
	void UpdateAimForPlayerController() const;
	float GetRefireInterval() const;
	void TickRefire();

	UPROPERTY(Transient)
	TObjectPtr<AActor> AimTarget;

	UPROPERTY(Transient)
	TObjectPtr<APawn> FiringPawn;

	TOptional<FVector> AimLocation;
	double NextTriggerToggleTime = 0.0;
	int32 ShotsLeft = 0;
	bool bTriggerHeld = false;
};
