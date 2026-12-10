// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCompiler.h: Metal Compiler Abstraction Interface.

	Provides a unified interface for shader compilation and pipeline state
	creation that works with both Metal 3 and Metal 4 APIs.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "MetalThirdParty.h"

class FMetalDevice;

/**
 * Reference to a shader function within a library.
 * Used for high-level pipeline creation without exposing Metal version-specific types.
 *
 * Note: FunctionName is stored as FString to ensure proper lifetime management.
 * NS::String* from GetFunctionNameNS() may be autoreleased and invalid by the
 * time Metal 4 uses it in pipeline creation.
 */
/** Shared owner for an MTL::FunctionConstantValues* — released when the last reference drops. */
typedef NS::SharedPtr<MTL::FunctionConstantValues> MTLFunctionConstantValuesPtr;

/** Metal 4 visible/intersection function precompiled to GPU machine code for binary linking. */
typedef NS::SharedPtr<MTL4::BinaryFunction> MTL4BinaryFunctionPtr;

struct FMetalShaderReference
{
	MTLLibraryPtr Library;
	FString FunctionName;
	/** Optional function-constant values for specialization. Empty when the shader has no spec consts. */
	MTLFunctionConstantValuesPtr ConstantValues;
	/** Metal 4 only: when set, the pipeline links this binary instead of compiling Library + FunctionName. */
	MTL4BinaryFunctionPtr BinaryFunction;

	FMetalShaderReference() = default;

	FMetalShaderReference(MTLLibraryPtr InLibrary, const FString& InFunctionName)
		: Library(InLibrary)
		, FunctionName(InFunctionName)
	{}

	FMetalShaderReference(MTLLibraryPtr InLibrary, NS::String* InFunctionName)
		: Library(InLibrary)
		, FunctionName(InFunctionName ? NSStringToFString(InFunctionName) : FString())
	{}

	bool IsValid() const { return Library.get() != nullptr && !FunctionName.IsEmpty(); }

	/** Get function name as NS::String for Metal API calls. Caller must ensure proper autorelease pool scope. */
	NS::String* GetFunctionNameNS() const { return FStringToNSString(FunctionName); }
};

struct FMetalBlendStateConfig
{
	bool bBlendingEnabled = false;
	MTL::BlendFactor SourceRGBBlendFactor = MTL::BlendFactorOne;
	MTL::BlendFactor DestRGBBlendFactor = MTL::BlendFactorZero;
	MTL::BlendOperation RGBBlendOperation = MTL::BlendOperationAdd;
	MTL::BlendFactor SourceAlphaBlendFactor = MTL::BlendFactorOne;
	MTL::BlendFactor DestAlphaBlendFactor = MTL::BlendFactorZero;
	MTL::BlendOperation AlphaBlendOperation = MTL::BlendOperationAdd;
	MTL::ColorWriteMask WriteMask = MTL::ColorWriteMaskAll;
};

/**
 * High-level render pipeline configuration.
 * Abstracts Metal version-specific pipeline descriptors.
 */
struct FMetalRenderPipelineConfig
{
	// Shader references (library + function name, no function objects)
	FMetalShaderReference VertexShader;
	FMetalShaderReference FragmentShader;

	// Color attachments
	MTL::PixelFormat ColorFormats[8] = {};
	FMetalBlendStateConfig BlendStates[8] = {};
	uint32 NumColorAttachments = 0;

	// Depth/stencil
	MTL::PixelFormat DepthAttachmentFormat = MTL::PixelFormatInvalid;
	MTL::PixelFormat StencilAttachmentFormat = MTL::PixelFormatInvalid;

	// Multisampling
	uint32 SampleCount = 1;

	// Vertex layout
	MTL::VertexDescriptor* VertexDescriptor = nullptr;

	// Rasterization state
	bool bAlphaToCoverageEnabled = false;
	bool bAlphaToOneEnabled = false;
	MTL::PrimitiveTopologyClass InputPrimitiveTopology = MTL::PrimitiveTopologyClassUnspecified;

	// Buffer mutability hints (for optimization)
	uint32 VertexImmutableBuffers = 0;
	uint32 FragmentImmutableBuffers = 0;
	int8 VertexSideTableBinding = -1;
	int8 FragmentSideTableBinding = -1;

	// Binary archive for PSO caching (optional)
	MTL::BinaryArchive* BinaryArchive = nullptr;

