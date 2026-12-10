// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalVertexShader.cpp: Metal RHI Vertex Shader Class Implementation.
=============================================================================*/

#include "MetalVertexShader.h"

//------------------------------------------------------------------------------

#pragma mark - Metal RHI Vertex Shader Class


FMetalVertexShader::FMetalVertexShader(FMetalDevice& MetalDevice, const FRHICreateShaderDesc& CreateShaderDesc)
	: TMetalBaseShader<FRHIVertexShader, SF_Vertex>(MetalDevice)
{
	FMetalCodeHeader Header;
	Init(CreateShaderDesc, Header, MTLLibraryPtr());
}

FMetalVertexShader::FMetalVertexShader(FMetalDevice& MetalDevice, const FRHICreateShaderDesc& CreateShaderDesc, MTLLibraryPtr InLibrary)
	: TMetalBaseShader<FRHIVertexShader, SF_Vertex>(MetalDevice)
{
	FMetalCodeHeader Header;
	Init(CreateShaderDesc, Header, InLibrary);
}

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
MTLFunctionPtr FMetalVertexShader::GetObjectFunctionForGeometryEmulation()
{
	return GetCompiledFunction(false, 0);
}

NS::String* FMetalVertexShader::GetObjectFunctionNameNS() const
{
	// Object function for geometry emulation is at index 0 in the library
	FReadScopeLock ReadLock(Objects->Lock);
	if (Objects->Library.get() != nullptr)
	{
		NS::Array* FunctionNames = Objects->Library->functionNames();
		if (FunctionNames && FunctionNames->count() > 0)
		{
			// Autoreleased so the name outlives a concurrent Release of the library.
			return ((NS::String*)FunctionNames->object(0))->retain()->autorelease();
		}
	}
	return nullptr;
}
#endif
