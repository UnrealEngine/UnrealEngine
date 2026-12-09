// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryComponentBase.h"

class FPCGPrimitiveFactoryPISMC : public FPCGPrimitiveFactoryComponentBase
{
protected:
	[[nodiscard]] virtual UPrimitiveComponent* CreateComponent(IPCGGraphExecutionSource* InExecutionSource, FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes, FBox& OutMeshBounds) override;
};
