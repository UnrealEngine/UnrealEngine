// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

namespace UE::Materials
{

/**
 * Cook-time material host interface.
 * Registered by Engine (and later RenderCooker) when material cooking is available.
 */
class IMaterialCookHost
{
public:
	virtual void IncrementMaterialCookStat() = 0;

protected:
	~IMaterialCookHost() = default;
};

RENDERASSETS_API void SetMaterialCookHost(IMaterialCookHost* Host);
RENDERASSETS_API IMaterialCookHost& GetMaterialCookHost();

} // namespace UE::Materials

#endif // WITH_EDITOR
