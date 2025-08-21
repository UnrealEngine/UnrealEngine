// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPrimitiveComponentBase.h"

class AActor;
struct FPCGContext;
struct FPCGCrc;
struct FPCGSoftSkinnedMeshComponentDescriptor;

class FPCGPrimitiveFactoryISKMC : public FPCGPrimitiveFactoryPrimitiveComponentBase
{
public:
	/** Creates a Instanced Skinned Mesh Component on the target actor, and registers it with the execution source. */
	bool Create(FPCGContext* InContext, AActor* InTargetActor, const FPCGSoftSkinnedMeshComponentDescriptor& InDesc, uint64 InSettingsUID, const FPCGCrc& InSettingsCrc);
};
