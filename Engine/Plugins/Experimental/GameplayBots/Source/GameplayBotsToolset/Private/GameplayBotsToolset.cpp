// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameplayBotsToolset.h"

#include "Algo/Transform.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "BotCombatFeature.h"
#include "BotComponent.h"
#include "BotGameAdapter.h"
#include "BotMovementFeature.h"
#include "BotNavigationSubsystem.h"
#include "BotsSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayBotsToolset)

DEFINE_LOG_CATEGORY_STATIC(LogGameplayBotsToolset, Log, All);

namespace UE::GameplayBotsToolset
{
	// Raised on the calling script frame, so the registry reports it as the call's error.
	void RaiseToolError(const FString& Message)
	{
		FFrame* const Stack = FFrame::GetThreadLocalTopStackFrame();
		if (!Stack)
		{
			UE_LOGF(LogGameplayBotsToolset, Warning, "%ls", *Message);
			return;
		}
		FBlueprintCoreDelegates::ThrowScriptException(Stack->Object, *Stack, FBlueprintExceptionInfo(EBlueprintExceptionType::UserRaisedError, FText::FromString(Message)));
	}

	static constexpr int32 MaxBotsPerCall = 100;

	bool IsWithinBotLimit(int64 Count)
	{
		if (Count > MaxBotsPerCall)
		{
			RaiseToolError(FString::Printf(TEXT("%lld bots asked; at most %d per call."), Count, MaxBotsPerCall));
			return false;
		}
		return true;
	}

	UBotsSubsystem* RequireServerSubsystem()
	{
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			UWorld* World = WorldContext.World();
			const bool bPlaying = WorldContext.WorldType == EWorldType::PIE || WorldContext.WorldType == EWorldType::Game;
			if (bPlaying && World && World->GetNetMode() != NM_Client)
			{
				if (UBotsSubsystem* Subsystem = World->GetSubsystem<UBotsSubsystem>())
				{
					return Subsystem;
				}
			}
		}
		RaiseToolError(TEXT("No playing server world: start Play In Editor (standalone, listen server or dedicated server) first."));
		return nullptr;
	}

	FGameplayBotsSummary Summarize(const UBotsSubsystem& Subsystem, int32 SpawnedBots)
	{
		FGameplayBotsSummary Summary;
		Summary.World = GetNameSafe(Subsystem.GetWorld());
		Summary.SpawnedBots = SpawnedBots;

		const UBotGameAdapter* Adapter = Subsystem.GetWorldAdapter();
		TMap<int32, FGameplayBotsTeam> Teams;
		const AGameStateBase* GameState = Subsystem.GetWorld()->GetGameState();
		for (APlayerState* Player : GameState ? GameState->PlayerArray : TArray<TObjectPtr<APlayerState>>())
		{
			const int32 Team = Player ? Adapter->GetTeam(Player) : INDEX_NONE;
			if (Team < 0)
			{
				continue;
			}
			FGameplayBotsTeam& Entry = Teams.FindOrAdd(Team);
			Entry.Team = Team;
			++Entry.Players;
			Entry.Bots += Player->IsABot() ? 1 : 0;
		}
		Teams.KeySort(TLess<int32>());
		Teams.GenerateValueArray(Summary.Teams);

		for (const UBotComponent* Bot : Subsystem.GetBots())
		{
			Summary.Bots.Add(Bot->DescribeState());
		}
		const UBotNavigationSubsystem* Navigation = Subsystem.GetWorld()->GetSubsystem<UBotNavigationSubsystem>();
		Summary.Navigation = Navigation ? Navigation->DescribeNavigation() : FString();
		return Summary;
	}

	UBotComponent* RequireBot(const UBotsSubsystem& Subsystem, int32 BotIndex)
	{
		TArray<FString> Indices;
		for (UBotComponent* Bot : Subsystem.GetBots())
		{
			if (Bot->GetBotIndex() == BotIndex)
			{
				return Bot;
			}
			Indices.Add(FString::FromInt(Bot->GetBotIndex()));
		}
		RaiseToolError(FString::Printf(TEXT("No bot %d. Bots: %s."), BotIndex, Indices.IsEmpty() ? TEXT("none") : *FString::Join(Indices, TEXT(", "))));
		return nullptr;
	}

	/** Runs Command on a bot switched to manual drive; Command returns false with an error when the bot can't do it. */
	template <typename FeatureType>
	FGameplayBotsSummary DriveBot(int32 BotIndex, TFunctionRef<bool(UBotComponent&, FeatureType&, FString&)> Command)
	{
		UBotsSubsystem* Subsystem = RequireServerSubsystem();
		UBotComponent* Bot = Subsystem ? RequireBot(*Subsystem, BotIndex) : nullptr;
		if (!Bot)
		{
			return FGameplayBotsSummary();
		}
		FeatureType* Feature = Bot->FindFeature<FeatureType>();
		if (!Feature)
		{
			RaiseToolError(FString::Printf(TEXT("Bot %d has no %s feature in its game or configuration."), BotIndex, *FeatureType::StaticClass()->GetDisplayNameText().ToString()));
			return Summarize(*Subsystem, 0);
		}
		if (!Bot->IsManualDrive())
		{
			Bot->SetManualDrive(true);
		}
		FString Error;
		if (!Command(*Bot, *Feature, Error))
		{
			RaiseToolError(FString::Printf(TEXT("Bot %d: %s"), BotIndex, *Error));
		}
		return Summarize(*Subsystem, 0);
	}
}