	// Linked shaders (for stage-in shaders, geometry emulation, etc.)
	// Each compiler creates the appropriate linked function type from these references:
	// - Metal 3: MTL::LinkedFunctions with MTL::Function objects
	// - Metal 4: MTL4::StaticLinkingDescriptor with MTL4::FunctionDescriptor objects
	TArray<FMetalShaderReference> VertexLinkedShaders;
	TArray<FMetalShaderReference> FragmentLinkedShaders;

	NS::String* Label = nullptr;

	bool bEnableShaderValidation = false;

	// Binary archive harvesting (optional)
	// If provided, called after descriptor configuration, before PSO creation
	class IMetalBinaryArchiveHarvester* Harvester = nullptr;
};

struct FMetalMeshRenderPipelineConfig : public FMetalRenderPipelineConfig
{
	FMetalShaderReference ObjectShader;   // Amplification/Object shader (optional)
	FMetalShaderReference MeshShader;     // Required for mesh pipelines

	// Linked shaders for object/mesh stages
	TArray<FMetalShaderReference> ObjectLinkedShaders;
	TArray<FMetalShaderReference> MeshLinkedShaders;
};

struct FMetalComputePipelineConfig
{
	FMetalShaderReference ComputeShader;

	// Linked functions for ray-tracing / callable compute pipelines. Each compiler builds the
	// appropriate type: Metal 3 -> MTL::LinkedFunctions; Metal 4 -> MTL4::StaticLinkingDescriptor.
	TArray<FMetalShaderReference> LinkedShaders;        // visible (non-binary) linked functions
	TArray<FMetalShaderReference> BinaryLinkedShaders;  // binary linked functions
	uint32 MaxCallStackDepth = 0;                       // ray-tracing recursion depth

	// Thread group configuration
	uint32 MaxTotalThreadsPerThreadgroup = 0;

	// Buffer mutability hints
	uint32 ImmutableBuffers = 0;
	int8 SideTableBinding = -1;

	// Binary archive for PSO caching (optional)
	MTL::BinaryArchive* BinaryArchive = nullptr;

	NS::String* Label = nullptr;

	bool bEnableShaderValidation = false;

	// Allows the pipeline to be set by indirect command buffer commands (native shader bundle dispatch).
	bool bSupportIndirectCommandBuffers = false;

	// Binary archive harvesting (optional)
	// If provided, called after descriptor configuration, before PSO creation
	class IMetalBinaryArchiveHarvester* Harvester = nullptr;
};

/**
 * Interface for binary archive harvesting.
 * Allows pipeline creation to harvest descriptors without
 * coupling the compiler to global harvesting state.
 *
 * The compiler calls these methods after configuring the descriptor
 * but before creating the pipeline state object. This allows the
 * caller to harvest shader functions for binary archive caching.
 */
class IMetalBinaryArchiveHarvester
{
public:
	virtual ~IMetalBinaryArchiveHarvester() = default;

	/** Called after render descriptor is configured, before PSO creation. */
	virtual void HarvestRenderPipeline(const MTL::RenderPipelineDescriptor* Descriptor) = 0;

	/** Called after compute descriptor is configured, before PSO creation. */
	virtual void HarvestComputePipeline(const MTL::ComputePipelineDescriptor* Descriptor) = 0;
};

/** Get the global binary archive harvester for PSO caching. */
extern IMetalBinaryArchiveHarvester* GetMetalBinaryArchiveHarvester();

/** Sets up the PSO binary archive. Call once at device init, before any pipeline compiles. */
extern void InitializeMetalPipelineCache(FMetalDevice& Device);

struct FMetalCompilationResult
{
	MTLLibraryPtr Library;
	NS::Error* Error = nullptr;
	bool bSuccess = false;

	FMetalCompilationResult() = default;

	explicit operator bool() const { return bSuccess; }
};

struct FMetalFunctionResult
{
	MTLFunctionPtr Function;
	NS::Error* Error = nullptr;
	bool bSuccess = false;

	FMetalFunctionResult() = default;

	explicit operator bool() const { return bSuccess; }
};

struct FMetalBinaryFunctionResult
{
	MTL4BinaryFunctionPtr BinaryFunction;
	NS::Error* Error = nullptr;
	bool bSuccess = false;

	FMetalBinaryFunctionResult() = default;

	explicit operator bool() const { return bSuccess; }
};

struct FMetalPipelineResult
{
	MTLRenderPipelineStatePtr RenderPipeline;
	MTLComputePipelineStatePtr ComputePipeline;
	MTLRenderPipelineReflectionPtr RenderReflection;
	MTLComputePipelineReflectionPtr ComputeReflection;
	NS::Error* Error = nullptr;
	bool bSuccess = false;

