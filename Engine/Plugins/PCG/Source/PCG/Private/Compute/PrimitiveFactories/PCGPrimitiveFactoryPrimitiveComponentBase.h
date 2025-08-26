// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PrimitiveFactories/IPCGRuntimePrimitiveFactory.h"

#include "UObject/WeakObjectPtr.h"

class FPrimitiveSceneProxy;
class UPrimitiveComponent;

class FPCGPrimitiveFactoryPrimitiveComponentBase : public IPCGRuntimePrimitiveFactory
{
public:
	//~ Begin IPCGRuntimePrimitiveFactory interface
	virtual int32 GetNumPrimitives() const override { return 1; }
	virtual FPrimitiveSceneProxy* GetSceneProxy(int32 InPrimitiveIndex) const override;
	virtual int32 GetNumInstances(int32 InPrimitiveIndex) const override { ensure(InPrimitiveIndex == 0); return NumInstances; }
	virtual bool IsRenderStateCreated() const override;
	//~ End IPCGRuntimePrimitiveFactory interface

protected:
	TWeakObjectPtr<UPrimitiveComponent> Component;
	int32 NumInstances = -1;
};
