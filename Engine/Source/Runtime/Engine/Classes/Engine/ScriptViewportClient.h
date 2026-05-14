// Copyright Epic Games, Inc. All Rights Reserved.

/**
 * Base class for FViewportClients that are also UObjects
 *
 */

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "GameplayViewportClient.h"
#include "ScriptViewportClient.generated.h"

UCLASS(transient)
class UScriptViewportClient : public UObject, public FGameplayViewportClient
{
	GENERATED_UCLASS_BODY()

	virtual UWorld* GetWorld() const override;
};

