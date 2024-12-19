// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdGraph/EdGraph.h"
#include "StructUtils/PropertyBag.h"

#include "DataflowSubGraph.generated.h"

UCLASS(MinimalAPI)
class UDataflowSubGraph : public UEdGraph
{
	GENERATED_UCLASS_BODY()

public:
	const FInstancedPropertyBag& GetInputs() const { return Inputs; }
	const FInstancedPropertyBag& GetOutputs() const { return Outputs; }

private: 
	FInstancedPropertyBag Inputs;
	FInstancedPropertyBag Outputs;
};