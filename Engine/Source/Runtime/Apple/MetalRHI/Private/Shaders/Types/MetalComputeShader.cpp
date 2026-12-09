// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalComputeShader.cpp: Metal RHI Compute Shader Class Implementation.
=============================================================================*/

#include "MetalComputeShader.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalCommandBuffer.h"
#include "MetalCompiler.h"
#include "MetalDevice.h"
#include "MetalProfiler.h"

//------------------------------------------------------------------------------

#pragma mark - Metal RHI Compute Shader Class

extern int32 GMetalShaderValidationType;
extern FString GMetalShaderValidationShaderName;

FMetalComputeShader::FMetalComputeShader(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc, MTLLibraryPtr InLibrary)
	: TMetalBaseShader<FRHIComputeShader, SF_Compute>(Device)
	, NumThreadsX(0)
	, NumThreadsY(0)
	, NumThreadsZ(0)
{
	FMetalCodeHeader Header;
	Init(CreateShaderDesc, Header, InLibrary);

#if METAL_RHI_RAYTRACING
	RayTracingBindings = Header.RayTracing;
#endif // METAL_RHI_RAYTRACING

	NumThreadsX = FMath::Max((int32)Header.NumThreadsX, 1);
	NumThreadsY = FMath::Max((int32)Header.NumThreadsY, 1);
	NumThreadsZ = FMath::Max((int32)Header.NumThreadsZ, 1);
}

FMetalShaderPipelinePtr FMetalComputeShader::GetPipeline(const FSpecializationContainerType& SpecConstants, bool bAllowFailure)
{
	FScopeLock Lock(&Objects->ComputePipelinesLock);

	const uint64 SpecConstHash = GetMetalSpecializationConstantsHash(SpecConstants);

	FMetalShaderPipelinePtr& Pipeline = Objects->ComputePipelines.FindOrAdd(SpecConstHash);
	if (!Pipeline)
	{
		MTL_SCOPED_AUTORELEASE_POOL;

		FMetalComputePipelineConfig Config;
		Config.ComputeShader.Library = GetLibrary();
		Config.ComputeShader.FunctionName = NSStringToFString(GetFunctionNameNS());
		Config.ComputeShader.ConstantValues = NS::TransferPtr(BuildFunctionConstantValues(SpecConstants));
		Config.MaxTotalThreadsPerThreadgroup = NumThreadsX * NumThreadsY * NumThreadsZ;
		Config.ImmutableBuffers = Bindings.ConstantBuffers | Bindings.ArgumentBuffers;
		Config.SideTableBinding = SideTableBinding;
		Config.Label = GetFunctionNameNS();

#if !UE_BUILD_SHIPPING
		if (Device.IsShaderValidationEnabled())
		{
			bool bEnableValidation = false;

			// Handle Validation
			switch ((EMetalShaderValidationType)GMetalShaderValidationType)
			{
				case EMetalShaderValidationType::All:
				case EMetalShaderValidationType::ComputeOnly:
					bEnableValidation = true;
					break;
				case EMetalShaderValidationType::ShaderName:
				{
					if (Config.ComputeShader.FunctionName.Contains(GMetalShaderValidationShaderName))
					{
						bEnableValidation = true;
					}
				}
				case EMetalShaderValidationType::RenderPipelineOnly:
				default:
					break;
			}

			Config.bEnableShaderValidation = bEnableValidation;
		}
#endif

		MTL::PipelineOption ComputeOption = MTL::PipelineOptionNone;
#if METAL_DEBUG_OPTIONS
		if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
		{
			ComputeOption = (MTL::PipelineOption)(MTL::PipelineOptionArgumentInfo | MTL::PipelineOptionBufferTypeInfo);
		}
#endif // METAL_DEBUG_OPTIONS

		Config.Harvester = GetMetalBinaryArchiveHarvester();

		FMetalPipelineResult PipelineResult = Device.GetCompiler()->CreateComputePipeline(Config, ComputeOption);

		if (PipelineResult.ComputePipeline.get() == nullptr)
		{
			if (bAllowFailure)
			{
				UE_LOGF(LogMetal, Error, "Failed to create compute kernel %ls: %ls", *Config.ComputeShader.FunctionName,
					PipelineResult.Error ? *NSStringToFString(PipelineResult.Error->description()) : TEXT("unknown error"));
				// Invalidates Pipeline (a reference into the map), so return straight away.
				Objects->ComputePipelines.Remove(SpecConstHash);
				return FMetalShaderPipelinePtr();
			}
			UE_LOGF(LogRHI, Error, "*********** Error\n%ls", *NSStringToFString(GetSourceCode()));
			UE_LOGF(LogRHI, Fatal, "Failed to create compute kernel: %ls", *NSStringToFString(PipelineResult.Error->description()));
		}

		Pipeline = FMetalShaderPipelinePtr(new FMetalShaderPipeline(Device));
		Pipeline->ComputePipelineState = PipelineResult.ComputePipeline;
		check(Pipeline->ComputePipelineState);

#if METAL_DEBUG_OPTIONS
		if (PipelineResult.ComputeReflection)
		{
			Pipeline->ComputePipelineReflection = PipelineResult.ComputeReflection;
		}

		Pipeline->ComputeSource = GetSourceCode();
		Pipeline->ComputeSource->retain();
#endif // METAL_DEBUG_OPTIONS

		METAL_DEBUG_OPTION(FMemory::Memzero(Pipeline->ResourceMask, sizeof(Pipeline->ResourceMask)));
	}
	check(Pipeline);
	check(Pipeline->ComputePipelineState);

	return FMetalShaderPipelinePtr(Pipeline);
}


