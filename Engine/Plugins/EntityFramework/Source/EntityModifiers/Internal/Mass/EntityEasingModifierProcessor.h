// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/Processor.h"
#include "Mass/EntityQuery.h"
#include "EntityEasingModifierProcessor.generated.h"

/** Processor responsible for easing_modifiers */
UCLASS()
class UEntityEasingModifierProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UEntityEasingModifierProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

