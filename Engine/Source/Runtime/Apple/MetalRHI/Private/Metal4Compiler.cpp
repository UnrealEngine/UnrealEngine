// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	Metal4Compiler.cpp: Metal 4 Compiler Implementation.
=============================================================================*/

#include "Metal4Compiler.h"
#include "MetalDevice.h"

FMetal4Compiler::FMetal4Compiler(FMetalDevice& InDevice)
	: Device(InDevice)
	, Compiler(nullptr)
{
	MTL4::CompilerDescriptor* Descriptor = MTL4::CompilerDescriptor::alloc()->init();
	NS::Error* OutError = nullptr;

	Compiler = Device.GetDevice()->newCompiler(Descriptor, &OutError);
	check(Compiler);

	Descriptor->release();

	UE_LOGF(LogMetal, Display, "FMetal4Compiler initialized with MTL4::Compiler");
}

FMetal4Compiler::~FMetal4Compiler()
{
	if (Compiler)
	{
		Compiler->release();
		Compiler = nullptr;
	}
}

MTL::CompileOptions* FMetal4Compiler::CreateCompileOptions(const FMetalCompileOptions& Options)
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

FMetalCompilationResult FMetal4Compiler::CompileLibrary(NS::String* Source, const FMetalCompileOptions& Options)
{
	FMetalCompilationResult Result;

	MTL4::LibraryDescriptor* LibDesc = MTL4::LibraryDescriptor::alloc()->init();
	check(LibDesc);

	MTL::CompileOptions* CompileOpts = CreateCompileOptions(Options);

	LibDesc->setSource(Source);
	LibDesc->setOptions(CompileOpts);

	Result.Library = NS::TransferPtr(Compiler->newLibrary(LibDesc, &Result.Error));
	Result.bSuccess = (Result.Library.get() != nullptr);

	CompileOpts->release();
	LibDesc->release();

	return Result;
}

FMetalCompilationResult FMetal4Compiler::CompileLibrary(dispatch_data_t Data)
{
	FMetalCompilationResult Result;

	// For precompiled binary data, use device's newLibrary method
	// MTL4::LibraryDescriptor is for source compilation only
	Result.Library = NS::TransferPtr(
		Device.GetDevice()->newLibrary(Data, &Result.Error));
	Result.bSuccess = (Result.Library.get() != nullptr);

	return Result;
}

FMetalFunctionResult FMetal4Compiler::GetFunction(MTLLibraryPtr Library,
												  NS::String* FunctionName,
												  bool bCompileToBinary)
{
	FMetalFunctionResult Result;

	MTL::FunctionDescriptor* Descriptor = MTL::FunctionDescriptor::alloc()->init();
	Descriptor->setName(FunctionName);

	if (bCompileToBinary)
	{
		Descriptor->setOptions(MTL::FunctionOptionCompileToBinary);
	}

	Result.Function = NS::TransferPtr(Library->newFunction(Descriptor, &Result.Error));
	Result.bSuccess = (Result.Function.get() != nullptr);

	Descriptor->release();

	return Result;
}

FMetalFunctionResult FMetal4Compiler::GetFunction(MTLLibraryPtr Library, MTL::FunctionDescriptor* Descriptor)
{
	FMetalFunctionResult Result;

	Result.Function = NS::TransferPtr(Library->newFunction(Descriptor, &Result.Error));
	Result.bSuccess = (Result.Function.get() != nullptr);

	return Result;
}

FMetalBinaryFunctionResult FMetal4Compiler::CreateBinaryFunction(MTLLibraryPtr Library, NS::String* FunctionName)
{
	FMetalBinaryFunctionResult Result;
	if (!Library || !FunctionName)
	{
		return Result;
	}

	MTL4::LibraryFunctionDescriptor* FuncDesc = MTL4::LibraryFunctionDescriptor::alloc()->init();
	FuncDesc->setLibrary(Library.get());
	FuncDesc->setName(FunctionName);

	MTL4::BinaryFunctionDescriptor* BinaryDesc = MTL4::BinaryFunctionDescriptor::alloc()->init();
	BinaryDesc->setName(FunctionName);
	BinaryDesc->setFunctionDescriptor(FuncDesc);
	BinaryDesc->setOptions(MTL4::BinaryFunctionOptionNone);

	Result.BinaryFunction = NS::TransferPtr(Compiler->newBinaryFunction(BinaryDesc, nullptr, &Result.Error));
	Result.bSuccess = (Result.BinaryFunction.get() != nullptr);

	BinaryDesc->release();
	FuncDesc->release();

	return Result;
}

