// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/StaticMeshComponent.h"

#include "MeshPaintTestComponents.generated.h"

/** A static mesh component subclass that changes nothing, as projects commonly have. For the paint backend tests. */
UCLASS(NotPlaceable, Transient, MinimalAPI)
class UMeshPaintTestStaticMeshComponent : public UStaticMeshComponent
{
	GENERATED_BODY()
};
