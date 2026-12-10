// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Replication/VersePropertyInterfaceClientRegistrySubsystem.h"

#include "Engine/World.h"
#include "VerseAssetsModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VersePropertyInterfaceClientRegistrySubsystem)

bool UVersePropertyInterfaceClientRegistrySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	// Replication copies only arrive through PostNetReceive, which never runs on the server,
	// so the registry has nothing to hold anywhere but on clients.
	if (UWorld* World = Outer->GetWorld())
	{
		return World->GetNetMode() == NM_Client;
	}

	return false;
}

bool UVersePropertyInterfaceClientRegistrySubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UVersePropertyInterfaceClientRegistrySubsystem::RegisterReplicationCopy(FPropertyInterfaceKey AuthoritativeKey, verse::parameterized_property_interface* ReplicationCopy)
{
	check(ReplicationCopy != nullptr);
	check(AuthoritativeKey.IsValid());

	if (verse::parameterized_property_interface* ExistingCopy = KeyToReplicationCopyMap.FindRef(AuthoritativeKey).Get(); ExistingCopy && ExistingCopy != ReplicationCopy)
	{
		if (ExistingCopy->GetOuter() != ReplicationCopy->GetOuter())
		{
			// TODO: if you see this warning we likely need to add support for split-screen.
			UE_LOGF(LogVerseAssets, Warning, "Replication copy [%ls] is replacing live copy [%ls] owned by another local player for authoritative key [%ls].", *GetNameSafe(ReplicationCopy), *GetNameSafe(ExistingCopy), *AuthoritativeKey.ToString());
		}
		// else, this is likely due to a GC-latency race condition where the stale copy just hasn't been unregistered yet. We'll replace it.
	}

	KeyToReplicationCopyMap.Add(AuthoritativeKey, ReplicationCopy);
}

void UVersePropertyInterfaceClientRegistrySubsystem::UnregisterReplicationCopy(FPropertyInterfaceKey AuthoritativeKey, const verse::parameterized_property_interface* ReplicationCopy)
{
	// due to a GC-latency race condition, the destroyed property interface may have already been replaced with a new one in RegisterReplicationCopy.
	// check to make sure we aren't removing the new one on accident.
	if (KeyToReplicationCopyMap.FindRef(AuthoritativeKey).GetEvenIfUnreachable() == ReplicationCopy)
	{
		KeyToReplicationCopyMap.Remove(AuthoritativeKey);
	}
}

verse::parameterized_property_interface* UVersePropertyInterfaceClientRegistrySubsystem::FindReplicationCopy(FPropertyInterfaceKey AuthoritativeKey) const
{
	return KeyToReplicationCopyMap.FindRef(AuthoritativeKey).Get();
}