void FMetal4Compiler::GetFunctionAsync(MTLLibraryPtr Library,
									   NS::String* FunctionName,
									   TFunction<void(FMetalFunctionResult)> Callback)
{
	NS::SharedPtr<MTL::FunctionDescriptor> Descriptor = NS::TransferPtr(MTL::FunctionDescriptor::alloc()->init());
	Descriptor->setName(FunctionName);

	// Use explicit std::function type to resolve overload ambiguity
	MTL::FunctionCompletionHandlerFunction CompletionHandler =
		[Callback = MoveTemp(Callback), Descriptor](MTL::Function* NewFunction, NS::Error* Error)
		{
			FMetalFunctionResult Result;
			Result.Function = NS::RetainPtr(NewFunction);
			Result.Error = Error;
			Result.bSuccess = (NewFunction != nullptr);

			Callback(MoveTemp(Result));
		};

	Library->newFunction(Descriptor.get(), CompletionHandler);
}

void FMetal4Compiler::GetFunctionAsync(MTLLibraryPtr Library,
									   MTL::FunctionDescriptor* Descriptor,
									   TFunction<void(FMetalFunctionResult)> Callback)
{
	MTL::FunctionCompletionHandlerFunction CompletionHandler =
		[Callback = MoveTemp(Callback)](MTL::Function* NewFunction, NS::Error* Error)
		{
			FMetalFunctionResult Result;
			Result.Function = NS::RetainPtr(NewFunction);
			Result.Error = Error;
			Result.bSuccess = (NewFunction != nullptr);

			Callback(MoveTemp(Result));
		};

	Library->newFunction(Descriptor, CompletionHandler);
}

// Missing stage functions abort Metal validation instead of returning an error.
static bool LibraryContainsFunction(const FMetalShaderReference& Ref)
{
	if (!Ref.IsValid())
	{
		return false;
	}

	MTL::Function* Function = Ref.Library->newFunction(Ref.GetFunctionNameNS());
	if (!Function)
	{
		UE_LOGF(LogMetal, Error, "Metal4 pipeline: function '%ls' not found in library %p '%ls'",
			*Ref.FunctionName,
			Ref.Library.get(),
			Ref.Library->label() ? *NSStringToFString(Ref.Library->label()) : TEXT(""));
		return false;
	}
	Function->release();
	return true;
}

MTL4::FunctionDescriptor* FMetal4Compiler::CreateFunctionDescriptor(const FMetalShaderReference& Ref)
{
	if (!Ref.IsValid())
	{
		return nullptr;
	}

	// For Metal 4, we use LibraryFunctionDescriptor to specify library + name
	// The compiler resolves the function during PSO creation
	MTL4::LibraryFunctionDescriptor* FuncDesc = MTL4::LibraryFunctionDescriptor::alloc()->init();
	FuncDesc->setLibrary(Ref.Library.get());
	FuncDesc->setName(Ref.GetFunctionNameNS());

	// When the shader has specialization constants, wrap the base descriptor in a SpecializedFunctionDescriptor
	// so the MTL4Compiler binds the constants during pipeline build.
	if (Ref.ConstantValues.get())
	{
		MTL4::SpecializedFunctionDescriptor* SpecDesc = MTL4::SpecializedFunctionDescriptor::alloc()->init();
		SpecDesc->setFunctionDescriptor(FuncDesc);
		SpecDesc->setConstantValues(Ref.ConstantValues.get());
		FuncDesc->release();
		return SpecDesc;
	}

	return FuncDesc;
}