FGameplayBotsSummary UGameplayBotsToolset::EnsureTeams(int32 TeamCount, int32 PlayersPerTeam)
{
	using namespace UE::GameplayBotsToolset;
	if (!IsWithinBotLimit(static_cast<int64>(TeamCount) * PlayersPerTeam))
	{
		return FGameplayBotsSummary();
	}
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	return Subsystem ? Summarize(*Subsystem, Subsystem->EnsureTeams(TeamCount, PlayersPerTeam).Num()) : FGameplayBotsSummary();
}

FGameplayBotsSummary UGameplayBotsToolset::SpawnBots(int32 Count, int32 Team, bool bManualDrive)
{
	using namespace UE::GameplayBotsToolset;
	if (!IsWithinBotLimit(Count))
	{
		return FGameplayBotsSummary();
	}
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	if (!Subsystem)
	{
		return FGameplayBotsSummary();
	}
	const TArray<AController*> Spawned = Subsystem->SpawnBots(Count, Team);
	for (const AController* Controller : Spawned)
	{
		UBotComponent* Bot = bManualDrive && Controller ? Controller->FindComponentByClass<UBotComponent>() : nullptr;
		if (Bot)
		{
			Bot->SetManualDrive(true);
		}
	}
	return Summarize(*Subsystem, Spawned.Num());
}

FGameplayBotsSummary UGameplayBotsToolset::RemoveBots()
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	if (!Subsystem)
	{
		return FGameplayBotsSummary();
	}
	Subsystem->RemoveSpawnedBots();
	return Summarize(*Subsystem, 0);
}

FGameplayBotsSummary UGameplayBotsToolset::GetStatus()
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	return Subsystem ? Summarize(*Subsystem, 0) : FGameplayBotsSummary();
}

FGameplayBotsSummary UGameplayBotsToolset::SetManualDrive(int32 Bot, bool bManual)
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	UBotComponent* BotComponent = Subsystem ? RequireBot(*Subsystem, Bot) : nullptr;
	if (!BotComponent)
	{
		return FGameplayBotsSummary();
	}
	BotComponent->SetManualDrive(bManual);
	return Summarize(*Subsystem, 0);
}

FGameplayBotsSummary UGameplayBotsToolset::MoveBotTo(int32 Bot, FVector Location, float AcceptanceRadius)
{
	return UE::GameplayBotsToolset::DriveBot<UBotMovementFeature>(Bot, [&](UBotComponent&, UBotMovementFeature& Movement, FString& OutError)
	{
		if (!Movement.MoveToLocation(Location, AcceptanceRadius))
		{
			OutError = FString::Printf(TEXT("can't move to %s: no path and not allowed to move in a straight line"), *Location.ToCompactString());
			return false;
		}
		return true;
	});
}

FGameplayBotsSummary UGameplayBotsToolset::SetBotMoveInput(int32 Bot, FVector Direction, float Seconds)
{
	return UE::GameplayBotsToolset::DriveBot<UBotMovementFeature>(Bot, [&](UBotComponent&, UBotMovementFeature& Movement, FString&)
	{
		Movement.SetMoveInput(Direction, Seconds);
		return true;
	});
}

FGameplayBotsSummary UGameplayBotsToolset::BotJump(int32 Bot)
{
	return UE::GameplayBotsToolset::DriveBot<UBotMovementFeature>(Bot, [](UBotComponent& BotComponent, UBotMovementFeature& Movement, FString& OutError)
	{
		APawn* Pawn = BotComponent.GetPawn();
		if (!Pawn)
		{
			OutError = TEXT("no pawn to jump with");
			return false;
		}
		Movement.Jump(Pawn);
		return true;
	});
}

FGameplayBotsSummary UGameplayBotsToolset::AimBotAt(int32 Bot, FVector Location)
{
	return UE::GameplayBotsToolset::DriveBot<UBotCombatFeature>(Bot, [&](UBotComponent&, UBotCombatFeature& Combat, FString&)
	{
		Combat.SetAimLocation(Location);
		return true;
	});
}

