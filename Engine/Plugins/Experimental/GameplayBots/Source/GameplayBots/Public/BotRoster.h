// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/GameInstanceSubsystem.h"
#include "BotRoster.generated.h"

USTRUCT(BlueprintType)
struct FBotRosterEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Bots")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "Bots")
	int32 Team = INDEX_NONE;
};

/** The server's bots, kept across map changes so they rejoin the next map on the same teams. */
UCLASS()
class GAMEPLAYBOTS_API UBotRoster : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Bots")
	const TArray<FBotRosterEntry>& GetEntries() const { return Entries; }

	void SetEntries(TArray<FBotRosterEntry> InEntries) { Entries = MoveTemp(InEntries); }

	UFUNCTION(BlueprintCallable, Category = "Bots")
	void Clear() { Entries.Reset(); }

private:
	UPROPERTY(Transient)
	TArray<FBotRosterEntry> Entries;
};
