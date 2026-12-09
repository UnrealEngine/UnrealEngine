// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Metal3Compiler.cpp: Metal 3 Compiler Implementation.
=============================================================================*/

#include "Metal3Compiler.h"
#include "MetalDevice.h"

FMetal3Compiler::FMetal3Compiler(FMetalDevice& InDevice)
	: Device(InDevice)
{
}

MTL::CompileOptions* FMetal3Compiler::CreateCompileOptions(const FMetalCompileOptions& Options)
{
	MTL::CompileOptions* CompileOpts = MTL::CompileOptions::alloc()->init();
	check(CompileOpts);

	CompileOpts->setFastMathEnabled(Options.bFastMathEnabled);
	CompileOpts->setLanguageVersion(Options.LanguageVersion);

	if (Options.bPreserveInvariance && Options.LanguageVersion > MTL::LanguageVersion2_2)
	{
		CompileOpts->setPreserveInvariance(true);
	}

	if (Options.PreprocessorMacros)
	{
		CompileOpts->setPreprocessorMacros(Options.PreprocessorMacros);
	}

	return CompileOpts;
}

FMetalCompilationResult FMetal3Compiler::CompileLibrary(NS::String* Source,	const FMetalCompileOptions& Options)
{
	FMetalCompilationResult Result;

	MTL::CompileOptions* CompileOpts = CreateCompileOptions(Options);

	Result.Library = NS::TransferPtr(Device.GetDevice()->newLibrary(Source, CompileOpts, &Result.Error));
	Result.bSuccess = (Result.Library.get() != nullptr);

	CompileOpts->release();

	return Result;
}

FMetalCompilationResult FMetal3Compiler::CompileLibrary(dispatch_data_t Data)
{
	FMetalCompilationResult Result;

	Result.Library = NS::TransferPtr(
		Device.GetDevice()->newLibrary(Data, &Result.Error));
	Result.bSuccess = (Result.Library.get() != nullptr);

	return Result;
}

FMetalFunctionResult FMetal3Compiler::GetFunction(MTLLibraryPtr Library,
												NS::String* FunctionName,
												bool bCompileToBinary)
{
	FMetalFunctionResult Result;

	MTL::FunctionDescriptor* Descriptor = MTL::FunctionDescriptor::alloc()->init();
	Descriptor->setName(FunctionName);

	if (bCompileToBinary)
	{
		Descriptor->setOptions(MTLFunctionOptionCompileToBinary);
	}

	Result.Function = NS::TransferPtr(Library->newFunction(Descriptor, &Result.Error));
	Result.bSuccess = (Result.Function.get() != nullptr);

	Descriptor->release();

	return Result;
}

FMetalFunctionResult FMetal3Compiler::GetFunction(MTLLibraryPtr Library,
												  MTL::FunctionDescriptor* Descriptor)
{
	FMetalFunctionResult Result;

	Result.Function = NS::TransferPtr(Library->newFunction(Descriptor, &Result.Error));
	Result.bSuccess = (Result.Function.get() != nullptr);

	return Result;
}

void FMetal3Compiler::GetFunctionAsync(MTLLibraryPtr Library,
									   NS::String* FunctionName,
									   TFunction<void(FMetalFunctionResult)> Callback)
{
	NS::SharedPtr<MTL::FunctionDescriptor> Descriptor = NS::TransferPtr(MTL::FunctionDescriptor::alloc()->init());
	Descriptor->setName(FunctionName);

	const std::function<void(MTL::Function* pFunction, NS::Error* pError)> Handler = [Descriptor, InCallback = MoveTemp(Callback)](MTL::Function* NewFunction, NS::Error* Error)
	{
		FMetalFunctionResult Result;
		Result.Function = NS::RetainPtr(NewFunction);
		Result.Error = Error;
		Result.bSuccess = (NewFunction != nullptr);

		InCallback(MoveTemp(Result));
	};

	Library->newFunction(Descriptor.get(), Handler);
}

