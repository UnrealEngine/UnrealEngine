// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Replication/VerseRootReplicatedObject.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "Iris/ReplicationSystem/ReplicationFragmentUtil.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseRootReplicatedObject)

void UVerseRootReplicatedObject::BeginDestroy()
{
	if (NetAdapter.IsReplicating())
	{
		ensureMsgf(!NetAdapter.IsReplicating(), TEXT("%s is still replicating before destroying itself. Some objects forgot to remove the replication link."), *GetNameSafe(this));
		NetAdapter.StopReplication();
	}

	if (NetAdapter.IsInitialized())
	{
		NetAdapter.DeinitAdapter();
	}

	Super::BeginDestroy();
}

void UVerseRootReplicatedObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	UClass* CurrentClass = GetClass();
	while (CurrentClass && CurrentClass != UVerseRootReplicatedObject::StaticClass())
	{
		for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			FProperty* Prop = *It;
			if (Prop && (Prop->GetPropertyFlags() & CPF_Net))
			{
				OutLifetimeProps.AddUnique(FLifetimeProperty(Prop->RepIndex, COND_None, REPNOTIFY_OnChanged, true));
			}
		}

		CurrentClass = CurrentClass->GetSuperClass();
	}
}

void UVerseRootReplicatedObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags);
}

void UVerseRootReplicatedObject::CreateReplicationLink(const UObject* RootObject)
{
	if (!RootObject)
	{
		ensureMsgf(RootObject, TEXT("Cannot link %s without a root object"), *GetNameSafe(this));
		return;
	}

	// Passively initialize the adapter on first replication.
	if (!NetAdapter.IsInitialized())
	{
		InitNetAdapter();
	}

	// Assets outlive the world that linked them first, so re-resolve the level while nothing holds the attachment.
	if (!NetAdapter.IsReplicating())
	{
		UWorld* World = GetWorld();
		if (!World)
		{
			World = RootObject->GetWorld();
		}
		if (!World)
		{
			ensureMsgf(World, TEXT("Cannot find world when linking %s to %s"), *GetNameSafe(this), *GetNameSafe(RootObject));
			return;
		}

		NetAdapter.SetAttachedLevel(World->PersistentLevel);
	}

	NetAdapter.RelevantWith(RootObject);
}

void UVerseRootReplicatedObject::RemoveReplicationLink(const UObject* RootObject)
{
	NetAdapter.RemoveRelevantWith(RootObject);
}

void UVerseRootReplicatedObject::FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const
{
	NetAdapter.FillRootObjectReplicationParams(Context, OutParams);
}

void UVerseRootReplicatedObject::InitNetAdapter()
{
	const UE::Net::FRootObjectSettings ReplicationSettings
	{
		.bIsNotRouted = true,             // Can only be replicated via other root objects
		.bOnlyReplicateWhenLinked = true, // StopReplication when not linked to other root objects
	};
	NetAdapter.Configure(ReplicationSettings);
	NetAdapter.InitAdapter(this);
}