	FMetalPipelineResult() = default;

	explicit operator bool() const { return bSuccess; }
};

/**
 * Compilation options abstraction.
 * Provides a common interface for specifying compilation settings
 * that maps to both MTL::CompileOptions (Metal 3) and
 * MTL4LibraryDescriptor (Metal 4).
 */
struct FMetalCompileOptions
{
	MTL::LanguageVersion LanguageVersion = MTL::LanguageVersion2_4;
	bool bFastMathEnabled = true;
	bool bPreserveInvariance = false;
	NS::Dictionary* PreprocessorMacros = nullptr;

	FMetalCompileOptions() = default;
};

/**
 * Abstract compiler interface.
 * Implementations provide Metal version-specific compilation logic.
 */
class IMetalCompiler
{
public:
	virtual ~IMetalCompiler() = default;

	//
	// Library Compilation
	//

	/** Compile a library from Metal source code string. */
	virtual FMetalCompilationResult CompileLibrary(
		NS::String* Source,
		const FMetalCompileOptions& Options) = 0;

	/** Compile a library from precompiled bytecode data. */
	virtual FMetalCompilationResult CompileLibrary(
		dispatch_data_t Data) = 0;

	//
	// Function Extraction
	//

	/** Extract a function from a compiled library. */
	virtual FMetalFunctionResult GetFunction(
		MTLLibraryPtr Library,
		NS::String* FunctionName,
		bool bCompileToBinary = false) = 0;

	/** Extract a function using a descriptor for more control. */
	virtual FMetalFunctionResult GetFunction(
		MTLLibraryPtr Library,
		MTL::FunctionDescriptor* Descriptor) = 0;

	/** Precompile a library function to a GPU binary for binary linking. Metal 4 only; Metal 3 reports failure. */
	virtual FMetalBinaryFunctionResult CreateBinaryFunction(
		MTLLibraryPtr Library,
		NS::String* FunctionName)
	{
		return FMetalBinaryFunctionResult();
	}

	//
	// Pipeline State Creation (high-level)
	// These methods take configuration structs and handle Metal version differences internally.
	// Callers should prefer these methods as they don't expose Metal version-specific types.
	//

	/** Create a render pipeline state from a high-level configuration. */
	virtual FMetalPipelineResult CreateRenderPipeline(
		const FMetalRenderPipelineConfig& Config,
		MTL::PipelineOption Options = MTL::PipelineOptionNone) = 0;

	/** Create a compute pipeline state from a high-level configuration. */
	virtual FMetalPipelineResult CreateComputePipeline(
		const FMetalComputePipelineConfig& Config,
		MTL::PipelineOption Options = MTL::PipelineOptionNone) = 0;

#if PLATFORM_SUPPORTS_MESH_SHADERS
	/** Create a mesh render pipeline state from a high-level configuration. */
	virtual FMetalPipelineResult CreateMeshRenderPipeline(
		const FMetalMeshRenderPipelineConfig& Config,
		MTL::PipelineOption Options = MTL::PipelineOptionNone) = 0;
#endif

	//
	// Async Compilation (optional - default implementations call sync versions)
	//

	/** Compile a library asynchronously. */
	virtual void CompileLibraryAsync(
		NS::String* Source,
		const FMetalCompileOptions& Options,
		TFunction<void(FMetalCompilationResult)> Callback)
	{
		// Default: Call synchronous version
		FMetalCompilationResult Result = CompileLibrary(Source, Options);
		Callback(MoveTemp(Result));
	}

	/** Extract a function asynchronously. */
	virtual void GetFunctionAsync(
		MTLLibraryPtr Library,
		NS::String* FunctionName,
		TFunction<void(FMetalFunctionResult)> Callback)
	{
		// Default: Call synchronous version
		FMetalFunctionResult Result = GetFunction(Library, FunctionName, false);
		Callback(MoveTemp(Result));
	}

	/** Extract a function asynchronously using a descriptor for more control (e.g. specialization constants).
	 *  The descriptor is owned by the caller; the implementation must not release it. */
	virtual void GetFunctionAsync(
		MTLLibraryPtr Library,
		MTL::FunctionDescriptor* Descriptor,
		TFunction<void(FMetalFunctionResult)> Callback)
	{
		// Default: Call synchronous descriptor variant
		FMetalFunctionResult Result = GetFunction(Library, Descriptor);
		Callback(MoveTemp(Result));
	}
};
