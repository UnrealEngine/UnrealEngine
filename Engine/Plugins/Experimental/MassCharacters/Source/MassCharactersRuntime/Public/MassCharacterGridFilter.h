// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectGridFilter.h"
#include "MassCharacterGridFilter.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class UEngineReplicationBridge;
class UMassCharacterSubsystem;

/**
 * Iris filter to determine which character pawns should replicate to each client connection.
 */
UCLASS(MinimalAPI)
class UMassCharacterGridFilter : public UNetObjectGridWorldLocFilter
{
	GENERATED_BODY()

public:
	
	UE_API static const FName Name;

protected:
	virtual void OnInit(const FNetObjectFilterInitParams&) override;
	virtual void OnMaxInternalNetRefIndexIncreased(uint32 NewMaxInternalIndex) override;
	virtual void AddConnection(uint32 ConnectionId) override;
	virtual void RemoveConnection(uint32 ConnectionId) override;
	virtual void RemoveObject(UE::Net::FInternalNetRefIndex ObjectNetIndex, const FNetObjectFilteringInfo& Info) override;
	virtual void Filter(FNetObjectFilteringParams& NetObjectFilteringParams) override;

private:
	void ApplyPendingReplicationUpdates();
	void SetReplicatedToConnection(UE::Net::FNetRefHandle RefHandle, uint32 ConnectionId, bool bIsReplicated);

	// For an object left on this filter with no entity behind it: makes its bit permissive for every
	// connection, including later ones, while Super::Filter() still distance-culls it. Ignored for
	// objects not currently on this filter.
	void SetAlwaysReplicated(UE::Net::FNetRefHandle RefHandle);

	struct FPerConnectionReplicationInfo
	{
		void Reset()
		{
			ReplicatedObjects.Empty();
			bIsValid = false;
		}

		// Which objects are replicated for this connection. Cleared per index by RemoveObject.
		UE::Net::FNetBitArray ReplicatedObjects;
		bool bIsValid = false;
	};

	TArray<FPerConnectionReplicationInfo> PerConnectionReplicationInfo;
	uint32 CurrentMaxInternalIndex = 0;

	// See SetAlwaysReplicated. Sized with CurrentMaxInternalIndex, and cleared per index by RemoveObject
	// so a recycled index never inherits a permissive bit.
	UE::Net::FNetBitArray AlwaysReplicatedObjects;

	UPROPERTY(Transient)
	TObjectPtr<UReplicationSystem> ReplicationSystem = nullptr;
	
	UPROPERTY(Transient)
	TObjectPtr<UMassCharacterSubsystem> CharacterSubsystem = nullptr;
};

#undef UE_API