void FMetal3Compiler::GetFunctionAsync(MTLLibraryPtr Library,
									   MTL::FunctionDescriptor* Descriptor,
									   TFunction<void(FMetalFunctionResult)> Callback)
{
	const std::function<void(MTL::Function* pFunction, NS::Error* pError)> Handler = [InCallback = MoveTemp(Callback)](MTL::Function* NewFunction, NS::Error* Error)
	{
		FMetalFunctionResult Result;
		Result.Function = NS::RetainPtr(NewFunction);
		Result.Error = Error;
		Result.bSuccess = (NewFunction != nullptr);

		InCallback(MoveTemp(Result));
	};

	Library->newFunction(Descriptor, Handler);
}

MTLFunctionPtr FMetal3Compiler::GetFunctionFromReference(const FMetalShaderReference& Ref, NS::Error** OutError)
{
	if (!Ref.IsValid())
	{
		return MTLFunctionPtr();
	}

	if (Ref.ConstantValues.get())
	{
		MTL::FunctionDescriptor* FuncDesc = MTL::FunctionDescriptor::alloc()->init();
		FuncDesc->setName(Ref.GetFunctionNameNS());
		FuncDesc->setConstantValues(Ref.ConstantValues.get());

		MTLFunctionPtr Func = NS::TransferPtr(Ref.Library->newFunction(FuncDesc, OutError));
		FuncDesc->release();
		return Func;
	}
	else
	{
		return NS::TransferPtr(Ref.Library->newFunction(Ref.GetFunctionNameNS()));
	}
}

