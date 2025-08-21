// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPrimitiveComponentBase.h"

#include "Components/PrimitiveComponent.h"

FPrimitiveSceneProxy* FPCGPrimitiveFactoryPrimitiveComponentBase::GetSceneProxy() const
{
	return Component.IsValid() ? Component->GetSceneProxy() : nullptr;
}
