// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "EntityMetaDataProxies.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UniquePtr.h"

#include "EntityMetaDataProxySubsystem.generated.h"

#define UE_API ENTITYMETADATAPROXIES_API

/**
 * Presents the entities of an editor world that are not loaded, from the world's resolved entity tree (UEntityWorldMetaData::GetResolvedTree, see
 * UE::EntityMetaData::FEntityMetaDataProxies). A consumer of that tree, which knows nothing of this subsystem: only created where the tree
 * is (editor worlds, with SceneGraph.EntityMetaData.Enabled), when worlds load without their external entities
 * (SceneGraph.EntityMetaData.DontLoadExternalEntities), and unless SceneGraph.EntityMetaData.Proxies is turned off.
 */
UCLASS(MinimalAPI)
class UEntityMetaDataProxySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Returns the subsystem for InWorld, or nullptr when InWorld is null, is not an editor world, or the proxies are disabled. */
	static UE_API UEntityMetaDataProxySubsystem* Get(const UWorld* InWorld);

	//~ Begin UWorldSubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void PreDeinitialize() override;
	//~ End UWorldSubsystem interface

	/** The proxies of the world, null while the world has no resolved entity tree. */
	UE::EntityMetaData::FEntityMetaDataProxies* GetProxies() const
	{
		return Proxies.Get();
	}

private:
	bool Tick(float DeltaTime);

	/** The world's tree is going: the proxies, which read it, go first. */
	void OnTreeRemoving(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree);

	TUniquePtr<UE::EntityMetaData::FEntityMetaDataProxies> Proxies;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle TreeRemovingHandle;
};

#undef UE_API