void FMetal4Compiler::ConfigureDescriptor(MTL4::RenderPipelineDescriptor* Desc, const FMetalRenderPipelineConfig& Config)
{
	MTL4::RenderPipelineColorAttachmentDescriptorArray* ColorAttachments = Desc->colorAttachments();
	for (uint32 i = 0; i < Config.NumColorAttachments; ++i)
	{
		MTL4::RenderPipelineColorAttachmentDescriptor* Attachment = ColorAttachments->object(i);
		Attachment->setPixelFormat(Config.ColorFormats[i]);

		const FMetalBlendStateConfig& Blend = Config.BlendStates[i];
		// Metal 4 uses BlendState enum instead of bool
		Attachment->setBlendingState(Blend.bBlendingEnabled ? MTL4::BlendStateEnabled : MTL4::BlendStateDisabled);
		Attachment->setSourceRGBBlendFactor(Blend.SourceRGBBlendFactor);
		Attachment->setDestinationRGBBlendFactor(Blend.DestRGBBlendFactor);
		Attachment->setRgbBlendOperation(Blend.RGBBlendOperation);
		Attachment->setSourceAlphaBlendFactor(Blend.SourceAlphaBlendFactor);
		Attachment->setDestinationAlphaBlendFactor(Blend.DestAlphaBlendFactor);
		Attachment->setAlphaBlendOperation(Blend.AlphaBlendOperation);
		Attachment->setWriteMask(Blend.WriteMask);
	}

	Desc->setRasterSampleCount(Config.SampleCount);

	Desc->setAlphaToCoverageState(Config.bAlphaToCoverageEnabled ? MTL4::AlphaToCoverageStateEnabled : MTL4::AlphaToCoverageStateDisabled);
	Desc->setAlphaToOneState(Config.bAlphaToOneEnabled ? MTL4::AlphaToOneStateEnabled : MTL4::AlphaToOneStateDisabled);

	if (Config.VertexDescriptor)
	{
		Desc->setVertexDescriptor(Config.VertexDescriptor);
	}

	// Vertex linked shaders -> MTL4::StaticLinkingDescriptor
	if (Config.VertexLinkedShaders.Num() > 0)
	{
		TArray<MTL4::FunctionDescriptor*> Descriptors;
		for (const FMetalShaderReference& ShaderRef : Config.VertexLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				MTL4::FunctionDescriptor* FuncDesc = CreateFunctionDescriptor(ShaderRef);
				if (FuncDesc)
				{
					Descriptors.Add(FuncDesc);
				}
			}
		}

		if (Descriptors.Num() > 0)
		{
			MTL4::StaticLinkingDescriptor* VertexLinkingDesc = MTL4::StaticLinkingDescriptor::alloc()->init();
			NS::Array* DescriptorArray = NS::Array::array((NS::Object**)Descriptors.GetData(), Descriptors.Num());
			VertexLinkingDesc->setFunctionDescriptors(DescriptorArray);
			Desc->setVertexStaticLinkingDescriptor(VertexLinkingDesc);
			VertexLinkingDesc->release();

			for (MTL4::FunctionDescriptor* FuncDesc : Descriptors)
			{
				FuncDesc->release();
			}
		}
	}

	if (Config.FragmentLinkedShaders.Num() > 0)
	{
		TArray<MTL4::FunctionDescriptor*> Descriptors;
		for (const FMetalShaderReference& ShaderRef : Config.FragmentLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				MTL4::FunctionDescriptor* FuncDesc = CreateFunctionDescriptor(ShaderRef);
				if (FuncDesc)
				{
					Descriptors.Add(FuncDesc);
				}
			}
		}

		if (Descriptors.Num() > 0)
		{
			MTL4::StaticLinkingDescriptor* FragmentLinkingDesc = MTL4::StaticLinkingDescriptor::alloc()->init();
			NS::Array* DescriptorArray = NS::Array::array((NS::Object**)Descriptors.GetData(), Descriptors.Num());
			FragmentLinkingDesc->setFunctionDescriptors(DescriptorArray);
			Desc->setFragmentStaticLinkingDescriptor(FragmentLinkingDesc);
			FragmentLinkingDesc->release();

			for (MTL4::FunctionDescriptor* FuncDesc : Descriptors)
			{
				FuncDesc->release();
			}
		}
	}

	Desc->setInputPrimitiveTopology(Config.InputPrimitiveTopology);

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
	}

	// Opt-in GPU shader validation
	if (Config.bEnableShaderValidation)
	{
		MTL4::PipelineOptions* Options = Desc->options();
		if (Options)
		{
			Options->setShaderValidation(MTL::ShaderValidationEnabled);
		}
	}
}