void FMetal3Compiler::ConfigureDescriptor(MTL::RenderPipelineDescriptor* Desc, const FMetalRenderPipelineConfig& Config)
{
	MTL::RenderPipelineColorAttachmentDescriptorArray* ColorAttachments = Desc->colorAttachments();
	for (uint32 i = 0; i < Config.NumColorAttachments; ++i)
	{
		MTL::RenderPipelineColorAttachmentDescriptor* Attachment = ColorAttachments->object(i);
		Attachment->setPixelFormat(Config.ColorFormats[i]);

		const FMetalBlendStateConfig& Blend = Config.BlendStates[i];
		Attachment->setBlendingEnabled(Blend.bBlendingEnabled);
		Attachment->setSourceRGBBlendFactor(Blend.SourceRGBBlendFactor);
		Attachment->setDestinationRGBBlendFactor(Blend.DestRGBBlendFactor);
		Attachment->setRgbBlendOperation(Blend.RGBBlendOperation);
		Attachment->setSourceAlphaBlendFactor(Blend.SourceAlphaBlendFactor);
		Attachment->setDestinationAlphaBlendFactor(Blend.DestAlphaBlendFactor);
		Attachment->setAlphaBlendOperation(Blend.AlphaBlendOperation);
		Attachment->setWriteMask(Blend.WriteMask);
	}

	Desc->setDepthAttachmentPixelFormat(Config.DepthAttachmentFormat);
	Desc->setStencilAttachmentPixelFormat(Config.StencilAttachmentFormat);

	Desc->setSampleCount(Config.SampleCount);
	Desc->setAlphaToCoverageEnabled(Config.bAlphaToCoverageEnabled);
	Desc->setAlphaToOneEnabled(Config.bAlphaToOneEnabled);

	if (Config.VertexDescriptor)
	{
		Desc->setVertexDescriptor(Config.VertexDescriptor);
	}

	if (Config.VertexLinkedShaders.Num() > 0)
	{
		TArray<MTLFunctionPtr> FunctionPtrs;
		for (const FMetalShaderReference& ShaderRef : Config.VertexLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				FMetalFunctionResult FuncResult = GetFunction(ShaderRef.Library, ShaderRef.GetFunctionNameNS(), false);
				if (FuncResult.bSuccess)
				{
					FunctionPtrs.Add(FuncResult.Function);
				}
			}
		}

		if (FunctionPtrs.Num() > 0)
		{
			TArray<MTL::Function*> RawPtrs;
			for (const MTLFunctionPtr& Ptr : FunctionPtrs)
			{
				RawPtrs.Add(Ptr.get());
			}

			MTL::LinkedFunctions* VertexLinkedFunctions = MTL::LinkedFunctions::alloc()->init();
			NS::Array* FunctionArray = NS::Array::array((NS::Object**)RawPtrs.GetData(), RawPtrs.Num());
			VertexLinkedFunctions->setFunctions(FunctionArray);
			Desc->setVertexLinkedFunctions(VertexLinkedFunctions);
			VertexLinkedFunctions->release();
		}
	}

	if (Config.FragmentLinkedShaders.Num() > 0)
	{
		TArray<MTLFunctionPtr> FunctionPtrs;
		for (const FMetalShaderReference& ShaderRef : Config.FragmentLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				FMetalFunctionResult FuncResult = GetFunction(ShaderRef.Library, ShaderRef.GetFunctionNameNS(), false);
				if (FuncResult.bSuccess)
				{
					FunctionPtrs.Add(FuncResult.Function);
				}
			}
		}

		if (FunctionPtrs.Num() > 0)
		{
			TArray<MTL::Function*> RawPtrs;
			for (const MTLFunctionPtr& Ptr : FunctionPtrs)
			{
				RawPtrs.Add(Ptr.get());
			}

			MTL::LinkedFunctions* FragmentLinkedFunctions = MTL::LinkedFunctions::alloc()->init();
			NS::Array* FunctionArray = NS::Array::array((NS::Object**)RawPtrs.GetData(), RawPtrs.Num());
			FragmentLinkedFunctions->setFunctions(FunctionArray);
			Desc->setFragmentLinkedFunctions(FragmentLinkedFunctions);
			FragmentLinkedFunctions->release();
		}
	}

	if (Device.SupportsFeature(EMetalFeaturesLayeredRendering))
	{
		Desc->setInputPrimitiveTopology(Config.InputPrimitiveTopology);
	}

	if (Config.BinaryArchive)
	{
		Desc->setBinaryArchives(NS::Array::array(Config.BinaryArchive));
	}

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
	}

	if (Config.bEnableShaderValidation)
	{
		Desc->setShaderValidation(MTL::ShaderValidationEnabled);
	}

	if (Config.VertexImmutableBuffers != 0 || Config.VertexSideTableBinding >= 0)
	{
		MTL::PipelineBufferDescriptorArray* VertexBuffers = Desc->vertexBuffers();
		uint32 ImmutableBuffers = Config.VertexImmutableBuffers;
		while (ImmutableBuffers)
		{
			uint32 Index = __builtin_ctz(ImmutableBuffers);
			ImmutableBuffers &= ~(1 << Index);
			if (Index < ML_MaxBuffers)
			{
				VertexBuffers->object(Index)->setMutability(MTL::MutabilityImmutable);
			}
		}
		if (Config.VertexSideTableBinding >= 0 && Config.VertexSideTableBinding < ML_MaxBuffers)
		{
			VertexBuffers->object(Config.VertexSideTableBinding)->setMutability(MTL::MutabilityImmutable);
		}
	}

	if (Config.FragmentImmutableBuffers != 0 || Config.FragmentSideTableBinding >= 0)
	{
		MTL::PipelineBufferDescriptorArray* FragmentBuffers = Desc->fragmentBuffers();
		uint32 ImmutableBuffers = Config.FragmentImmutableBuffers;
		while (ImmutableBuffers)
		{
			uint32 Index = __builtin_ctz(ImmutableBuffers);
			ImmutableBuffers &= ~(1 << Index);
			if (Index < ML_MaxBuffers)
			{
				FragmentBuffers->object(Index)->setMutability(MTL::MutabilityImmutable);
			}
		}
		if (Config.FragmentSideTableBinding >= 0 && Config.FragmentSideTableBinding < ML_MaxBuffers)
		{
			FragmentBuffers->object(Config.FragmentSideTableBinding)->setMutability(MTL::MutabilityImmutable);
		}
	}
}

