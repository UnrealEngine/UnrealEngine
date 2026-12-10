// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalVertexShader.h: Metal RHI Vertex Shader Class Definition.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "Shaders/Types/Templates/MetalBaseShader.h"


//------------------------------------------------------------------------------

#pragma mark - Metal RHI Vertex Shader Class


class FMetalVertexShader : public TMetalBaseShader<FRHIVertexShader, SF_Vertex>
{
public:
	FMetalVertexShader(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc);
	FMetalVertexShader(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc, MTLLibraryPtr InLibrary);

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    MTLFunctionPtr GetObjectFunctionForGeometryEmulation();

    /**
     * Gets the object function name for geometry emulation.
     * Returns the function name at index 0 in the library, which is the object stage function.
     */
    NS::String* GetObjectFunctionNameNS() const;
#endif
};
