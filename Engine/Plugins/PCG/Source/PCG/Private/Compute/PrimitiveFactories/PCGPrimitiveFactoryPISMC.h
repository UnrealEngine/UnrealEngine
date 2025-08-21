// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPrimitiveComponentBase.h"

class AActor;
struct FPCGContext;
struct FPCGProceduralISMComponentDescriptor;

class FPCGPrimitiveFactoryPISMC : public FPCGPrimitiveFactoryPrimitiveComponentBase
{
public:
	/** Creates a Procedural Instanced Static Mesh Component on the target actor, and registers it with the execution source. */
	bool Create(FPCGContext* InContext, AActor* InTargetActor, const FPCGProceduralISMComponentDescriptor& InDesc, uint64 InSettingsUID);
};
