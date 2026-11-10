// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Iris/ReplicationSystem/NetObjectGroupHandle.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Net/Core/Connection/ConnectionHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PossessionRelevancySubsystem.generated.h"

class UNetConnection;
class UReplicationSystem;

namespace verse
{
	class possessable_component;
}

/** Keeps possessed Scene Graph subtrees in scope for their players without changing spatial or presentation filters. */
UCLASS()
class UPossessionRelevancySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;

private:
	struct FConnectionRelevancy
	{
		TWeakObjectPtr<UNetConnection> Connection;
		TWeakObjectPtr<UReplicationSystem> ReplicationSystem;
		UE::Net::FConnectionHandle ConnectionHandle;
		UE::Net::FNetObjectGroupHandle Group;
		TSet<UE::Net::FNetRefHandle> Members;
		TSet<UE::Net::FNetRefHandle> PendingMembers;
	};

	void OnPossessableAdded(verse::possessable_component& Possessable);
	void OnPossessableRemoving(verse::possessable_component& Possessable);
	void UpdateRelevancy(float DeltaSeconds);
	FConnectionRelevancy* FindOrAddConnection(UNetConnection& Connection, UReplicationSystem& ReplicationSystem);
	static void ReleaseGroup(FConnectionRelevancy& Relevancy);

	TSet<TWeakObjectPtr<verse::possessable_component>> ScenePossessables;
	TArray<FConnectionRelevancy> Connections;
	FDelegateHandle AddedHandle;
	FDelegateHandle RemovingHandle;
	FDelegateHandle PreTickFlushHandle;
};
