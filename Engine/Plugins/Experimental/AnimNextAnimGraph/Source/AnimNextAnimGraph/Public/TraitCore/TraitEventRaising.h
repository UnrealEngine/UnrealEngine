// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FAnimNextTraitEvent;
struct FUAFGraphInstanceComponent;

namespace UE::AnimNext
{
	struct FExecutionContext;
	struct FTraitStackBinding;
	struct FTraitEventList;

	// Raises a trait event on the specified trait stack
	// This calls OnTraitEvent on each trait of the stack following propagation rules
	ANIMNEXTANIMGRAPH_API void RaiseTraitEvent(FExecutionContext& Context, const FTraitStackBinding& StackBinding, FAnimNextTraitEvent& Event);

	// Raises every trait event from the input list on the specified trait stack
	// This calls OnTraitEvent on each trait of the stack following propagation rules
	ANIMNEXTANIMGRAPH_API void RaiseTraitEvents(FExecutionContext& Context, const FTraitStackBinding& StackBinding, const FTraitEventList& EventList);

	// Raises every trait event from the input list on the specified component
	ANIMNEXTANIMGRAPH_API void RaiseTraitEvents(FExecutionContext& Context, FUAFGraphInstanceComponent& Component, const FTraitEventList& EventList);
}
