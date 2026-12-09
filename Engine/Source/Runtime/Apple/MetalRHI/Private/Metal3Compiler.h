// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Metal3Compiler.h: Metal 3 Compiler Implementation.

	Implements the IMetalCompiler interface using Metal 3 APIs
	(device-based compilation).
=============================================================================*/

#pragma once

#include "MetalCompiler.h"

class FMetalDevice;

/**
 * Metal 3 Compiler Implementation.
 * Uses MTL::Device methods for library and pipeline state creation.
 */
class FMetal3Compiler : public IMetalCompiler
{
public:
	explicit FMetal3Compiler(FMetalDevice& InDevice);
	virtual ~FMetal3Compiler() = default;
	
	virtual FMetalCompilationResult CompileLibrary(NS::String* Source,
												   const FMetalCompileOptions& Options) override;

	virtual FMetalCompilationResult CompileLibrary(	dispatch_data_t Data) override;

	virtual FMetalFunctionResult GetFunction(MTLLibraryPtr Library,
											 NS::String* FunctionName,
											 bool bCompileToBinary = false) override;

	virtual FMetalFunctionResult GetFunction(MTLLibraryPtr Library,
											 MTL::FunctionDescriptor* Descriptor) override;

	virtual FMetalPipelineResult CreateRenderPipeline(const FMetalRenderPipelineConfig& Config,
													  MTL::PipelineOption Options = MTL::PipelineOptionNone) override;

	virtual FMetalPipelineResult CreateComputePipeline(const FMetalComputePipelineConfig& Config,
													   MTL::PipelineOption Options = MTL::PipelineOptionNone) override;

#if PLATFORM_SUPPORTS_MESH_SHADERS
	virtual FMetalPipelineResult CreateMeshRenderPipeline(const FMetalMeshRenderPipelineConfig& Config,
														  MTL::PipelineOption Options = MTL::PipelineOptionNone) override;
#endif

	virtual void GetFunctionAsync(MTLLibraryPtr Library,
								  NS::String* FunctionName,
								  TFunction<void(FMetalFunctionResult)> Callback) override;

	virtual void GetFunctionAsync(MTLLibraryPtr Library,
								  MTL::FunctionDescriptor* Descriptor,
								  TFunction<void(FMetalFunctionResult)> Callback) override;

private:
	/** Create MTL::CompileOptions from our abstracted options. */
	MTL::CompileOptions* CreateCompileOptions(const FMetalCompileOptions& Options);

	/** Get a function from a shader reference, creating function object. */
	MTLFunctionPtr GetFunctionFromReference(const FMetalShaderReference& Ref, NS::Error** OutError);

	/** Configure a render pipeline descriptor from high-level config. */
	void ConfigureDescriptor(MTL::RenderPipelineDescriptor* Desc, const FMetalRenderPipelineConfig& Config);

#if PLATFORM_SUPPORTS_MESH_SHADERS
	/** Configure a mesh render pipeline descriptor from high-level config. */
	void ConfigureDescriptor(MTL::MeshRenderPipelineDescriptor* Desc, const FMetalMeshRenderPipelineConfig& Config);
#endif

	/** Configure a compute pipeline descriptor from high-level config. */
	void ConfigureDescriptor(MTL::ComputePipelineDescriptor* Desc, const FMetalComputePipelineConfig& Config);

	FMetalDevice& Device;
};
