// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ObserverProcessor.h"
#include "Mass/EntityQuery.h"
#include "EntitySkeletonModifierSystemDestructor.generated.h"

// Observer that tears a modifier's owning UAF systems down when its entity is destroyed (or its system fragment is removed).
UCLASS()
class UEntitySkeletonModifierSystemDestructor : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UEntitySkeletonModifierSystemDestructor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};