FMetalPipelineResult FMetal4Compiler::CreateRenderPipeline(const FMetalRenderPipelineConfig& Config,
														   MTL::PipelineOption Options)
{
	FMetalPipelineResult Result;

	// Vertex shader is required for standard render pipelines
	if (!Config.VertexShader.IsValid())
	{
		UE_LOGF(LogMetal, Error, "CreateRenderPipeline (Metal4): Invalid vertex shader reference - Library=%p, FunctionName='%ls'",
			Config.VertexShader.Library.get(),
			*Config.VertexShader.FunctionName);
		return Result;
	}

	MTL4::RenderPipelineDescriptor* Desc = MTL4::RenderPipelineDescriptor::alloc()->init();
	check(Desc);

	MTL4::FunctionDescriptor* VertexFuncDesc = LibraryContainsFunction(Config.VertexShader) ? CreateFunctionDescriptor(Config.VertexShader) : nullptr;
	if (!VertexFuncDesc)
	{
		UE_LOGF(LogMetal, Error, "CreateRenderPipeline (Metal4): Failed to create vertex function descriptor for '%ls'",
			*Config.VertexShader.FunctionName);
		Desc->release();
		return Result;
	}
	Desc->setVertexFunctionDescriptor(VertexFuncDesc);

	MTL4::FunctionDescriptor* FragmentFuncDesc = nullptr;
	if (Config.FragmentShader.IsValid())
	{
		FragmentFuncDesc = LibraryContainsFunction(Config.FragmentShader) ? CreateFunctionDescriptor(Config.FragmentShader) : nullptr;
		if (!FragmentFuncDesc)
		{
			UE_LOGF(LogMetal, Error, "CreateRenderPipeline (Metal4): Failed to create fragment function descriptor for '%ls'",
				*Config.FragmentShader.FunctionName);
			VertexFuncDesc->release();
			Desc->release();
			return Result;
		}
		Desc->setFragmentFunctionDescriptor(FragmentFuncDesc);
	}

	ConfigureDescriptor(Desc, Config);

	Result.RenderPipeline = NS::TransferPtr(Compiler->newRenderPipelineState(Desc, nullptr, &Result.Error));
	Result.bSuccess = (Result.RenderPipeline.get() != nullptr);

	if (VertexFuncDesc)
	{
		VertexFuncDesc->release();
	}
	if (FragmentFuncDesc)
	{
		FragmentFuncDesc->release();
	}
	Desc->release();

	return Result;
}

