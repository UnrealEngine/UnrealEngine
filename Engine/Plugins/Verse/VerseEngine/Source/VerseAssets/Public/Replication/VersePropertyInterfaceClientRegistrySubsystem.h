// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"

#include "VersePropertyInterfaceClientRegistrySubsystem.generated.h"

/**
 * Client-side registry of replicated property interface copies, keyed by AuthoritativeKey.
 * Go to VerseAssetsModule.cpp to see how parameterized_property_interfaces are matched between server and client.
 */
UCLASS(MinimalAPI)
class UVersePropertyInterfaceClientRegistrySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	VERSEASSETS_API void RegisterReplicationCopy(FPropertyInterfaceKey AuthoritativeKey, verse::parameterized_property_interface* ReplicationCopy);
	VERSEASSETS_API void UnregisterReplicationCopy(FPropertyInterfaceKey AuthoritativeKey, const verse::parameterized_property_interface* ReplicationCopy);
	VERSEASSETS_API verse::parameterized_property_interface* FindReplicationCopy(FPropertyInterfaceKey AuthoritativeKey) const;

private:
	//~USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	//~End of USubsystem interface

	// maps from the authoritative Id to the replication copy's Id so clients can operate on their own copy.
	TMap<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>> KeyToReplicationCopyMap;
};
