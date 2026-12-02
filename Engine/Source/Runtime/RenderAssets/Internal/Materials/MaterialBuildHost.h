// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Materials
{

/**
 * Non-runtime material shader build / DDC host interface.
 * Registered by Engine (and later MaterialBuild/RenderCooker) when shader compilation is available.
 * When no build host is installed, IsMaterialMapDDCEnabled() returns false (never attempts compilation on PostLoad).
 */
class IMaterialBuildHost
{
public:
	virtual bool IsMaterialMapDDCEnabled() = 0;
	virtual bool IsShaderCompilationSkipped() = 0;
	virtual bool AreShaderErrorsFatal() = 0;
	virtual void FinishAllShaderCompilation() = 0;

protected:
	~IMaterialBuildHost() = default;
};

RENDERASSETS_API void SetMaterialBuildHost(IMaterialBuildHost* Host);
RENDERASSETS_API IMaterialBuildHost& GetMaterialBuildHost();

} // namespace UE::Materials