void FMetal4Compiler::ConfigureDescriptor(MTL4::ComputePipelineDescriptor* Desc, const FMetalComputePipelineConfig& Config)
{
	if (Config.MaxTotalThreadsPerThreadgroup > 0)
	{
		Desc->setMaxTotalThreadsPerThreadgroup(Config.MaxTotalThreadsPerThreadgroup);
	}

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
	}

	if (Config.bEnableShaderValidation)
	{
		MTL4::PipelineOptions* Options = Desc->options();
		if (Options)
		{
			Options->setShaderValidation(MTL::ShaderValidationEnabled);
		}
	}

	// Linked functions (ray tracing / callable). Metal 4 registers them via a static linking
	// descriptor of function descriptors — the equivalent of Metal 3's MTL::LinkedFunctions and
	// what lets the resulting pipeline vend visible/intersection function tables.
	if (Config.LinkedShaders.Num() > 0)
	{
		TArray<MTL4::FunctionDescriptor*> FuncDescs;
		FuncDescs.Reserve(Config.LinkedShaders.Num());
		for (const FMetalShaderReference& Ref : Config.LinkedShaders)
		{
			if (MTL4::FunctionDescriptor* FuncDesc = CreateFunctionDescriptor(Ref))
			{
				FuncDescs.Add(FuncDesc);
			}
		}

		if (FuncDescs.Num() > 0)
		{
			MTL4::StaticLinkingDescriptor* StaticLinking = MTL4::StaticLinkingDescriptor::alloc()->init();
			StaticLinking->setFunctionDescriptors(NS::Array::array((NS::Object**)FuncDescs.GetData(), FuncDescs.Num()));
			Desc->setStaticLinkingDescriptor(StaticLinking);
			StaticLinking->release();

			// CreateFunctionDescriptor returns +1 objects; the descriptor retained them above.
			for (MTL4::FunctionDescriptor* FuncDesc : FuncDescs)
			{
				FuncDesc->release();
			}
		}
	}

	if (Config.BinaryLinkedShaders.Num() > 0)
	{
		Desc->setSupportBinaryLinking(true);
	}
}

MTL4::PipelineStageDynamicLinkingDescriptor* FMetal4Compiler::CreateDynamicLinkingDescriptor(const FMetalComputePipelineConfig& Config)
{
	TArray<MTL4::BinaryFunction*> BinaryFunctions;
	BinaryFunctions.Reserve(Config.BinaryLinkedShaders.Num());
	for (const FMetalShaderReference& Ref : Config.BinaryLinkedShaders)
	{
		if (Ref.BinaryFunction)
		{
			BinaryFunctions.Add(Ref.BinaryFunction.get());
		}
	}

	if (BinaryFunctions.Num() == 0 && Config.MaxCallStackDepth == 0)
	{
		return nullptr;
	}

	MTL4::PipelineStageDynamicLinkingDescriptor* DynamicLinking = MTL4::PipelineStageDynamicLinkingDescriptor::alloc()->init();
	if (BinaryFunctions.Num() > 0)
	{
		DynamicLinking->setBinaryLinkedFunctions(NS::Array::array((NS::Object**)BinaryFunctions.GetData(), BinaryFunctions.Num()));
	}
	// Metal 4 keeps maxCallStackDepth on the dynamic linking descriptor, not the pipeline descriptor as Metal 3 does.
	if (Config.MaxCallStackDepth > 0)
	{
		DynamicLinking->setMaxCallStackDepth(Config.MaxCallStackDepth);
	}
	return DynamicLinking;
}

FMetalPipelineResult FMetal4Compiler::CreateComputePipeline(const FMetalComputePipelineConfig& Config,
															MTL::PipelineOption Options)
{
	FMetalPipelineResult Result;

	if (!Config.ComputeShader.IsValid())
	{
		return Result;
	}

	MTL4::ComputePipelineDescriptor* Desc = MTL4::ComputePipelineDescriptor::alloc()->init();
	check(Desc);

	MTL4::FunctionDescriptor* ComputeFuncDesc = LibraryContainsFunction(Config.ComputeShader) ? CreateFunctionDescriptor(Config.ComputeShader) : nullptr;
	if (!ComputeFuncDesc)
	{
		Desc->release();
		return Result;
	}
	Desc->setComputeFunctionDescriptor(ComputeFuncDesc);

	ConfigureDescriptor(Desc, Config);

	// Binary functions are machine code, so they link through the dynamic linking descriptor rather than the static one.
	MTL4::PipelineStageDynamicLinkingDescriptor* DynamicLinking = CreateDynamicLinkingDescriptor(Config);
	if (DynamicLinking)
	{
		Result.ComputePipeline = NS::TransferPtr(
			Compiler->newComputePipelineState(Desc, DynamicLinking, nullptr, &Result.Error));
		DynamicLinking->release();
	}
	else
	{
		Result.ComputePipeline = NS::TransferPtr(
			Compiler->newComputePipelineState(Desc, nullptr, &Result.Error));
	}
	Result.bSuccess = (Result.ComputePipeline.get() != nullptr);

	ComputeFuncDesc->release();
	Desc->release();

	return Result;
}

