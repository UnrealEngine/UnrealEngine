// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UnrealCanvasSpatialAnnotationRegistry.generated.h"

class UUnrealCanvasSpatialAnnotationComponent;

// Exists so callers never sweep the whole actor list to find annotations.
UCLASS()
class UNREALCANVASANNOTATIONS_API UUnrealCanvasSpatialAnnotationRegistry : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static void Add(UUnrealCanvasSpatialAnnotationComponent* Component);
	static void Remove(UUnrealCanvasSpatialAnnotationComponent* Component);

	// Non-const: prunes entries whose component died without unregistering.
	void GetAnnotations(TArray<UUnrealCanvasSpatialAnnotationComponent*>& Out);

private:
	TSet<TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>> Components;
};
