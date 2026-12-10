// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactory.h"
#include "UObject/Object.h"

#include "VerseAssetRootReplication.generated.h"

/** Root object factory extension of UVerseAssetPtr and its subclasses, registered by FVerseAssetRootReplication::RegisterFactoryExtension. */
UCLASS(Transient)
class UVerseAssetRootObjectFactoryExtension : public UObject, public INetRootObjectFactoryExtension
{
	GENERATED_BODY()

public:
	virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const override;
};

namespace UE::VerseAssets::Private
{

/**
 * Server-side root object replication of verse assets through the Iris bridge. An asset replicates only while it is linked to at
 * least one other replicated root object, and is relevant where one of those is. State exists only while the asset replicates.
 * Game thread only.
 */
struct FVerseAssetRootReplication
{
	/** Returns true if this call started replication. */
	static bool AddLink(UObject* Asset, const UObject* RootObject);

	/** Returns true if this call stopped replication. */
	static bool RemoveLink(UObject* Asset, const UObject* RootObject);

	static void StopReplication(UObject* Asset);

	static bool HasLinks(const UObject* Asset);

	static SIZE_T GetAllocatedSize(const UObject* Asset);

	/**
	 * Adds the factory extension to the NetRootObjectFactoryConfig in memory. Root object factories read that config once, when
	 * their replication system is created, so this must run before the first net driver initializes.
	 */
	static void RegisterFactoryExtension();

	static void UnregisterFactoryExtension();
};

} // namespace UE::VerseAssets::Private