FGameplayBotsSummary UGameplayBotsToolset::SetBotFiring(int32 Bot, bool bFire)
{
	return UE::GameplayBotsToolset::DriveBot<UBotCombatFeature>(Bot, [bFire](UBotComponent& BotComponent, UBotCombatFeature& Combat, FString& OutError)
	{
		if (!bFire)
		{
			Combat.StopFiring();
			return true;
		}
		if (!BotComponent.GetPawn())
		{
			OutError = TEXT("no pawn to fire with");
			return false;
		}
		Combat.StartFiring();
		return true;
	});
}

FGameplayBotsSummary UGameplayBotsToolset::FireBotShots(int32 Bot, int32 Shots)
{
	return UE::GameplayBotsToolset::DriveBot<UBotCombatFeature>(Bot, [Shots](UBotComponent& BotComponent, UBotCombatFeature& Combat, FString& OutError)
	{
		if (!BotComponent.GetPawn())
		{
			OutError = TEXT("no pawn to fire with");
			return false;
		}
		Combat.FireShots(Shots);
		return true;
	});
}

FGameplayBotsSummary UGameplayBotsToolset::GiveBotItem(int32 Bot, FName Item)
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	UBotComponent* BotComponent = Subsystem ? RequireBot(*Subsystem, Bot) : nullptr;
	if (!BotComponent)
	{
		return FGameplayBotsSummary();
	}

	UBotGameAdapter* Adapter = BotComponent->GetGameAdapter();
	if (!Adapter || !Adapter->GiveItem(BotComponent->GetController(), Item))
	{
		const TArray<FName> Names = Adapter ? Adapter->GetItemNames() : TArray<FName>();
		TArray<FString> NameStrings;
		Algo::Transform(Names, NameStrings, [](const FName& Name) { return Name.ToString(); });
		RaiseToolError(Names.IsEmpty()
			? FString::Printf(TEXT("Bot %d: this game's bot adapter (%s) gives no items."), Bot, *GetNameSafe(Adapter))
			: FString::Printf(TEXT("Bot %d: could not give '%s'. Items: %s."), Bot, *Item.ToString(), *FString::Join(NameStrings, TEXT(", "))));
	}
	return Summarize(*Subsystem, 0);
}

FGameplayBotsSummary UGameplayBotsToolset::StopBot(int32 Bot)
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	UBotComponent* BotComponent = Subsystem ? RequireBot(*Subsystem, Bot) : nullptr;
	if (!BotComponent)
	{
		return FGameplayBotsSummary();
	}
	if (!BotComponent->IsManualDrive())
	{
		BotComponent->SetManualDrive(true);
	}
	if (UBotMovementFeature* Movement = BotComponent->FindFeature<UBotMovementFeature>())
	{
		Movement->StopMovement();
	}
	if (UBotCombatFeature* Combat = BotComponent->FindFeature<UBotCombatFeature>())
	{
		Combat->StopFiring();
		Combat->ClearAimTarget();
	}
	return Summarize(*Subsystem, 0);
}

FGameplayBotsSummary UGameplayBotsToolset::AdoptPlayer(int32 PlayerIndex)
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	if (!Subsystem)
	{
		return FGameplayBotsSummary();
	}

	TArray<APlayerController*> Humans;
	const AGameStateBase* GameState = Subsystem->GetWorld()->GetGameState();
	for (APlayerState* Player : GameState ? GameState->PlayerArray : TArray<TObjectPtr<APlayerState>>())
	{
		APlayerController* PlayerController = Player && !Player->IsABot() ? Player->GetPlayerController() : nullptr;
		if (PlayerController)
		{
			Humans.Add(PlayerController);
		}
	}
	if (!Humans.IsValidIndex(PlayerIndex))
	{
		RaiseToolError(FString::Printf(TEXT("No human player %d; there are %d."), PlayerIndex, Humans.Num()));
		return Summarize(*Subsystem, 0);
	}

	APlayerController* PlayerController = Humans[PlayerIndex];
	UE_CLOGF(!PlayerController->IsLocalController(), LogGameplayBotsToolset, Warning,
		"%ls is a remote client's player: the server can't drive its pawn yet, expect it to stand still", *PlayerController->GetName());
	if (UBotComponent* Bot = Subsystem->AdoptController(PlayerController))
	{
		Bot->SetManualDrive(true);
	}
	return Summarize(*Subsystem, 0);
}

FGameplayBotsSummary UGameplayBotsToolset::ReleasePlayer(int32 Bot)
{
	using namespace UE::GameplayBotsToolset;
	UBotsSubsystem* Subsystem = RequireServerSubsystem();
	UBotComponent* BotComponent = Subsystem ? RequireBot(*Subsystem, Bot) : nullptr;
	if (!BotComponent)
	{
		return FGameplayBotsSummary();
	}
	if (!Subsystem->ReleaseController(BotComponent->GetController()))
	{
		RaiseToolError(FString::Printf(TEXT("Bot %d was spawned, not adopted: remove it with RemoveBots."), Bot));
	}
	return Summarize(*Subsystem, 0);
}