#if PLATFORM_SUPPORTS_MESH_SHADERS
void FMetal4Compiler::ConfigureDescriptor(MTL4::MeshRenderPipelineDescriptor* Desc, const FMetalMeshRenderPipelineConfig& Config)
{
	MTL4::RenderPipelineColorAttachmentDescriptorArray* ColorAttachments = Desc->colorAttachments();
	for (uint32 i = 0; i < Config.NumColorAttachments; ++i)
	{
		MTL4::RenderPipelineColorAttachmentDescriptor* Attachment = ColorAttachments->object(i);
		Attachment->setPixelFormat(Config.ColorFormats[i]);

		const FMetalBlendStateConfig& Blend = Config.BlendStates[i];
		Attachment->setBlendingState(Blend.bBlendingEnabled ? MTL4::BlendStateEnabled : MTL4::BlendStateDisabled);
		Attachment->setSourceRGBBlendFactor(Blend.SourceRGBBlendFactor);
		Attachment->setDestinationRGBBlendFactor(Blend.DestRGBBlendFactor);
		Attachment->setRgbBlendOperation(Blend.RGBBlendOperation);
		Attachment->setSourceAlphaBlendFactor(Blend.SourceAlphaBlendFactor);
		Attachment->setDestinationAlphaBlendFactor(Blend.DestAlphaBlendFactor);
		Attachment->setAlphaBlendOperation(Blend.AlphaBlendOperation);
		Attachment->setWriteMask(Blend.WriteMask);
	}

	Desc->setRasterSampleCount(Config.SampleCount);
	Desc->setAlphaToCoverageState(Config.bAlphaToCoverageEnabled ? MTL4::AlphaToCoverageStateEnabled : MTL4::AlphaToCoverageStateDisabled);
	Desc->setAlphaToOneState(Config.bAlphaToOneEnabled ? MTL4::AlphaToOneStateEnabled : MTL4::AlphaToOneStateDisabled);

	// Linked shaders for object stage - create MTL4::StaticLinkingDescriptor from shader references
	if (Config.ObjectLinkedShaders.Num() > 0)
	{
		TArray<MTL4::FunctionDescriptor*> Descriptors;
		for (const FMetalShaderReference& ShaderRef : Config.ObjectLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				MTL4::FunctionDescriptor* FuncDesc = CreateFunctionDescriptor(ShaderRef);
				if (FuncDesc)
				{
					Descriptors.Add(FuncDesc);
				}
			}
		}

		if (Descriptors.Num() > 0)
		{
			MTL4::StaticLinkingDescriptor* ObjectLinkingDesc = MTL4::StaticLinkingDescriptor::alloc()->init();
			NS::Array* DescriptorArray = NS::Array::array((NS::Object**)Descriptors.GetData(), Descriptors.Num());
			ObjectLinkingDesc->setFunctionDescriptors(DescriptorArray);
			Desc->setObjectStaticLinkingDescriptor(ObjectLinkingDesc);
			ObjectLinkingDesc->release();

			for (MTL4::FunctionDescriptor* FuncDesc : Descriptors)
			{
				FuncDesc->release();
			}
		}
	}

	// Mesh linked shaders -> MTL4::StaticLinkingDescriptor
	if (Config.MeshLinkedShaders.Num() > 0)
	{
		TArray<MTL4::FunctionDescriptor*> Descriptors;
		for (const FMetalShaderReference& ShaderRef : Config.MeshLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				MTL4::FunctionDescriptor* FuncDesc = CreateFunctionDescriptor(ShaderRef);
				if (FuncDesc)
				{
					Descriptors.Add(FuncDesc);
				}
			}
		}

		if (Descriptors.Num() > 0)
		{
			MTL4::StaticLinkingDescriptor* MeshLinkingDesc = MTL4::StaticLinkingDescriptor::alloc()->init();
			NS::Array* DescriptorArray = NS::Array::array((NS::Object**)Descriptors.GetData(), Descriptors.Num());
			MeshLinkingDesc->setFunctionDescriptors(DescriptorArray);
			Desc->setMeshStaticLinkingDescriptor(MeshLinkingDesc);
			MeshLinkingDesc->release();

			for (MTL4::FunctionDescriptor* FuncDesc : Descriptors)
			{
				FuncDesc->release();
			}
		}
	}

	// Fragment linked shaders -> MTL4::StaticLinkingDescriptor
	if (Config.FragmentLinkedShaders.Num() > 0)
	{
		TArray<MTL4::FunctionDescriptor*> Descriptors;
		for (const FMetalShaderReference& ShaderRef : Config.FragmentLinkedShaders)
		{
			if (ShaderRef.IsValid())
			{
				MTL4::FunctionDescriptor* FuncDesc = CreateFunctionDescriptor(ShaderRef);
				if (FuncDesc)
				{
					Descriptors.Add(FuncDesc);
				}
			}
		}

		if (Descriptors.Num() > 0)
		{
			MTL4::StaticLinkingDescriptor* FragmentLinkingDesc = MTL4::StaticLinkingDescriptor::alloc()->init();
			NS::Array* DescriptorArray = NS::Array::array((NS::Object**)Descriptors.GetData(), Descriptors.Num());
			FragmentLinkingDesc->setFunctionDescriptors(DescriptorArray);
			Desc->setFragmentStaticLinkingDescriptor(FragmentLinkingDesc);
			FragmentLinkingDesc->release();

			for (MTL4::FunctionDescriptor* FuncDesc : Descriptors)
			{
				FuncDesc->release();
			}
		}
	}

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
	}

	if (Config.bEnableShaderValidation)
	{
		MTL4::PipelineOptions* Options = Desc->options();
		if (Options)
		{
			Options->setShaderValidation(MTL::ShaderValidationEnabled);
		}
	}
}

