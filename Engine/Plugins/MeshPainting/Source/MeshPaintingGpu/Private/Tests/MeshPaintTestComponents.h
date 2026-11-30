// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/StaticMeshComponent.h"

#include "MeshPaintTestComponents.generated.h"

/** A static mesh component subclass that changes nothing, as projects commonly have. For the paint backend tests. */
UCLASS(NotPlaceable, Transient, MinimalAPI)
class UMeshPaintTestStaticMeshComponent : public UStaticMeshComponent
{
	GENERATED_BODY()
};
