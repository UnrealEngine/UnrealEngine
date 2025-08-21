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
	virtual FPrimitiveSceneProxy* GetSceneProxy() const override;
	virtual int32 GetNumInstances() const override { return NumInstances; }
	//~ End IPCGRuntimePrimitiveFactory interface

protected:
	TWeakObjectPtr<UPrimitiveComponent> Component;
	int32 NumInstances = -1;
};
