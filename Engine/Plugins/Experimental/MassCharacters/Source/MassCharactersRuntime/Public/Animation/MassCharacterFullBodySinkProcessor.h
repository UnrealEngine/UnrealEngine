// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"

#include "MassCharacterFullBodySinkProcessor.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

/**
 * Client side. Posts the full body slot to the ISKM track. Sole writer of AnimData on the driver path.
 * Runs after every driver and before representation consumes the fragment.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Character Full Body Sink"))
class UMassCharacterFullBodySinkProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterFullBodySinkProcessor();

protected:
	UE_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	UE_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

#undef UE_API
