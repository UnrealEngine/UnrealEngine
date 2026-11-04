// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotGameAdapter.h"
#include "AIController.h"
#include "BotFeature.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GenericTeamAgentInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotGameAdapter)

namespace GameplayBots
{
	static TArray<TSubclassOf<UBotFeature>>& DefaultFeatureClasses()
	{
		static TArray<TSubclassOf<UBotFeature>> Classes;
		return Classes;
	}
}

UBotGameAdapter::UBotGameAdapter()
{
	BotControllerClass = AAIController::StaticClass();
}

void UBotGameAdapter::RegisterDefaultFeatureClass(TSubclassOf<UBotFeature> FeatureClass)
{
	if (FeatureClass)
	{
		GameplayBots::DefaultFeatureClasses().AddUnique(FeatureClass);
	}
}

const TArray<TSubclassOf<UBotFeature>>& UBotGameAdapter::GetDefaultFeatureClasses()
{
	return GameplayBots::DefaultFeatureClasses();
}

UBotFeature* UBotGameAdapter::GetFeatureTemplate(TSubclassOf<UBotFeature> FeatureClass) const
{
	for (UBotFeature* Feature : Features)
	{
		if (Feature && FeatureClass && Feature->IsA(FeatureClass))
		{
			return Feature;
		}
	}
	return nullptr;
}

void UBotGameAdapter::ConfigureBot_Implementation(AController* Bot, int32 BotIndex)
{
}

int32 UBotGameAdapter::JoinTeam_Implementation(AController* Bot, int32 RequestedTeam)
{
	IGenericTeamAgentInterface* TeamAgent = Cast<IGenericTeamAgentInterface>(Bot);
	if (!TeamAgent)
	{
		return INDEX_NONE;
	}

	if (RequestedTeam == NewTeam)
	{
		RequestedTeam = 0;
		for (TActorIterator<AController> It(GetWorld()); It; ++It)
		{
			const IGenericTeamAgentInterface* Other = Cast<IGenericTeamAgentInterface>(*It);
			const FGenericTeamId OtherTeam = Other && *It != Bot ? Other->GetGenericTeamId() : FGenericTeamId::NoTeam;
			if (OtherTeam != FGenericTeamId::NoTeam)
			{
				RequestedTeam = FMath::Max(RequestedTeam, OtherTeam.GetId() + 1);
			}
		}
	}
	if (RequestedTeam >= 0 && RequestedTeam < FGenericTeamId::NoTeam.GetId())
	{
		TeamAgent->SetGenericTeamId(FGenericTeamId(static_cast<uint8>(RequestedTeam)));
	}
	return GetTeam(Bot->PlayerState);
}

int32 UBotGameAdapter::GetTeam_Implementation(APlayerState* Player) const
{
	const IGenericTeamAgentInterface* TeamAgent = Player ? Cast<IGenericTeamAgentInterface>(Player->GetOwner()) : nullptr;
	const FGenericTeamId TeamId = TeamAgent ? TeamAgent->GetGenericTeamId() : FGenericTeamId::NoTeam;
	return TeamId == FGenericTeamId::NoTeam ? INDEX_NONE : TeamId.GetId();
}

void UBotGameAdapter::LeaveGame_Implementation(AController* Bot)
{
}

void UBotGameAdapter::SpawnPawnForBot_Implementation(AController* Bot, int32 BotIndex)
{
	UWorld* World = GetWorld();
	if (AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr)
	{
		GameMode->RestartPlayer(Bot);
	}
}

bool UBotGameAdapter::IsAlive_Implementation(APawn* Pawn) const
{
	return IsValid(Pawn) && !Pawn->IsPendingKillPending();
}

bool UBotGameAdapter::GiveItem_Implementation(AController* Bot, FName Item)
{
	return false;
}

TArray<FName> UBotGameAdapter::GetItemNames_Implementation() const
{
	return TArray<FName>();
}
