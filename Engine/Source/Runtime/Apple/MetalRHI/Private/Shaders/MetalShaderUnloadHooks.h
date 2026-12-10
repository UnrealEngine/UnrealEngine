// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalShaderUnloadHooks.h: The part of the idle shader unloader the Metal shader classes use.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "Templates/SharedPointer.h"

class FMetalDevice;
struct FMetalShaderObjects;

namespace MetalShaderUnload
{
	/** True once the unloader is running: published at RHI creation, never cleared. */
	bool IsActive();

	/** TMetalBaseShader::GetLibrary() once IsActive(): the shader's MTLLibrary, rebuilt first if a pass released it. */
	MTLLibraryPtr GetShaderLibrary(FMetalDevice& Device, const TSharedRef<FMetalShaderObjects>& Objects);
}
