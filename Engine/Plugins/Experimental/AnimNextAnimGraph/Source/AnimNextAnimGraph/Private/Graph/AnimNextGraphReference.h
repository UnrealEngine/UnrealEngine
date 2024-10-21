// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextPool.h"
#include "AnimNextGraphReference.generated.h"

struct FAnimNextGraphInstance;

// Represents a reference to an instance of an AnimNext graph
// ~Does not 'own' the graph instance itself. Graphs are owned by their host (module, sub-graph trait etc).
USTRUCT(BlueprintType)
struct ANIMNEXTANIMGRAPH_API FAnimNextGraphReference
{
	GENERATED_BODY()

	FAnimNextGraphReference() = default;

	FAnimNextGraphReference(UE::AnimNext::TPoolHandle<FAnimNextGraphInstance> InHandle);

	// Try to resolve this reference. Returns nullptr if the reference could not be resolved. The pointer to the reference should not be persisted
	FAnimNextGraphInstance* Get();

private:
	// Handle to the instance
	UE::AnimNext::TPoolHandle<FAnimNextGraphInstance> Handle;
};