FMetalPipelineResult FMetal3Compiler::CreateRenderPipeline(const FMetalRenderPipelineConfig& Config,
														   MTL::PipelineOption Options)
{
	FMetalPipelineResult Result;

	MTL::RenderPipelineDescriptor* Desc = MTL::RenderPipelineDescriptor::alloc()->init();
	check(Desc);

	NS::Error* FuncError = nullptr;

	if (!Config.VertexShader.IsValid())
	{
		UE_LOG(LogMetal, Error, TEXT("CreateRenderPipeline: Invalid vertex shader reference - Library=%p, FunctionName='%s'"),
			Config.VertexShader.Library.get(),
			*Config.VertexShader.FunctionName);
		Desc->release();
		return Result;
	}

	MTLFunctionPtr VertexFunc = GetFunctionFromReference(Config.VertexShader, &FuncError);
	if (!VertexFunc)
	{
		UE_LOG(LogMetal, Error, TEXT("CreateRenderPipeline: Failed to get vertex function from library for '%s'"),
			*Config.VertexShader.FunctionName);
		Result.Error = FuncError;
		Desc->release();
		return Result;
	}
	Desc->setVertexFunction(VertexFunc.get());

	if (Config.FragmentShader.IsValid())
	{
		MTLFunctionPtr FragmentFunc = GetFunctionFromReference(Config.FragmentShader, &FuncError);
		if (!FragmentFunc)
		{
			Result.Error = FuncError;
			Desc->release();
			return Result;
		}
		Desc->setFragmentFunction(FragmentFunc.get());
	}

	ConfigureDescriptor(Desc, Config);

	// Harvesting hook - call after descriptor configured, before PSO creation
	if (Config.Harvester)
	{
		Config.Harvester->HarvestRenderPipeline(Desc);
	}

	MTL::RenderPipelineReflection* Reflection = nullptr;
	Result.RenderPipeline = NS::TransferPtr(
		Device.GetDevice()->newRenderPipelineState(Desc, Options, &Reflection, &Result.Error));

	if (Reflection)
	{
		Result.RenderReflection = NS::RetainPtr(Reflection);
	}

	Result.bSuccess = (Result.RenderPipeline.get() != nullptr);

	Desc->release();
	return Result;
}

void FMetal3Compiler::ConfigureDescriptor(MTL::ComputePipelineDescriptor* Desc, const FMetalComputePipelineConfig& Config)
{
	if (Config.MaxTotalThreadsPerThreadgroup > 0)
	{
		Desc->setMaxTotalThreadsPerThreadgroup(Config.MaxTotalThreadsPerThreadgroup);
	}

	if (Config.BinaryArchive)
	{
		Desc->setBinaryArchives(NS::Array::array(Config.BinaryArchive));
	}

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
	}

	if (Config.bEnableShaderValidation)
	{
		Desc->setShaderValidation(MTL::ShaderValidationEnabled);
	}

	if (Config.ImmutableBuffers != 0 || Config.SideTableBinding >= 0)
	{
		MTL::PipelineBufferDescriptorArray* Buffers = Desc->buffers();
		uint32 ImmutableBuffers = Config.ImmutableBuffers;
		while (ImmutableBuffers)
		{
			uint32 Index = __builtin_ctz(ImmutableBuffers);
			ImmutableBuffers &= ~(1 << Index);
			if (Index < ML_MaxBuffers)
			{
				Buffers->object(Index)->setMutability(MTL::MutabilityImmutable);
			}
		}
		if (Config.SideTableBinding >= 0 && Config.SideTableBinding < ML_MaxBuffers)
		{
			Buffers->object(Config.SideTableBinding)->setMutability(MTL::MutabilityImmutable);
		}
	}

	// Linked functions (ray tracing / callable). Resolve refs to MTL::Function and attach as
	// MTL::LinkedFunctions — the Metal 3 mechanism that lets the PSO vend visible/intersection
	// function tables. Mirrors the render-stage linked-function path above.
	if (Config.LinkedShaders.Num() > 0 || Config.BinaryLinkedShaders.Num() > 0)
	{
		// FuncResult owns the only reference; keep the smart pointers alive until setFunctions copies them.
		TArray<MTLFunctionPtr> Keepalive;
		auto Resolve = [this, &Keepalive](const TArray<FMetalShaderReference>& Refs, TArray<MTL::Function*>& OutRaw)
		{
			for (const FMetalShaderReference& Ref : Refs)
			{
				if (Ref.IsValid())
				{
					FMetalFunctionResult FuncResult = GetFunction(Ref.Library, Ref.GetFunctionNameNS(), false);
					if (FuncResult.bSuccess)
					{
						Keepalive.Add(FuncResult.Function);
						OutRaw.Add(FuncResult.Function.get());
					}
				}
			}
		};

		TArray<MTL::Function*> VisibleRaw, BinaryRaw;
		Resolve(Config.LinkedShaders, VisibleRaw);
		Resolve(Config.BinaryLinkedShaders, BinaryRaw);

		MTL::LinkedFunctions* LinkedFunctions = MTL::LinkedFunctions::alloc()->init();
		if (VisibleRaw.Num() > 0)
		{
			LinkedFunctions->setFunctions(NS::Array::array((NS::Object**)VisibleRaw.GetData(), VisibleRaw.Num()));
		}
		if (BinaryRaw.Num() > 0)
		{
			LinkedFunctions->setBinaryFunctions(NS::Array::array((NS::Object**)BinaryRaw.GetData(), BinaryRaw.Num()));
		}
		Desc->setSupportAddingBinaryFunctions(true);
		Desc->setLinkedFunctions(LinkedFunctions);
		LinkedFunctions->release();
	}

	if (Config.MaxCallStackDepth > 0)
	{
		Desc->setMaxCallStackDepth(Config.MaxCallStackDepth);
	}
}

