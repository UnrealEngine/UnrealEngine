// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalMeshShader.h: Metal RHI Mesh Shader Class Definition.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "Shaders/Types/Templates/MetalBaseShader.h"


//------------------------------------------------------------------------------

#pragma mark - Metal RHI Mesh Shader Class


#if PLATFORM_SUPPORTS_MESH_SHADERS
class FMetalMeshShader : public TMetalBaseShader<FRHIMeshShader, SF_Mesh>
{
public:
    FMetalMeshShader(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc);
    FMetalMeshShader(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc, MTLLibraryPtr InLibrary);

	/** Threadgroup size from the shader's [numthreads], needed by drawMeshThreadgroups. */
	MTL::Size GetThreadsPerThreadgroup() const
	{
		return MTL::Size::Make(NumThreadsX, NumThreadsY, NumThreadsZ);
	}

private:
	void InitNumThreads(const FMetalCodeHeader& Header);

	uint32 NumThreadsX = 1;
	uint32 NumThreadsY = 1;
	uint32 NumThreadsZ = 1;
};
#endif
