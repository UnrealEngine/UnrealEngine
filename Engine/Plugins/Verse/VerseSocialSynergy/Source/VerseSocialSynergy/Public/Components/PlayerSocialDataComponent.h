// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "GameFramework/OnlineReplStructs.h"
#include "PlayerSocialDataComponent.generated.h"

class USocialParty;
class UPartyMember;

USTRUCT()
struct FPlayerPartyData
{
	GENERATED_BODY()
	
	/* Leader of the current party the player is in. */
	UPROPERTY()
	FUniqueNetIdRepl PartyLeaderNetId;
	
	bool operator==(const FPlayerPartyData& Other) const
	{
		return Other.PartyLeaderNetId == PartyLeaderNetId;
	}
};

using FOnPlayerPartyChangedDelegate = TMulticastDelegate<void(APlayerController* PlayerController, const FPlayerPartyData& PartyData)>;

/*
 * Player controller component used to sync client-side social data (ie. party information) with the server.
 * For Verse, this data needs to exist server-side.
 * This component must be used for party groups to be created correctly.
 */
UCLASS(MinimalAPI, Within = PlayerController)
class UPlayerSocialDataComponent : public UActorComponent
{
	GENERATED_BODY()

public:

	UPlayerSocialDataComponent();
	
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	
	/* Current party info for this player. */
	const FPlayerPartyData& GetPartyData() const { return PartyData; }
	
	/* Delegate fired whenever data about the player's party changes (joined a different party, leader has changed). */
	FOnPlayerPartyChangedDelegate& GetOnPartyChangedDelegate() { return OnPartyChangedDelegate; }
	
private:
	
	/* Cleans up any delegate registration for the party we're in. Used when this component ends play to cleanup the previous party when joining a new one. */
	void CleanupCurrentParty();
	
	/* Updates party information. Run from BeginPlay and when party changes are detected. */
	void UpdatePartyJoined(USocialParty* InParty);
	
	/* Called when our current party changes its leader. */
	void OnPartyLeaderChanged(UPartyMember* InNewLeader);
	
	/* Called when member is created in our current party. */
	void OnPartyMemberCreated(UPartyMember& InPartyMember);
	
	void SetPartyInfo(const FPlayerPartyData& InNewPartyData);
	
	/* Updates the server with party info. Happens when the client begins play and if any changes happen during gameplay. */
	UFUNCTION(Server, Reliable)
	void ServerUpdatePartyInfo(const FPlayerPartyData& InNewPartyData);
	void ServerUpdatePartyInfo_Implementation(const FPlayerPartyData& InNewPartyData);
	
	FPlayerPartyData PartyData;
	FOnPlayerPartyChangedDelegate OnPartyChangedDelegate;
	
	TWeakObjectPtr<USocialParty> CurrentPartyWeak;
	
};