FMetalPipelineResult FMetal3Compiler::CreateComputePipeline(const FMetalComputePipelineConfig& Config,
															MTL::PipelineOption Options)
{
	FMetalPipelineResult Result;

	if (!Config.ComputeShader.IsValid())
	{
		return Result;
	}

	MTL::ComputePipelineDescriptor* Desc = MTL::ComputePipelineDescriptor::alloc()->init();
	check(Desc);

	NS::Error* FuncError = nullptr;
	MTLFunctionPtr ComputeFunc = GetFunctionFromReference(Config.ComputeShader, &FuncError);
	if (!ComputeFunc)
	{
		Result.Error = FuncError;
		Desc->release();
		return Result;
	}
	Desc->setComputeFunction(ComputeFunc.get());

	ConfigureDescriptor(Desc, Config);

	if (Config.Harvester)
	{
		Config.Harvester->HarvestComputePipeline(Desc);
	}

	MTL::ComputePipelineReflection* Reflection = nullptr;
	Result.ComputePipeline = NS::TransferPtr(
		Device.GetDevice()->newComputePipelineState(Desc, Options, &Reflection, &Result.Error));

	if (Reflection)
	{
		Result.ComputeReflection = NS::RetainPtr(Reflection);
	}

	Result.bSuccess = (Result.ComputePipeline.get() != nullptr);

	Desc->release();
	return Result;
}

