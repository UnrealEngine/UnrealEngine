// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/PlayerSocialDataComponent.h"

#include "SocialManager.h"
#include "SocialToolkit.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Party/PartyMember.h"
#include "Party/SocialParty.h"
#include "Subsystems/VerseSocialSynergySubsystem.h"

UPlayerSocialDataComponent::UPlayerSocialDataComponent()
{
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.bCanEverTick = false;
	
	SetIsReplicatedByDefault(true);
}

void UPlayerSocialDataComponent::BeginPlay()
{
	Super::BeginPlay();
	
	APlayerController* OuterPC = GetOwner<APlayerController>();
	
	if (!IsValid(OuterPC))
	{
		return;	
	}
	
	if (GetOwnerRole() == ROLE_Authority)
	{
		// if we are attaching this component to a player controller using a GFA, it could happen after HandleAgentJoin
		// make sure initialisation is run here
		if (UVerseSocialSynergySubsystem* SocialSynergySubsystem = GetWorld()->GetSubsystem<UVerseSocialSynergySubsystem>())
		{
			SocialSynergySubsystem->HandlePlayerControllerPartyUpdate(OuterPC);
		}
	}
	
	if (GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	
	if (ULocalPlayer* LocalPlayer = OuterPC->GetLocalPlayer())
	{
		if (USocialToolkit* SocialToolkit = USocialToolkit::GetToolkitForPlayer(LocalPlayer))
		{
			USocialManager& SocialManager = SocialToolkit->GetSocialManager();
			USocialParty* PersistentParty = SocialManager.GetPersistentParty();
			
			UpdatePartyJoined(PersistentParty);
			
			SocialManager.OnPartyJoined().AddWeakLambda(this, [this](USocialParty& PartyJoined)
				{
					CleanupCurrentParty();
					UpdatePartyJoined(&PartyJoined);
				});
		}
	}
}

void UPlayerSocialDataComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	CleanupCurrentParty();
	Super::EndPlay(EndPlayReason);
}

void UPlayerSocialDataComponent::CleanupCurrentParty()
{
	if (USocialParty* CurrentParty = CurrentPartyWeak.Get())
	{
		CurrentParty->OnPartyLeaderChanged().RemoveAll(this);
		CurrentParty->OnPartyMemberCreated().RemoveAll(this);
	}
	
	CurrentPartyWeak = nullptr;
}

void UPlayerSocialDataComponent::UpdatePartyJoined(USocialParty* InParty)
{
	CurrentPartyWeak = InParty;
	
	if (!IsValid(InParty))
	{
		SetPartyInfo({});
		return;
	}
	
	// listen for party changes
	InParty->OnPartyLeaderChanged().AddUObject(this, &ThisClass::OnPartyLeaderChanged);
	InParty->OnPartyMemberCreated().AddUObject(this, &ThisClass::OnPartyMemberCreated);
	
	FPlayerPartyData NewPartyData;
	NewPartyData.PartyLeaderNetId = InParty->GetPartyLeaderId();
		
	SetPartyInfo(NewPartyData);
}

void UPlayerSocialDataComponent::OnPartyLeaderChanged(UPartyMember* InNewLeader)
{
	if (IsValid(InNewLeader))
	{
		FPlayerPartyData NewPartyData;
		NewPartyData.PartyLeaderNetId = InNewLeader->GetPrimaryNetId();
		
		SetPartyInfo(NewPartyData);
	}
}

void UPlayerSocialDataComponent::OnPartyMemberCreated(UPartyMember& InPartyMember)
{
	// handling potential race condition documented in SocialParty.h
	// if the relevant party member is created after OnPartyLeaderChanged is fired, then attempt the update again
	if (InPartyMember.IsPartyLeader())
	{
		OnPartyLeaderChanged(&InPartyMember);
	}
}

void UPlayerSocialDataComponent::SetPartyInfo(const FPlayerPartyData& InNewPartyData)
{
	if (InNewPartyData != PartyData)
	{
		PartyData = InNewPartyData;
		
		if (APlayerController* OuterPC = GetOwner<APlayerController>())
		{
			OnPartyChangedDelegate.Broadcast(OuterPC, PartyData);
		}
		
		if (GetOwnerRole() != ROLE_Authority)
		{
			ServerUpdatePartyInfo(InNewPartyData);
		}
	}
}

void UPlayerSocialDataComponent::ServerUpdatePartyInfo_Implementation(const FPlayerPartyData& InNewPartyData)
{
	// as things stand, we currently rely on the client to provide information about their party membership
	// since no mechanism exists to verify that parties are correct on the server.
	// manipulation by the client here won't affect party membership on their end.
	// in the future, we could potentially swap this with some unique identifier for the party itself as this
	// would be less guessable as long as we don't require knowledge of whom the leader actually is
	SetPartyInfo(InNewPartyData);
}
