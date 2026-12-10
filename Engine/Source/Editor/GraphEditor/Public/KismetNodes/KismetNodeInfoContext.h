// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformMath.h"
#include "SNodePanel.h"
#include "Templates/Casts.h"
#include "UObject/Object.h"

class UBlueprint;
class UEdGraphNode;
class UEdGraphPin;

// Context used to aid debugging displays for nodes
struct FKismetNodeInfoContext : public FNodeInfoContext
{
public:
	struct FObjectUUIDPair
	{
	public:
		class UObject* Object;
		int32 UUID;
	public:
		FObjectUUIDPair(class UObject* InObject, int32 InUUID) : Object(InObject), UUID(InUUID) {}

		FString GetDisplayName() const
		{
			if (AActor* Actor = Cast<AActor>(Object))
			{
				return Actor->GetActorLabel();
			}
			else
			{
				return (Object != NULL) ? Object->GetName() : TEXT("(null)");
			}
		}
	};

	TMap<class UEdGraphNode*, TArray<FObjectUUIDPair> > NodesWithActiveLatentActions;

	// Set of pins with watches
	TSet<UEdGraphPin*> WatchedPinSet;

	// Set of nodes with a pin that is being watched
	TSet<UEdGraphNode*> WatchedNodeSet;

	// Source blueprint for the graph
	UBlueprint* SourceBlueprint;

	// Object being debugged for the graph
	UObject* ActiveObjectBeingDebugged;

public:
	FKismetNodeInfoContext(class UEdGraph* SourceGraph);

	/**
	 * Optional populator filling in the context (source blueprint, watched pins, pending latent
	 * actions); bound by the blueprint editor, which understands blueprint debugging. Unset, the
	 * context stays empty and no debug info popups are shown.
	 */
	using FContextPopulator = void (*)(FKismetNodeInfoContext& Context, class UEdGraph* SourceGraph);
	static GRAPHEDITOR_API void SetContextPopulator(FContextPopulator InPopulator);

private:
	static FContextPopulator ContextPopulator;
};

