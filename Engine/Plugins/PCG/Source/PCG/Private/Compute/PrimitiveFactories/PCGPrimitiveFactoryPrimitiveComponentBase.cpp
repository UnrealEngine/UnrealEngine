// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPrimitiveComponentBase.h"

#include "Components/PrimitiveComponent.h"

FPrimitiveSceneProxy* FPCGPrimitiveFactoryPrimitiveComponentBase::GetSceneProxy(int32 InPrimitiveIndex) const
{
	ensure(InPrimitiveIndex == 0);
	return Component.IsValid() ? Component->GetSceneProxy() : nullptr;
}

bool FPCGPrimitiveFactoryPrimitiveComponentBase::IsRenderStateCreated() const
{
	return GetSceneProxy(0) != nullptr;
}
