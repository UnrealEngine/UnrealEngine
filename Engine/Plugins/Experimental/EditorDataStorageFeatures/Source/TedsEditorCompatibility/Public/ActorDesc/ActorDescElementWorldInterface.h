// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementWorldInterface.h"

#include "ActorDescElementWorldInterface.generated.h"

/**
 * Minimal world interface for FActorDescElementData.
 * Implements GetBounds via the desc's editor bounds but other operations are intentionally left as base
 * defaults since unloaded rows are not movable or deletable without loading them.
 */
UCLASS(MinimalAPI)
class UActorDescElementWorldInterface : public UObject, public ITypedElementWorldInterface
{
	GENERATED_BODY()

public:
	TEDSEDITORCOMPATIBILITY_API virtual bool GetBounds(const FTypedElementHandle& InElementHandle, FBoxSphereBounds& OutBounds) override;
};
