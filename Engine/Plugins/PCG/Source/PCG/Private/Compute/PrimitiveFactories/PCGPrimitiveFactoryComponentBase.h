// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryISMBase.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"

#include "Containers/Array.h"
#include "InstanceDataSceneProxy.h"
#include "Math/Box.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class IPCGGraphExecutionSource;
class UPrimitiveComponent;
struct FPCGContext;

/** Shared creation and renderer queries for factories that produce managed actor components. */
class FPCGPrimitiveFactoryComponentBase : public IPCGPrimitiveFactoryISMBase
{
public:
	//~ Begin IPCGRuntimePrimitiveFactory interface
	virtual int32 GetNumPrimitives() const override
	{
		return Components.Num();
	}

	virtual FPrimitiveSceneProxy* GetSceneProxy(int32 InPrimitiveIndex) const override;
	virtual bool WritePrimitiveInfo(int32 InPrimitiveIndex, TFunctionRef<void(const FPrimitiveSceneInfoData&)> InWrite) const override;
	virtual bool IsPrimitiveValid(int32 InPrimitiveIndex) const override
	{
		return Components.IsValidIndex(InPrimitiveIndex) && Components[InPrimitiveIndex].IsValid();
	}

	virtual int32 GetNumInstances(int32 InPrimitiveIndex, int32 InCellID) const override;
	virtual int32 GetNumInstancesTotal(int32 InPrimitiveIndex) const override;
	virtual bool IsRenderStateCreated() const override;
	virtual bool IsAnyRenderStateDirty() const override;
	//~ End IPCGRuntimePrimitiveFactory interface

	//~ Begin IPCGPrimitiveFactoryISMBase interface
	virtual void Initialize(FParameters&& InParameters) override;
	virtual bool Create(FPCGContext* InContext) override;
	virtual FBox GetMeshBounds(int32 InPrimitiveIndex) const override;
	//~ End IPCGPrimitiveFactoryISMBase interface

protected:
	/** Creates or reuses one managed component and installs its spatial hashes. Returns null on failure; otherwise fills OutMeshBounds with the mesh-local bounds. */
	[[nodiscard]] virtual UPrimitiveComponent* CreateComponent(IPCGGraphExecutionSource* InExecutionSource, FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes, FBox& OutMeshBounds) = 0;

	TArray<FPCGPrimitiveSpawnInfo> PrimitiveInfos;
	FPCGPackedCustomData CustomPrimitiveData;
	AActor* TargetActor = nullptr;

private:
	int32 NumPrimitivesProcessed = 0;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Components;
	TArray<FBox> MeshBounds;
};
