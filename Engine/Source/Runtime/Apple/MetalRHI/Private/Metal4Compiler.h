// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Metal4Compiler.h: Metal 4 Compiler Implementation.
=============================================================================*/

#pragma once

#include "MetalCompiler.h"

class FMetalDevice;

class FMetal4Compiler : public IMetalCompiler
{
public:
	explicit FMetal4Compiler(FMetalDevice& InDevice);
	virtual ~FMetal4Compiler();

	MTL::CompileOptions* CreateCompileOptions(const FMetalCompileOptions& Options);
	
	//
	// IMetalCompiler Interface
	//

	virtual FMetalCompilationResult CompileLibrary(NS::String* Source,
												   const FMetalCompileOptions& Options) override;

	virtual FMetalCompilationResult CompileLibrary(dispatch_data_t Data) override;

	virtual FMetalFunctionResult GetFunction(MTLLibraryPtr Library,
											 NS::String* FunctionName,
											 bool bCompileToBinary = false) override;

	virtual FMetalFunctionResult GetFunction(MTLLibraryPtr Library,
											 MTL::FunctionDescriptor* Descriptor) override;

	virtual FMetalBinaryFunctionResult CreateBinaryFunction(MTLLibraryPtr Library,
															NS::String* FunctionName) override;

	// Pipeline creation via Metal 4 function descriptors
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
	FMetalDevice& Device;

	MTL4::Compiler* Compiler;

	/** Create a function descriptor from a shader reference. */
	MTL4::FunctionDescriptor* CreateFunctionDescriptor(const FMetalShaderReference& Ref);

	/** Build the dynamic linking descriptor (binary functions, call stack depth); returns +1, or null when neither is needed. */
	MTL4::PipelineStageDynamicLinkingDescriptor* CreateDynamicLinkingDescriptor(const FMetalComputePipelineConfig& Config);

	/** Configure a Metal 4 render pipeline descriptor from high-level config. */
	void ConfigureDescriptor(MTL4::RenderPipelineDescriptor* Desc, const FMetalRenderPipelineConfig& Config);

#if PLATFORM_SUPPORTS_MESH_SHADERS
	/** Configure a Metal 4 mesh render pipeline descriptor from high-level config. */
	void ConfigureDescriptor(MTL4::MeshRenderPipelineDescriptor* Desc, const FMetalMeshRenderPipelineConfig& Config);
#endif

	/** Configure a Metal 4 compute pipeline descriptor from high-level config. */
	void ConfigureDescriptor(MTL4::ComputePipelineDescriptor* Desc, const FMetalComputePipelineConfig& Config);
};
