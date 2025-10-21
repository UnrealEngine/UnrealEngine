// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Algo/Transform.h"
#include "Containers/Array.h"
#include "MetasoundFrontendDocument.h"
#include "UObject/NoExportTypes.h"


#include "MetasoundFrontendGraphLayer.generated.h"


#define UE_API METASOUNDFRONTEND_API

struct UE_EXPERIMENTAL(5.7, "GraphLayers are currently being tested for Config generation, but may expand functionality and change in the future.") FMetasoundFrontendGraphLayer;

USTRUCT()
struct FMetasoundFrontendGraphLayer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FMetasoundFrontendClass> Dependencies;

	UPROPERTY()
	FMetasoundFrontendGraph Graph;

	UPROPERTY()
	TArray<FMetasoundFrontendClassInput> Inputs;

	UPROPERTY()
	TArray<FMetasoundFrontendClassOutput> Outputs;
};

#undef UE_API
