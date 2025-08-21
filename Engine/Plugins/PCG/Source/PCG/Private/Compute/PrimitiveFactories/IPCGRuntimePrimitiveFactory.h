// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FPrimitiveSceneProxy;

/** Interface for helper object that creates and adds primitives to the scene. */
class IPCGRuntimePrimitiveFactory
{
public:
	virtual FPrimitiveSceneProxy* GetSceneProxy() const = 0;
	virtual int32 GetNumInstances() const = 0;
};
