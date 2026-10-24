// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class FRHICommandListBase;

/**
 * An interface implemented by dynamic resources which need to be initialized and cleaned up by the rendering thread.
 */
class FDynamicPrimitiveResource
{
public:
	virtual void InitPrimitiveResource(FRHICommandListBase& RHICmdList) = 0;
	virtual void ReleasePrimitiveResource() = 0;
};
