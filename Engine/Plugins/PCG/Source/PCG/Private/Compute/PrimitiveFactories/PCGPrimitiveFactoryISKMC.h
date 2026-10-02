// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryComponentBase.h"

class FPCGPrimitiveFactoryISKMC : public FPCGPrimitiveFactoryComponentBase
{
protected:
	[[nodiscard]] virtual UPrimitiveComponent* CreateComponent(IPCGGraphExecutionSource* InExecutionSource, FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes, FBox& OutMeshBounds) override;
};
