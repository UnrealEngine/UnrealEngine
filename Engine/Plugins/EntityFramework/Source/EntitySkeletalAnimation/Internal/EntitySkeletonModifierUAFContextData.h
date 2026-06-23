// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/StructView.h"
#include "UObject/Interface.h"
#include "Module/UAFWeakSystemReference.h"
#include "EntitySkeletonModifierUAFContextData.generated.h"

struct FUAFLayerStackElement;

// ContextData passed to IEntityModifierInterface::CustomEvaluate to gather UAF graphs
USTRUCT()
struct FEntitySkeletonModifierUAFContextData
{
	GENERATED_BODY()

	// The evaluating target's UAF system. Visited modifiers lazily create their UAF graph against this
	// system on first visit (see IEntitySkeletonModifierImplInterface::EnsureUAFDataPresent), so graph
	// construction is target-driven by the traversal rather than pushed by an add callback.
	FUAFWeakSystemReference System;

	// Accumulator of UAF layer elements collected during the current EvaluateForUAF pass, in visitation order
	// Each visited skeleton modifier appends its element; the ordered array IS the layer stack.
	// Built fresh each pass and consumed (moved out) by the target into an FLayerStack_RefreshEvent, so it
	// is never held across a GC - a plain transient member mirroring UpdateStackMirror's local array.
	TArray<FUAFLayerStackElement> CollectedElements;
};
