// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class AActor;
class UInstancedStaticMeshComponent;

class IISMPoolEditorProvider
{
public:
	virtual ~IISMPoolEditorProvider() = default;
	virtual UInstancedStaticMeshComponent* GetEditorHoveredISMComponent() const = 0;
	virtual AActor* GetEditorWorldCounterpartActor(AActor* Actor) const = 0;
};

ISMPOOL_API void SetISMPoolEditorProvider(IISMPoolEditorProvider* Provider);
ISMPOOL_API IISMPoolEditorProvider* GetISMPoolEditorProvider();