FMetalPipelineResult FMetal4Compiler::CreateMeshRenderPipeline(const FMetalMeshRenderPipelineConfig& Config,
															   MTL::PipelineOption Options)
{
	FMetalPipelineResult Result;

	if (!Config.MeshShader.IsValid())
	{
		return Result;
	}

	MTL::MeshRenderPipelineDescriptor* Desc = MTL::MeshRenderPipelineDescriptor::alloc()->init();
	check(Desc);

	MTL::Function* ObjectFunc = nullptr;
	MTL::Function* MeshFunc = nullptr;
	MTL::Function* FragmentFunc = nullptr;

	if (Config.ObjectShader.IsValid())
	{
		FMetalFunctionResult FuncResult = GetFunction(Config.ObjectShader.Library, Config.ObjectShader.GetFunctionNameNS(), false);
		if (FuncResult.bSuccess)
		{
			ObjectFunc = FuncResult.Function.get();
			Desc->setObjectFunction(ObjectFunc);
		}
	}

	{
		FMetalFunctionResult FuncResult = GetFunction(Config.MeshShader.Library, Config.MeshShader.GetFunctionNameNS(), false);
		if (!FuncResult.bSuccess)
		{
			Result.Error = FuncResult.Error;
			Desc->release();
			return Result;
		}
		MeshFunc = FuncResult.Function.get();
		Desc->setMeshFunction(MeshFunc);
	}

	if (Config.FragmentShader.IsValid())
	{
		FMetalFunctionResult FuncResult = GetFunction(Config.FragmentShader.Library, Config.FragmentShader.GetFunctionNameNS(), false);
		if (FuncResult.bSuccess)
		{
			FragmentFunc = FuncResult.Function.get();
			Desc->setFragmentFunction(FragmentFunc);
		}
	}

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

	Desc->setRasterSampleCount(Config.SampleCount);
	Desc->setAlphaToCoverageEnabled(Config.bAlphaToCoverageEnabled);
	Desc->setAlphaToOneEnabled(Config.bAlphaToOneEnabled);

	if (Config.Label)
	{
		Desc->setLabel(Config.Label);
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
#endif
