// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"

#include "EntityMetaDataProxyObserver.generated.h"

/**
 * Tells the entity metadata proxies of an editor world when a SceneGraph entity enters the scene, which is when it gets its own Mass
 * entity and its FVerseEntityFragment: the entity presents itself from then on, and its proxy goes. Only the Mass entities are handed
 * over, as the fragment is not filled yet while their creation is observed (see FEntityMetaDataProxies::NotifyMassEntitiesAddedToScene).
 */
UCLASS()
class UEntityMetaDataProxyObserver : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UEntityMetaDataProxyObserver();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery Query;
};
