// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryComponentBase.h"

class FPCGPrimitiveFactoryPISMC : public FPCGPrimitiveFactoryComponentBase
{
protected:
	[[nodiscard]] virtual UPrimitiveComponent* CreateComponent(UPCGComponent* InSourceComponent, FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes, FBox& OutMeshBounds) override;
};
