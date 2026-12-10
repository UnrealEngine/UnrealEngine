// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalAmplificationShader.cpp: Metal RHI Amplification Shader Class Implementation.
=============================================================================*/


#include "MetalAmplificationShader.h"

//------------------------------------------------------------------------------

#pragma mark - Metal RHI Amplification Shader Class

#if PLATFORM_SUPPORTS_MESH_SHADERS
FMetalAmplificationShader::FMetalAmplificationShader(FMetalDevice& MetalDevice, const FRHICreateShaderDesc& CreateShaderDesc) : TMetalBaseShader<FRHIAmplificationShader, SF_Amplification>(MetalDevice)
{
	FMetalCodeHeader Header;
	Init(CreateShaderDesc, Header, MTLLibraryPtr());
	InitNumThreads(Header);
}

FMetalAmplificationShader::FMetalAmplificationShader(FMetalDevice& MetalDevice, const FRHICreateShaderDesc& CreateShaderDesc, MTLLibraryPtr InLibrary) : TMetalBaseShader<FRHIAmplificationShader, SF_Amplification>(MetalDevice)
{
	FMetalCodeHeader Header;
	Init(CreateShaderDesc, Header, InLibrary);
	InitNumThreads(Header);
}

void FMetalAmplificationShader::InitNumThreads(const FMetalCodeHeader& Header)
{
	NumThreadsX = FMath::Max(Header.NumThreadsX, 1u);
	NumThreadsY = FMath::Max(Header.NumThreadsY, 1u);
	NumThreadsZ = FMath::Max(Header.NumThreadsZ, 1u);
}

#endif
