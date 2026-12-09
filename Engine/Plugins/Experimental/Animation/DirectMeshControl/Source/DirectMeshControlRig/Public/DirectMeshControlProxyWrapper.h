// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "DirectMeshControlProxyWrapper.generated.h"

/**
 * UDirectMeshControlProxy is a transient proxy object used by FShapeProxyComponentProviderRegistry
 * to associate a UDirectMeshControlComponent with a Control Rig shape.
 */
UCLASS(MinimalAPI, transient)
class UDirectMeshControlProxy : public UObject
{
	GENERATED_BODY()
};