#if PLATFORM_SUPPORTS_MESH_SHADERS
void FMetal3Compiler::ConfigureDescriptor(MTL::MeshRenderPipelineDescriptor* Desc, const FMetalMeshRenderPipelineConfig& Config)
{
	// Color attachments: identical to the render-pipeline path
	MTL::RenderPipelineColorAttachmentDescriptorArray* ColorAttachments = Desc->colorAttachments();
	for (uint32 i = 0; i < Config.NumColorAttachments; ++i)
	{
		MTL::RenderPipelineColorAttachmentDescriptor* Attachment = ColorAttachments->object(i);
		Attachment->setPixelFormat(Config.ColorFormats[i]);

		const FMetalBlendStateConfig& Blend = Config.BlendStates[i];
		Attachment->setBlendingEnabled(Blend.bBlendingEnabled);
		Attachment->setSourceRGBBlendFactor(Blend.SourceRGBBlendFactor);
		Attachment->setDestinationRGBBlendFactor(Blend.DestRGBBlendFactor);
		Attachment->setRgbBlendOperation(Blend.RGBBlendOperation);
		Attachment->setSourceAlphaBlendFactor(Blend.SourceAlphaBlendFactor);
		Attachment->setDestinationAlphaBlendFactor(Blend.DestAlphaBlendFactor);
		Attachment->setAlphaBlendOperation(Blend.AlphaBlendOperation);
		Attachment->setWriteMask(Blend.WriteMask);
	}

	Desc->setDepthAttachmentPixelFormat(Config.DepthAttachmentFormat);
	Desc->setStencilAttachmentPixelFormat(Config.StencilAttachmentFormat);

	Desc->setRasterSampleCount(Config.SampleCount);
	Desc->setAlphaToCoverageEnabled(Config.bAlphaToCoverageEnabled);
	Desc->setAlphaToOneEnabled(Config.bAlphaToOneEnabled);

	if (Config.ObjectLinkedShaders.Num() > 0)
	{
		TArray<MTLFunctionPtr> FunctionPtrs;
		for (const FMetalShaderReference& ShaderRef : Config.ObjectLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				FMetalFunctionResult FuncResult = GetFunction(ShaderRef.Library, ShaderRef.GetFunctionNameNS(), false);
				if (FuncResult.bSuccess)
				{
					FunctionPtrs.Add(FuncResult.Function);
				}
			}
		}

		if (FunctionPtrs.Num() > 0)
		{
			TArray<MTL::Function*> RawPtrs;
			for (const MTLFunctionPtr& Ptr : FunctionPtrs)
			{
				RawPtrs.Add(Ptr.get());
			}

			MTL::LinkedFunctions* ObjectLinkedFunctions = MTL::LinkedFunctions::alloc()->init();
			NS::Array* FunctionArray = NS::Array::array((NS::Object**)RawPtrs.GetData(), RawPtrs.Num());
			ObjectLinkedFunctions->setFunctions(FunctionArray);
			Desc->setObjectLinkedFunctions(ObjectLinkedFunctions);
			ObjectLinkedFunctions->release();
		}
	}

	if (Config.MeshLinkedShaders.Num() > 0)
	{
		TArray<MTLFunctionPtr> FunctionPtrs;
		for (const FMetalShaderReference& ShaderRef : Config.MeshLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				FMetalFunctionResult FuncResult = GetFunction(ShaderRef.Library, ShaderRef.GetFunctionNameNS(), false);
				if (FuncResult.bSuccess)
				{
					FunctionPtrs.Add(FuncResult.Function);
				}
			}
		}

		if (FunctionPtrs.Num() > 0)
		{
			TArray<MTL::Function*> RawPtrs;
			for (const MTLFunctionPtr& Ptr : FunctionPtrs)
			{
				RawPtrs.Add(Ptr.get());
			}

			MTL::LinkedFunctions* MeshLinkedFunctions = MTL::LinkedFunctions::alloc()->init();
			NS::Array* FunctionArray = NS::Array::array((NS::Object**)RawPtrs.GetData(), RawPtrs.Num());
			MeshLinkedFunctions->setFunctions(FunctionArray);
			Desc->setMeshLinkedFunctions(MeshLinkedFunctions);
			MeshLinkedFunctions->release();
		}
	}

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
	}

	if (Config.bEnableShaderValidation)
	{
		Desc->setShaderValidation(MTL::ShaderValidationEnabled);
	}
}

FMetalPipelineResult FMetal3Compiler::CreateMeshRenderPipeline(const FMetalMeshRenderPipelineConfig& Config,
															   MTL::PipelineOption Options)
{
	FMetalPipelineResult Result;

	if (!Config.MeshShader.IsValid())
	{
		return Result;
	}

	MTL::MeshRenderPipelineDescriptor* Desc = MTL::MeshRenderPipelineDescriptor::alloc()->init();
	check(Desc);

	NS::Error* FuncError = nullptr;

	if (Config.ObjectShader.IsValid())
	{
		MTLFunctionPtr ObjectFunc = GetFunctionFromReference(Config.ObjectShader, &FuncError);
		if (!ObjectFunc)
		{
			Result.Error = FuncError;
			Desc->release();
			return Result;
		}
		Desc->setObjectFunction(ObjectFunc.get());
	}

	MTLFunctionPtr MeshFunc = GetFunctionFromReference(Config.MeshShader, &FuncError);
	if (!MeshFunc)
	{
		Result.Error = FuncError;
		Desc->release();
		return Result;
	}
	Desc->setMeshFunction(MeshFunc.get());

	if (Config.FragmentShader.IsValid())
	{
		MTLFunctionPtr FragmentFunc = GetFunctionFromReference(Config.FragmentShader, &FuncError);
		if (!FragmentFunc)
		{
			Result.Error = FuncError;
			Desc->release();
			return Result;
		}
		Desc->setFragmentFunction(FragmentFunc.get());
	}

	ConfigureDescriptor(Desc, Config);

	MTL::RenderPipelineReflection* Reflection = nullptr;
	Result.RenderPipeline = NS::TransferPtr(
		Device.GetDevice()->newRenderPipelineState(Desc, Options, &Reflection, &Result.Error));

	if (Reflection)
	{
		Result.RenderReflection = NS::RetainPtr(Reflection);
	}

	Result.bSuccess = (Result.RenderPipeline.get() != nullptr);

	Desc->release();
	return Result;
}
#endif
