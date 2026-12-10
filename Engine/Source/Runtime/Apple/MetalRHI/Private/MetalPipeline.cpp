// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalPipeline.cpp: Metal shader pipeline RHI implementation.
=============================================================================*/

#include "MetalPipeline.h"

#if PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#elif PLATFORM_IOS
#include "IOS/IOSSystemIncludes.h"
#endif

#include "MetalRHIPrivate.h"
#include "MetalCompiler.h"
#include "MetalVertexDeclaration.h"
#include "MetalShaderTypes.h"
#include "MetalGraphicsPipelineState.h"
#include "MetalPipeline.h"
#include "MetalShaderResources.h"
#include "MetalProfiler.h"
#include "MetalCommandQueue.h"
#include "MetalCommandBuffer.h"
#include "RenderUtils.h"
#include "Hash/CityHash.h"
#include "Shaders/MetalCompiledShaderKey.h"
#include "Misc/ScopeRWLock.h"
#include "HAL/Event.h"
#if WITH_ENGINE
#include "PSOMetrics.h"
#endif // WITH_ENGINE
#include <objc/runtime.h>

static FMetalRenderPipelineConfig BuildRenderPipelineConfig(
	FMetalDevice& Device,
	FMetalVertexShader* VertexShader,
	FMetalPixelShader* PixelShader,
	const FGraphicsPipelineStateInitializer& Init,
	FMetalBlendState* BlendState,
	MTL::VertexDescriptor* VertexDesc,
	const TArray<FMetalShaderReference>& VertexLinkedShaders,
	MTL::BinaryArchive* BinaryArchive,
	bool bEnableValidation)
{
	FMetalRenderPipelineConfig Config;

	// Shader references
	// Note: GetCompiledFunction() ensures the function is compiled and the library is valid
	if (VertexShader)
	{
		Config.VertexShader.Library = VertexShader->GetLibrary();
		Config.VertexShader.FunctionName = NSStringToFString(VertexShader->GetFunctionNameNS());
		Config.VertexShader.ConstantValues = NS::TransferPtr(
			VertexShader->BuildFunctionConstantValues(Init.BoundShaderState.VertexShaderSpecializationConstants));

		UE_CLOGF(!Config.VertexShader.Library, LogMetal, Error,
			"BuildRenderPipelineConfig: VertexShader Library is null! SourceLen=%u, SourceCRC=%u",
			VertexShader->SourceLen, VertexShader->SourceCRC);
		UE_CLOGF(Config.VertexShader.FunctionName.IsEmpty(), LogMetal, Error,
			"BuildRenderPipelineConfig: VertexShader FunctionName is empty! SourceLen=%u, SourceCRC=%u",
			VertexShader->SourceLen, VertexShader->SourceCRC);
	}

	if (PixelShader)
	{
		Config.FragmentShader.Library = PixelShader->GetLibrary();
		Config.FragmentShader.FunctionName = NSStringToFString(PixelShader->GetFunctionNameNS());
		Config.FragmentShader.ConstantValues = NS::TransferPtr(
			PixelShader->BuildFunctionConstantValues(Init.BoundShaderState.PixelShaderSpecializationConstants));
	}

	Config.NumColorAttachments = Init.ComputeNumValidRenderTargets();
	for (uint32 i = 0; i < Config.NumColorAttachments; ++i)
	{
		EPixelFormat TargetFormat = (EPixelFormat)Init.RenderTargetFormats[i];
		Config.ColorFormats[i] = UEToMetalFormat(Device, TargetFormat, EnumHasAnyFlags(Init.RenderTargetFlags[i], TexCreate_SRGB));

		if (BlendState && TargetFormat != PF_Unknown)
		{
			MTL::RenderPipelineColorAttachmentDescriptor* Blend = BlendState->RenderTargetStates[i].BlendState;
			Config.BlendStates[i].bBlendingEnabled = Blend->isBlendingEnabled();
			Config.BlendStates[i].SourceRGBBlendFactor = Blend->sourceRGBBlendFactor();
			Config.BlendStates[i].DestRGBBlendFactor = Blend->destinationRGBBlendFactor();
			Config.BlendStates[i].RGBBlendOperation = Blend->rgbBlendOperation();
			Config.BlendStates[i].SourceAlphaBlendFactor = Blend->sourceAlphaBlendFactor();
			Config.BlendStates[i].DestAlphaBlendFactor = Blend->destinationAlphaBlendFactor();
			Config.BlendStates[i].AlphaBlendOperation = Blend->alphaBlendOperation();
			Config.BlendStates[i].WriteMask = Blend->writeMask();
		}
		else
		{
			Config.BlendStates[i].bBlendingEnabled = false;
			Config.BlendStates[i].WriteMask = MTL::ColorWriteMaskNone;
		}
	}

	// Depth/stencil format
	switch (Init.DepthStencilTargetFormat)
	{
		case PF_X24_G8:
		case PF_DepthStencil:
		{
			MTL::PixelFormat MetalFormat = (MTL::PixelFormat)GPixelFormats[Init.DepthStencilTargetFormat].PlatformFormat;
			Config.DepthAttachmentFormat = MetalFormat;
			Config.StencilAttachmentFormat = MetalFormat;
			break;
		}
		case PF_ShadowDepth:
		case PF_D24:
		{
			Config.DepthAttachmentFormat = (MTL::PixelFormat)GPixelFormats[Init.DepthStencilTargetFormat].PlatformFormat;
			Config.StencilAttachmentFormat = MTL::PixelFormatInvalid;
			break;
		}
		case PF_Unknown:
		default:
		{
			Config.DepthAttachmentFormat = MTL::PixelFormatInvalid;
			Config.StencilAttachmentFormat = MTL::PixelFormatInvalid;
			break;
		}
	}

	static bool bAllowMSAA = AllowMSAA();
	Config.SampleCount = bAllowMSAA ? FMath::Max(Init.NumSamples, (uint16)1u) : 1u;

	Config.bAlphaToCoverageEnabled = Config.SampleCount > 1 && BlendState && BlendState->bUseAlphaToCoverage;

	Config.VertexDescriptor = VertexDesc;

	if (Device.SupportsFeature(EMetalFeaturesLayeredRendering))
	{
		Config.InputPrimitiveTopology = TranslatePrimitiveTopology(Init.PrimitiveType);
	}

	if (VertexShader)
	{
		Config.VertexImmutableBuffers = VertexShader->Bindings.ConstantBuffers | VertexShader->Bindings.ArgumentBuffers;
		Config.VertexSideTableBinding = VertexShader->SideTableBinding;
	}

	if (PixelShader)
	{
		Config.FragmentImmutableBuffers = PixelShader->Bindings.ConstantBuffers | PixelShader->Bindings.ArgumentBuffers;
		Config.FragmentSideTableBinding = PixelShader->SideTableBinding;
	}

	Config.VertexLinkedShaders = VertexLinkedShaders;

	Config.BinaryArchive = BinaryArchive;

	Config.bEnableShaderValidation = bEnableValidation;

	return Config;
}

#if PLATFORM_SUPPORTS_MESH_SHADERS || PLATFORM_SUPPORTS_GEOMETRY_SHADERS

static FMetalMeshRenderPipelineConfig BuildMeshRenderPipelineConfig(
	FMetalDevice& Device,
	FMetalPixelShader* PixelShader,
	const FGraphicsPipelineStateInitializer& Init,
	FMetalBlendState* BlendState,
	const TArray<FMetalShaderReference>& ObjectLinkedShaders,
	MTL::BinaryArchive* BinaryArchive,
	bool bEnableValidation)
{
	FMetalMeshRenderPipelineConfig Config;

	if (PixelShader)
	{
		Config.FragmentShader.Library = PixelShader->GetLibrary();
		Config.FragmentShader.FunctionName = NSStringToFString(PixelShader->GetFunctionNameNS());
		Config.FragmentShader.ConstantValues = NS::TransferPtr(
			PixelShader->BuildFunctionConstantValues(Init.BoundShaderState.PixelShaderSpecializationConstants));

		Config.FragmentImmutableBuffers = PixelShader->Bindings.ConstantBuffers | PixelShader->Bindings.ArgumentBuffers;
		Config.FragmentSideTableBinding = PixelShader->SideTableBinding;
	}

	Config.NumColorAttachments = Init.ComputeNumValidRenderTargets();
	for (uint32 i = 0; i < Config.NumColorAttachments; ++i)
	{
		EPixelFormat TargetFormat = (EPixelFormat)Init.RenderTargetFormats[i];
		Config.ColorFormats[i] = UEToMetalFormat(Device, TargetFormat, EnumHasAnyFlags(Init.RenderTargetFlags[i], TexCreate_SRGB));

		if (BlendState && TargetFormat != PF_Unknown)
		{
			MTL::RenderPipelineColorAttachmentDescriptor* Blend = BlendState->RenderTargetStates[i].BlendState;
			Config.BlendStates[i].bBlendingEnabled = Blend->isBlendingEnabled();
			Config.BlendStates[i].SourceRGBBlendFactor = Blend->sourceRGBBlendFactor();
			Config.BlendStates[i].DestRGBBlendFactor = Blend->destinationRGBBlendFactor();
			Config.BlendStates[i].RGBBlendOperation = Blend->rgbBlendOperation();
			Config.BlendStates[i].SourceAlphaBlendFactor = Blend->sourceAlphaBlendFactor();
			Config.BlendStates[i].DestAlphaBlendFactor = Blend->destinationAlphaBlendFactor();
			Config.BlendStates[i].AlphaBlendOperation = Blend->alphaBlendOperation();
			Config.BlendStates[i].WriteMask = Blend->writeMask();
		}
		else
		{
			Config.BlendStates[i].bBlendingEnabled = false;
			Config.BlendStates[i].WriteMask = MTL::ColorWriteMaskNone;
		}
	}

	switch (Init.DepthStencilTargetFormat)
	{
		case PF_X24_G8:
		case PF_DepthStencil:
		{
			MTL::PixelFormat MetalFormat = (MTL::PixelFormat)GPixelFormats[Init.DepthStencilTargetFormat].PlatformFormat;
			Config.DepthAttachmentFormat = MetalFormat;
			Config.StencilAttachmentFormat = MetalFormat;
			break;
		}
		case PF_ShadowDepth:
		case PF_D24:
		{
			Config.DepthAttachmentFormat = (MTL::PixelFormat)GPixelFormats[Init.DepthStencilTargetFormat].PlatformFormat;
			Config.StencilAttachmentFormat = MTL::PixelFormatInvalid;
			break;
		}
		case PF_Unknown:
		default:
		{
			Config.DepthAttachmentFormat = MTL::PixelFormatInvalid;
			Config.StencilAttachmentFormat = MTL::PixelFormatInvalid;
			break;
		}
	}

	static bool bAllowMSAA = AllowMSAA();
	Config.SampleCount = bAllowMSAA ? FMath::Max(Init.NumSamples, (uint16)1u) : 1u;

	Config.bAlphaToCoverageEnabled = Config.SampleCount > 1 && BlendState && BlendState->bUseAlphaToCoverage;

	// Mesh pipelines don't use vertex descriptors (vertex input handled differently)
	Config.VertexDescriptor = nullptr;

	if (Device.SupportsFeature(EMetalFeaturesLayeredRendering))
	{
		Config.InputPrimitiveTopology = TranslatePrimitiveTopology(Init.PrimitiveType);
	}

	// Object stage = stage-in shader
	Config.ObjectLinkedShaders = ObjectLinkedShaders;

	Config.BinaryArchive = BinaryArchive;

	Config.bEnableShaderValidation = bEnableValidation;

	return Config;
}
#endif // PLATFORM_SUPPORTS_MESH_SHADERS || PLATFORM_SUPPORTS_GEOMETRY_SHADERS

static int32 GMetalCacheShaderPipelines = 1;
static FAutoConsoleVariableRef CVarMetalCacheShaderPipelines(
	TEXT("rhi.Metal.CacheShaderPipelines"),
	GMetalCacheShaderPipelines,
	TEXT("When enabled (1, default) cache all graphics pipeline state objects created in MetalRHI for the life of the program, this trades memory for performance as creating PSOs is expensive in Metal.\n")
	TEXT("When set to 2 it will not cache any graphics pipeline state objects\n")
	TEXT("Disable in the project configuration to allow PSOs to be released to save memory at the expense of reduced performance and increased hitching in-game\n. (On by default (1))"), ECVF_ReadOnly);

static int32 GMetalCacheMinSize = 32;
static FAutoConsoleVariableRef CVarMetalCacheMinSize(
	TEXT("r.ShaderPipelineCache.MetalCacheMinSizeInMB"),
	GMetalCacheMinSize,
	TEXT("Sets the minimum size that we expect the metal OS cache to be (in MB). This is used to determine if we need to cache PSOs again (Default: 32).\n"), ECVF_ReadOnly);

static int32 GMetalBinaryCacheDebugOutput = 0;
static FAutoConsoleVariableRef CVarMetalBinaryCacheDebugOutput(
    TEXT("rhi.Metal.BinaryCacheDebugOutput"),
    GMetalBinaryCacheDebugOutput,
    TEXT("Enable to output logging information for PSO Binary cache default(0) \n"), ECVF_ReadOnly);

extern int32 GMetalShaderValidationType;
extern FString GMetalShaderValidationShaderName;

static uint32 BlendBitOffsets[] = { Offset_BlendState0, Offset_BlendState1, Offset_BlendState2, Offset_BlendState3, Offset_BlendState4, Offset_BlendState5, Offset_BlendState6, Offset_BlendState7 };
static uint32 RTBitOffsets[] = { Offset_RenderTargetFormat0, Offset_RenderTargetFormat1, Offset_RenderTargetFormat2, Offset_RenderTargetFormat3, Offset_RenderTargetFormat4, Offset_RenderTargetFormat5, Offset_RenderTargetFormat6, Offset_RenderTargetFormat7 };
static_assert(Offset_BlendStateEnd < 64 && Offset_End < 128, "Offset_BlendStateEnd must be <= 64 && Offset_End < 128");

static float RoundUpNearestEven(const float f)
{
	const float ret = FMath::CeilToFloat(f);
	const float isOdd = (float)(((int)ret) & 1);
	return ret + isOdd;
}

// Depth/stencil attachment format a PSO is compiled against. Used for both the pipeline cache key and the descriptor so they
// can't diverge. Must match FMetalStateCache::SetRenderPassInfo, which only attaches depth/stencil when the access uses them.
static MTL::PixelFormat GetMetalPipelineDepthStencilFormat(const FGraphicsPipelineStateInitializer& Init)
{
	switch (Init.DepthStencilTargetFormat)
	{
		case PF_X24_G8:
		case PF_DepthStencil:
		case PF_ShadowDepth:
		case PF_D24:
			if (Init.DepthStencilAccess.IsUsingDepthStencil())
			{
				return (MTL::PixelFormat)GPixelFormats[Init.DepthStencilTargetFormat].PlatformFormat;
			}
		default:
			return MTL::PixelFormatInvalid;
	}
}

struct FMetalGraphicsPipelineKey
{
	FMetalRenderPipelineHash RenderPipelineHash;
	FMetalHashedVertexDescriptor VertexDescriptorHash;
	FShaderHash VertexFunction;
#if PLATFORM_SUPPORTS_MESH_SHADERS
	FShaderHash MeshFunction;
	FShaderHash AmplificationFunction;
#endif
	FShaderHash PixelFunction;

	// 64-bit hash of all active shader stages' specialization constants (0 when unspecialized).
	uint64 SpecConstantsHash = 0;

	template<typename Type>
	inline void SetHashValue(uint32 Offset, uint32 NumBits, Type Value)
	{
		if (Offset < Offset_BlendStateEnd)
		{
			uint64 BitMask = ((((uint64)1ULL) << NumBits) - 1) << Offset;
			RenderPipelineHash.RasterBits = (RenderPipelineHash.RasterBits & ~BitMask) | (((uint64)Value << Offset) & BitMask);
		}
		else
		{
			Offset -= Offset_RenderTargetFormat0;
			uint64 BitMask = ((((uint64)1ULL) << NumBits) - 1) << Offset;
			RenderPipelineHash.TargetBits = (RenderPipelineHash.TargetBits & ~BitMask) | (((uint64)Value << Offset) & BitMask);
		}
	}

	bool operator==(FMetalGraphicsPipelineKey const& Other) const
	{
		return (RenderPipelineHash == Other.RenderPipelineHash
		&& VertexDescriptorHash == Other.VertexDescriptorHash
		&& VertexFunction == Other.VertexFunction
#if PLATFORM_SUPPORTS_MESH_SHADERS
        && MeshFunction == Other.MeshFunction
        && AmplificationFunction == Other.AmplificationFunction
#endif
		&& PixelFunction == Other.PixelFunction
		&& SpecConstantsHash == Other.SpecConstantsHash);
	}

	friend uint32 GetTypeHash(FMetalGraphicsPipelineKey const& Key)
	{
		uint32 H = FCrc::MemCrc32(&Key.RenderPipelineHash, sizeof(Key.RenderPipelineHash), GetTypeHash(Key.VertexDescriptorHash));
		H = FCrc::MemCrc32(&Key.VertexFunction.Hash, sizeof(Key.VertexFunction.Hash), H);
#if PLATFORM_SUPPORTS_MESH_SHADERS
        H = FCrc::MemCrc32(&Key.MeshFunction.Hash, sizeof(Key.MeshFunction.Hash), H);
        H = FCrc::MemCrc32(&Key.AmplificationFunction.Hash, sizeof(Key.AmplificationFunction.Hash), H);
#endif
		H = FCrc::MemCrc32(&Key.PixelFunction.Hash, sizeof(Key.PixelFunction.Hash), H);
		H = HashCombineFast(H, GetTypeHash(Key.SpecConstantsHash));
		return H;
	}
	
	friend void InitMetalGraphicsPipelineKey(FMetalDevice& Device, FMetalGraphicsPipelineKey& Key,
											 const FGraphicsPipelineStateInitializer& Init)
	{
		uint32 const NumActiveTargets = Init.ComputeNumValidRenderTargets();
		check(NumActiveTargets <= MaxSimultaneousRenderTargets);
	
		FMetalBlendState* BlendState = (FMetalBlendState*)Init.BlendState;
		
		FMemory::Memzero(Key.RenderPipelineHash);
		
		for (uint32 i = 0; i < NumActiveTargets; i++)
		{
			EPixelFormat TargetFormat = (EPixelFormat)Init.RenderTargetFormats[i];

			if (TargetFormat == PF_Unknown)
				continue;

			MTL::PixelFormat MetalFormat = UEToMetalFormat(Device, TargetFormat, EnumHasAnyFlags(Init.RenderTargetFlags[i], TexCreate_SRGB));
			
			uint8 FormatKey = GetMetalPixelFormatKey(MetalFormat);
			Key.SetHashValue(RTBitOffsets[i], NumBits_RenderTargetFormat, FormatKey);
			Key.SetHashValue(BlendBitOffsets[i], NumBits_BlendState, BlendState->RenderTargetStates[i].BlendStateKey);
		}

		// Key on the exact format the descriptor will use. Keying on anything else (load/store actions, a dummy depth that
		// nothing binds) lets a PSO compiled without depth be reused in a pass that has depth, which fails Metal validation.
		const MTL::PixelFormat DepthStencilFormat = GetMetalPipelineDepthStencilFormat(Init);
		const uint8 DepthFormatKey = DepthStencilFormat != MTL::PixelFormatInvalid ? GetMetalPixelFormatKey(DepthStencilFormat) : 0;
		Key.SetHashValue(Offset_DepthFormat, NumBits_DepthFormat, DepthFormatKey);

		FMetalPixelShader* PixelShader = (FMetalPixelShader*)Init.BoundShaderState.PixelShaderRHI;

		Key.SetHashValue(Offset_SampleCount, NumBits_SampleCount, Init.NumSamples);

		Key.SetHashValue(Offset_AlphaToCoverage, NumBits_AlphaToCoverage, Init.NumSamples > 1 && BlendState->bUseAlphaToCoverage ? 1 : 0);
		
		Key.SetHashValue(Offset_PrimitiveTopology, NumBits_PrimitiveTopology, TranslatePrimitiveTopology(Init.PrimitiveType));

#if PLATFORM_SUPPORTS_MESH_SHADERS
        FMetalMeshShader* MeshShader = (FMetalMeshShader*)Init.BoundShaderState.GetMeshShader();
        FMetalGeometryShader* GeometryShader = (FMetalGeometryShader*)Init.BoundShaderState.GetGeometryShader();
        if (MeshShader)
        {
            Key.MeshFunction = MeshShader->GetHash();
            Key.SpecConstantsHash = GetMetalSpecializationConstantsHash(Init.BoundShaderState.MeshShaderSpecializationConstants);
            FMetalAmplificationShader* AmplificationShader = (FMetalAmplificationShader*)Init.BoundShaderState.GetAmplificationShader();
            if (AmplificationShader)
            {
                Key.AmplificationFunction = AmplificationShader->GetHash();
                if (const uint64 AmpHash = GetMetalSpecializationConstantsHash(Init.BoundShaderState.AmplificationShaderSpecializationConstants))
                {
                    Key.SpecConstantsHash = CityHash128to64({ Key.SpecConstantsHash, AmpHash });
                }
            }
        }
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
        else if (GeometryShader)
        {
            Key.MeshFunction = GeometryShader->GetHash();

            // GS emulation links the VS object function and a stage-in derived from the vertex declaration.
            FMetalVertexDeclaration* VertexDecl = (FMetalVertexDeclaration*)Init.BoundShaderState.VertexDeclarationRHI;
            Key.VertexDescriptorHash = VertexDecl->Layout;

            FMetalVertexShader* VertexShader = (FMetalVertexShader*)Init.BoundShaderState.VertexShaderRHI;
            Key.VertexFunction = VertexShader->GetHash();
            Key.SpecConstantsHash = GetMetalSpecializationConstantsHash(Init.BoundShaderState.VertexShaderSpecializationConstants);
            if (const uint64 GeoHash = GetMetalSpecializationConstantsHash(Init.BoundShaderState.GeometryShaderSpecializationConstants))
            {
                Key.SpecConstantsHash = CityHash128to64({ Key.SpecConstantsHash, GeoHash });
            }
        }
#endif
        else
#endif
        {
            FMetalVertexDeclaration* VertexDecl = (FMetalVertexDeclaration*)Init.BoundShaderState.VertexDeclarationRHI;
            Key.VertexDescriptorHash = VertexDecl->Layout;

            FMetalVertexShader* VertexShader = (FMetalVertexShader*)Init.BoundShaderState.VertexShaderRHI;
            Key.VertexFunction = VertexShader->GetHash();
            Key.SpecConstantsHash = GetMetalSpecializationConstantsHash(Init.BoundShaderState.VertexShaderSpecializationConstants);
        }

		if (PixelShader)
		{
			Key.PixelFunction = PixelShader->GetHash();
			if (const uint64 PixelHash = GetMetalSpecializationConstantsHash(Init.BoundShaderState.PixelShaderSpecializationConstants))
			{
				Key.SpecConstantsHash = CityHash128to64({ Key.SpecConstantsHash, PixelHash });
			}
		}
	}
};

static FMetalShaderPipelinePtr CreateMTLRenderPipeline(FMetalDevice& Device, bool const bSync, FMetalGraphicsPipelineKey const& Key, const FGraphicsPipelineStateInitializer& Init, FMetalGraphicsPipelineState const* State);

class FMetalShaderPipelineCache
{
public:
	
	FMetalShaderPipelineCache(FMetalDevice& InDevice) : Device(InDevice)
	{}
	
	static void Create(FMetalDevice& Device)
	{
		Self = new FMetalShaderPipelineCache(Device);
	}
		
	static FMetalShaderPipelineCache& Get()
	{
		check(Self);
		return *Self;
	}
	
    FMetalShaderPipelinePtr GetRenderPipeline(bool const bSync, FMetalGraphicsPipelineState const* State, const FGraphicsPipelineStateInitializer& Init)
	{
		SCOPE_CYCLE_COUNTER(STAT_MetalPipelineStateTime);
		
		FMetalGraphicsPipelineKey Key;
		InitMetalGraphicsPipelineKey(Device, Key, Init);
		
		FMetalShaderPipelinePtr Desc = nullptr;
		// Don't cache anything if the cvar is set to 2
		if (GMetalCacheShaderPipelines != 2)
		{
			// By default there'll be more threads trying to read this than to write it.
			PipelineMutex.ReadLock();

			// Try to find the entry in the cache.
			Desc = Pipelines.FindRef(Key);

			PipelineMutex.ReadUnlock();

			if (Desc == nullptr)
			{
				// By default there'll be more threads trying to read this than to write it.
				EventsMutex.ReadLock();

				// Try to find a pipeline creation event for this key. If it's found, we already have a thread creating this pipeline and we just have to wait.
				TSharedPtr<FPendingRenderPipeline, ESPMode::ThreadSafe> Event = PipelineEvents.FindRef(Key);

				EventsMutex.ReadUnlock();

				bool bCompile = false;
				if (!Event.IsValid())
				{
					// Create an event other threads can use to wait if they request the same pipeline this thread is creating
					EventsMutex.WriteLock();

					Event = PipelineEvents.FindRef(Key);
					if (!Event.IsValid())
					{
						Event = PipelineEvents.Add(Key, MakeShared<FPendingRenderPipeline, ESPMode::ThreadSafe>());
						bCompile = true;
					}
					check(Event.IsValid());

					EventsMutex.WriteUnlock();
				}

				if (bCompile)
				{
					const double CompilationStartTime = FPlatformTime::Seconds();
					Desc = CreateMTLRenderPipeline(Device, bSync, Key, Init, State);
					const float CompilationDuration = static_cast<float>(FPlatformTime::Seconds() - CompilationStartTime);

#if WITH_ENGINE
					AccumulatePSOMetrics(CompilationDuration);
#endif // WITH_ENGINE


					if (Desc != nullptr)
					{
						PipelineMutex.WriteLock();

						Pipelines.Add(Key, Desc);
						ReverseLookup.Add(Desc, Key);

						PipelineMutex.WriteUnlock();
					}

					EventsMutex.WriteLock();

					Event->Pipeline = Desc;
					Event->CompiledEvent->Trigger();
					PipelineEvents.Remove(Key);

					EventsMutex.WriteUnlock();
				}
				else
				{
					check(Event.IsValid());
					Event->CompiledEvent->Wait();

					// The cache entry may be evicted before waiting threads wake.
					Desc = Event->Pipeline;
				}
			}
		}
		else
		{
			Desc = CreateMTLRenderPipeline(Device, bSync, Key, Init, State);
		}
		return Desc;
	}
	
	void ReleaseRenderPipeline(FMetalShaderPipelinePtr Pipeline)
	{
        // For render pipeline states we might need to remove the PSO from the cache when we aren't caching them for program lifetime
        if (GMetalCacheShaderPipelines == 0)
        {
            FMetalShaderPipelineCache::Get().RemoveRenderPipeline(Pipeline);
        }
	}
	
	void RemoveRenderPipeline(FMetalShaderPipelinePtr Pipeline)
	{
		check (GMetalCacheShaderPipelines == 0);
		{
			FRWScopeLock Lock(PipelineMutex, SLT_Write);
			FMetalGraphicsPipelineKey* Desc = ReverseLookup.Find(Pipeline);
			
			if (Desc)
			{   
				Pipelines.Remove(*Desc);
				ReverseLookup.Remove(Pipeline);
			}
		}
	}

	void Destroy()
	{
		FRWScopeLock Lock(PipelineMutex, SLT_Write);

		Pipelines.Empty();
		ReverseLookup.Empty();
		PipelineEvents.Empty();
	}
	
private:
	struct FPendingRenderPipeline
	{
		FEventRef CompiledEvent{EEventMode::ManualReset};
		FMetalShaderPipelinePtr Pipeline;
	};

	static FMetalShaderPipelineCache* Self;

	FMetalDevice& Device;
	FRWLock PipelineMutex;
	FRWLock EventsMutex;
	TMap<FMetalGraphicsPipelineKey, FMetalShaderPipelinePtr> Pipelines;
	TMap<FMetalShaderPipelinePtr, FMetalGraphicsPipelineKey> ReverseLookup;
	TMap<FMetalGraphicsPipelineKey, TSharedPtr<FPendingRenderPipeline, ESPMode::ThreadSafe>> PipelineEvents;
};

FMetalShaderPipelineCache* FMetalShaderPipelineCache::Self = nullptr;

void ShutdownPipelineCache()
{
    FMetalShaderPipelineCache::Get().Destroy();
	delete &FMetalShaderPipelineCache::Get();
}

FMetalShaderPipeline::~FMetalShaderPipeline()
{
#if METAL_DEBUG_OPTIONS
    if(VertexSource)
    {
        VertexSource->release();
        VertexSource = nullptr;
    }
    
    if(FragmentSource)
    {
        FragmentSource->release();
        FragmentSource = nullptr;
    }
    
    if(ComputeSource)
    {
        ComputeSource->release();
        ComputeSource = nullptr;
    }
#endif
    
}

void FMetalShaderPipeline::InitResourceMask(const FGraphicsPipelineStateInitializer& Init)
{
	if (RenderPipelineReflection)
	{
		// Native mesh pipelines have no vertex shader.
		if (Init.BoundShaderState.GetVertexShader())
		{
			InitResourceMask(EMetalShaderVertex, ResourceCast(Init.BoundShaderState.GetVertexShader())->SideTableBinding);
		}
		InitResourceMask(EMetalShaderFragment, Init.BoundShaderState.GetPixelShader() ? ResourceCast(Init.BoundShaderState.GetPixelShader())->SideTableBinding : -1);
		
		if (Device.GetRuntimeDebuggingLevel() < EMetalDebugLevelValidation)
		{
			RenderPipelineReflection.reset();
		}
	}
}

void FMetalShaderPipeline::InitResourceMask(const FComputePipelineStateInitializer& Init)
{
	if (ComputePipelineReflection)
	{
		InitResourceMask(EMetalShaderCompute, ResourceCast(Init.ComputeShader)->SideTableBinding);
		
		if (Device.GetRuntimeDebuggingLevel() < EMetalDebugLevelValidation)
		{
			ComputePipelineReflection.reset();
		}
	}
}

void FMetalShaderPipeline::InitResourceMask(EMetalShaderFrequency Frequency, uint8 SideTableBinding)
{
    if (@available(macOS 13.0, iOS 16.0, *))
    {
        NS::Array* Bindings = nullptr;
        switch(Frequency)
        {
            case EMetalShaderVertex:
            {
                check(RenderPipelineReflection);
                Bindings = RenderPipelineReflection->vertexBindings();
                break;
            }
            case EMetalShaderFragment:
            {
                check(RenderPipelineReflection);
                Bindings = RenderPipelineReflection->fragmentBindings();
                break;
            }
            case EMetalShaderCompute:
            {
                check(ComputePipelineReflection);
                Bindings = ComputePipelineReflection->bindings();
                break;
            }
            default:
                check(false);
                break;
        }

        // Mesh pipelines (native or geometry shader emulation) report no vertex bindings.
        if (Bindings == nullptr)
        {
            return;
        }

        for (uint32 i = 0; i < Bindings->count(); i++)
        {
            MTL::Binding* Binding = (MTL::Binding*)Bindings->object(i);
            check(Binding);
            
            if (!Binding->isUsed())
            {
                continue;
            }
            
            switch(Binding->type())
            {
                case MTL::BindingTypeBuffer:
                {
                    MTL::BufferBinding* BufferBinding = (MTL::BufferBinding*)Binding;
					if (Binding->index() < ML_MaxBuffers)
					{
						if (NSStringToFString(Binding->name()) != TEXT("BufferSizes") && SideTableBinding != Binding->index())
						{
							ResourceMask[Frequency].BufferMask |= (FMetalBufferMask(1) << FMetalBufferMask(Binding->index()));

							if (BufferDataSizes[Frequency].Num() < 31)
								BufferDataSizes[Frequency].SetNumZeroed(31);

							BufferDataSizes[Frequency][Binding->index()] = BufferBinding->bufferDataSize();
						}
					}
					else
					{
						checkf(false, TEXT("Metal buffer index exceeded!"));
					}
                    break;
                }
                case MTL::BindingTypeThreadgroupMemory:
                {
                    break;
                }
                case MTL::BindingTypeTexture:
                {
                    MTL::TextureBinding* TextureBinding = (MTL::TextureBinding*)Bindings->object(i);
					if (Binding->index() < ML_MaxTextures)
					{
						ResourceMask[Frequency].TextureMask |= (FMetalTextureMask(1) << FMetalTextureMask(Binding->index()));
						TextureTypes[Frequency].Add(Binding->index(), (uint8)TextureBinding->textureType());
					}
					else
					{
						checkf(false, TEXT("Metal texture index exceeded!"));
					}
                    break;
                }
                case MTL::BindingTypeSampler:
                {
					if (Binding->index() < ML_MaxSamplers)
					{
						ResourceMask[Frequency].SamplerMask |= (FMetalSamplerMask(1) << FMetalSamplerMask(Binding->index()));
					}
					else
					{
						checkf(false, TEXT("Metal sampler index exceeded!"));
					}
                    break;
                }
                default:
                    check(false);
                    break;
            }
        }
    }
    else
    {
        NS::Array* Arguments = nullptr;
        switch(Frequency)
        {
            case EMetalShaderVertex:
            {
                check(RenderPipelineReflection);
                Arguments = RenderPipelineReflection->vertexArguments();
                break;
            }
            case EMetalShaderFragment:
            {
                check(RenderPipelineReflection);
                Arguments = RenderPipelineReflection->fragmentArguments();
                break;
            }
            case EMetalShaderCompute:
            {
                check(ComputePipelineReflection);
                Arguments = ComputePipelineReflection->arguments();
                break;
            }
            default:
                check(false);
                break;
        }
        
        for (uint32 i = 0; i < Arguments->count(); i++)
        {
            MTL::Argument* Argument = (MTL::Argument*)Arguments->object(i);
            check(Argument);
            
            if (!Argument->isActive())
            {
                continue;
            }
            
            switch(Argument->type())
            {
                case MTL::ArgumentTypeBuffer:
                {
					if (Argument->index() < ML_MaxBuffers)
					{
						if (NSStringToFString(Argument->name()) != TEXT("BufferSizes") && SideTableBinding != Argument->index())
						{
							ResourceMask[Frequency].BufferMask |= (FMetalBufferMask(1) << FMetalBufferMask(Argument->index()));

							if (BufferDataSizes[Frequency].Num() < 31)
								BufferDataSizes[Frequency].SetNumZeroed(31);

							BufferDataSizes[Frequency][Argument->index()] = Argument->bufferDataSize();
						}
					}
					else
					{
						checkf(false, TEXT("Metal buffer index exceeded!"));
					}
                    break;
                }
                case MTL::ArgumentTypeThreadgroupMemory:
                {
                    break;
                }
                case MTL::ArgumentTypeTexture:
                {
					if (Argument->index() < ML_MaxTextures)
					{
						ResourceMask[Frequency].TextureMask |= (FMetalTextureMask(1) << FMetalTextureMask(Argument->index()));
						TextureTypes[Frequency].Add(Argument->index(), (uint8)Argument->textureType());
					}
					else
					{
						checkf(false, TEXT("Metal texture index exceeded!"));
					}
                    break;
                }
                case MTL::ArgumentTypeSampler:
                {
                    if (Argument->index() < ML_MaxSamplers)
					{
						ResourceMask[Frequency].SamplerMask |= (FMetalSamplerMask(1) << FMetalSamplerMask(Argument->index()));
					}
					else
					{
						checkf(false, TEXT("Metal sampler index exceeded!"));
					}
                    break;
                }
                default:
                    check(false);
                    break;
            }
        }
    }
}

static MTLVertexDescriptorPtr GetMaskedVertexDescriptor(MTLVertexDescriptorPtr InputDesc, const CrossCompiler::FShaderBindingInOutMask& InOutMask)
{
	for (uint32 Attr = 0; Attr < MaxMetalStreams; Attr++)
	{
		if (!InOutMask.IsFieldEnabled((int32)Attr) && InputDesc->attributes()->object(Attr) != nullptr)
		{
			MTLVertexDescriptorPtr Desc = NS::TransferPtr(InputDesc->copy());
			CrossCompiler::FShaderBindingInOutMask BuffersUsed;
			for (int32 MetalStreamIndex = 0; MetalStreamIndex < MaxMetalStreams; ++MetalStreamIndex)
			{
				if (!InOutMask.IsFieldEnabled(MetalStreamIndex))
				{
					Desc->attributes()->setObject(nullptr, MetalStreamIndex);
				}
				else
				{
					BuffersUsed.EnableField(Desc->attributes()->object(MetalStreamIndex)->bufferIndex());
				}
			}
			for (int32 BufferIndex = 0; BufferIndex < ML_MaxBuffers; ++BufferIndex)
			{
				if (!BuffersUsed.IsFieldEnabled(BufferIndex))
				{
                    Desc->layouts()->setObject(nullptr, BufferIndex);
				}
			}
			return Desc;
		}
	}
	
	return InputDesc;
}

template <class TDescriptorType>
static bool ConfigureRenderPipelineDescriptor(FMetalDevice& Device, TDescriptorType* RenderPipelineDesc,
											  FMetalGraphicsPipelineKey const& Key,
											  const FGraphicsPipelineStateInitializer& Init)
{
	constexpr bool bIsRenderPipelineDesc = std::is_same_v<TDescriptorType, MTL::RenderPipelineDescriptor>;
	
	FMetalPixelShader* PixelShader = (FMetalPixelShader*)Init.BoundShaderState.PixelShaderRHI;
	FMetalVertexShader* VertexShader = Init.BoundShaderState.VertexShaderRHI ? (FMetalVertexShader*)Init.BoundShaderState.VertexShaderRHI : nullptr;
	
	uint32 const NumActiveTargets = Init.ComputeNumValidRenderTargets();
	check(NumActiveTargets <= MaxSimultaneousRenderTargets);
	if (PixelShader)
	{
		const uint32 MaxNumActiveTargets = __builtin_popcount(PixelShader->Bindings.InOutMask.Bitmask & ((1u << CrossCompiler::FShaderBindingInOutMask::MaxIndex) - 1));
		UE_CLOGF((NumActiveTargets < MaxNumActiveTargets), LogMetal, Verbose, "NumActiveTargets doesn't match pipeline's pixel shader output mask: %u, %hx", NumActiveTargets, PixelShader->Bindings.InOutMask.Bitmask);
	}
	
#if !UE_BUILD_SHIPPING
	bool bEnableValidation = false;
	if(Device.IsShaderValidationEnabled())
	{
		switch((EMetalShaderValidationType)GMetalShaderValidationType)
		{
			case EMetalShaderValidationType::All:
			case EMetalShaderValidationType::RenderPipelineOnly:
				bEnableValidation = true;
				break;
			case EMetalShaderValidationType::ShaderName:
			{
				if(PixelShader && FString(PixelShader->GetShaderName()).Contains(GMetalShaderValidationShaderName) ||
				   VertexShader && FString(VertexShader->GetShaderName()).Contains(GMetalShaderValidationShaderName)) 
				{
					bEnableValidation = true;
				}
			}
			case EMetalShaderValidationType::ComputeOnly:
			default:
				break;
		}
		
		if(bEnableValidation)
		{
			RenderPipelineDesc->setShaderValidation(MTL::ShaderValidationEnabled);
		}
	}
#endif
	
	FMetalBlendState* BlendState = (FMetalBlendState*)Init.BlendState;
	
	MTL::RenderPipelineColorAttachmentDescriptorArray* ColorAttachments = RenderPipelineDesc->colorAttachments();
	
	uint32 TargetWidth = 0;
	for (uint32 ActiveTargetIndex = 0; ActiveTargetIndex < NumActiveTargets; ActiveTargetIndex++)
	{
		EPixelFormat TargetFormat = (EPixelFormat)Init.RenderTargetFormats[ActiveTargetIndex];
		
		const bool bIsActiveTargetBound = (PixelShader && PixelShader->Bindings.InOutMask.IsFieldEnabled(ActiveTargetIndex));
		METAL_FATAL_ASSERT(!(TargetFormat == PF_Unknown && bIsActiveTargetBound), "Pipeline pixel shader expects target %u to be bound but it isn't: %ls.", ActiveTargetIndex, *NSStringToFString(PixelShader->GetSourceCode()));
		
		TargetWidth += GPixelFormats[TargetFormat].BlockBytes;
		
		MTL::PixelFormat MetalFormat = UEToMetalFormat(Device, TargetFormat, EnumHasAnyFlags(Init.RenderTargetFlags[ActiveTargetIndex], TexCreate_SRGB));
		
        MTL::RenderPipelineColorAttachmentDescriptor* Attachment = ColorAttachments->object(ActiveTargetIndex);
		Attachment->setPixelFormat(MetalFormat);
		
		MTL::RenderPipelineColorAttachmentDescriptor* Blend = BlendState->RenderTargetStates[ActiveTargetIndex].BlendState;
		if(TargetFormat != PF_Unknown)
		{
			// assign each property manually, would be nice if this was faster
			Attachment->setBlendingEnabled(Blend->isBlendingEnabled());
			Attachment->setSourceRGBBlendFactor(Blend->sourceRGBBlendFactor());
			Attachment->setDestinationRGBBlendFactor(Blend->destinationRGBBlendFactor());
			Attachment->setRgbBlendOperation(Blend->rgbBlendOperation());
			Attachment->setSourceAlphaBlendFactor(Blend->sourceAlphaBlendFactor());
			Attachment->setDestinationAlphaBlendFactor(Blend->destinationAlphaBlendFactor());
			Attachment->setAlphaBlendOperation(Blend->alphaBlendOperation());
			Attachment->setWriteMask(Blend->writeMask());
		}
		else
		{
			Attachment->setBlendingEnabled(NO);
			Attachment->setWriteMask(MTL::ColorWriteMaskNone);
		}
	}
	
	// don't allow a PSO that is too wide
	if (!GSupportsWideMRT && TargetWidth > 16)
	{
		return false;
	}
	
	const MTL::PixelFormat DepthStencilFormat = GetMetalPipelineDepthStencilFormat(Init);
	const bool bHasStencil = Init.DepthStencilTargetFormat == PF_X24_G8 || Init.DepthStencilTargetFormat == PF_DepthStencil;
	RenderPipelineDesc->setDepthAttachmentPixelFormat(DepthStencilFormat);
	RenderPipelineDesc->setStencilAttachmentPixelFormat(bHasStencil ? DepthStencilFormat : MTL::PixelFormatInvalid);
	
	if (bIsRenderPipelineDesc)
    {
        check(Init.BoundShaderState.VertexShaderRHI != nullptr);
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
        check(Init.BoundShaderState.GetGeometryShader() == nullptr);
#endif
    }
	
	static bool bAllowMSAA = AllowMSAA();
	uint16 NumSamples = bAllowMSAA ? FMath::Max(Init.NumSamples, (uint16)1u) : (uint16)1u;
	if constexpr(bIsRenderPipelineDesc)
	{
		RenderPipelineDesc->setSampleCount(NumSamples);
	}
	else
	{
		RenderPipelineDesc->setRasterSampleCount(NumSamples);
	}

	RenderPipelineDesc->setAlphaToCoverageEnabled(NumSamples > 1 && BlendState->bUseAlphaToCoverage);
	
	if constexpr(bIsRenderPipelineDesc)
	{
		if (Device.SupportsFeature(EMetalFeaturesLayeredRendering))
		{
			RenderPipelineDesc->setInputPrimitiveTopology(TranslatePrimitiveTopology(Init.PrimitiveType));
		}
	}
	
	if constexpr(bIsRenderPipelineDesc)
	{
		MTL::PipelineBufferDescriptorArray* VertexPipelineBuffers = RenderPipelineDesc->vertexBuffers();
		FMetalShaderBindings& VertexBindings = VertexShader->Bindings;
		int8 VertexSideTable = VertexShader->SideTableBinding;
		{
			uint32 ImmutableBuffers = VertexBindings.ConstantBuffers | VertexBindings.ArgumentBuffers;
			while(ImmutableBuffers)
			{
				uint32 Index = __builtin_ctz(ImmutableBuffers);
				ImmutableBuffers &= ~(1 << Index);
				
				if (Index < ML_MaxBuffers)
				{
					MTL::PipelineBufferDescriptor* PipelineBuffer = VertexPipelineBuffers->object(Index);
					PipelineBuffer->setMutability(MTL::MutabilityImmutable);
				}
			}
			if (VertexSideTable > 0)
			{
				MTL::PipelineBufferDescriptor* PipelineBuffer = VertexPipelineBuffers->object(VertexSideTable);
				PipelineBuffer->setMutability(MTL::MutabilityImmutable);
			}
		}
	}
	
	if (PixelShader)
	{
		MTL::PipelineBufferDescriptorArray* FragmentPipelineBuffers = RenderPipelineDesc->fragmentBuffers();
		uint32 ImmutableBuffers = PixelShader->Bindings.ConstantBuffers | PixelShader->Bindings.ArgumentBuffers;
		while(ImmutableBuffers)
		{
			uint32 Index = __builtin_ctz(ImmutableBuffers);
			ImmutableBuffers &= ~(1 << Index);
			
			if (Index < ML_MaxBuffers)
			{
				MTL::PipelineBufferDescriptor* PipelineBuffer = FragmentPipelineBuffers->object(Index);
				PipelineBuffer->setMutability(MTL::MutabilityImmutable);
			}
		}
		if (PixelShader->SideTableBinding > 0)
		{
			MTL::PipelineBufferDescriptor* PipelineBuffer = FragmentPipelineBuffers->object(PixelShader->SideTableBinding);
			PipelineBuffer->setMutability(MTL::MutabilityImmutable);
		}
	}
	
	return true;
}

/*
 * PSO Harvesting and Reuse
 *
 * Usage:
 *
 * To Harvest, run the game with -MetalPSOCache=recreate
 * All Render and Compute PSOs created will be harvested into the MTLBinaryArchive
 * Console command r.Metal.ShaderPipelineCache.Save will trigger the serialization to file.
 * The binary archive's location will be printed to the log.
 *
 * To reuse, run the game with -MetalPSOCache=use
 * The binary archive will be opened from the saved location.
 * The binary archive can be moved to another device, as long as it's the same GPU
 * and OS build.
 *
 */

enum class CacheMode
{
	Uninitialized,
	Recreate,
	Append,
	Use,
	Ignore
};

static CacheMode GPSOCacheMode = CacheMode::Uninitialized;
static MTL::BinaryArchive* GPSOBinaryArchive = nullptr;
static std::atomic<uint32> GPSOHarvestCount = 0;

static NS::URL* PipelineCacheSaveLocation()
{
	NSString* dir = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES)[0];
	if (!dir)
	{
		UE_LOGF(LogMetal, Error, "Metal Pipeline Cache: Unable to find Documents folder");
	}
	NSString* path = [dir stringByAppendingString : @"/mtlarchive.bin"];
	NS::URL* NativeURL = NS::URL::fileURLWithPath(NS::String::string(path.UTF8String, NS::UTF8StringEncoding));
	return NativeURL;
}

void InitializeMetalPipelineCache(FMetalDevice& Device)
{
	// MTL4 pipeline descriptors have no binaryArchives, so nothing is ever harvested — saving
	// would serialize an empty archive over a valid one.
	if (Device.IsMetal4Device())
	{
		GPSOCacheMode = CacheMode::Ignore;
		UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: binary archives are unsupported on the Metal 4 RHI, ignoring PSO cache");
		return;
	}

	FString strCacheMode;
	FParse::Value(FCommandLine::Get(), TEXT("MetalPSOCache="), strCacheMode);
		
	if (strCacheMode.Compare(TEXT("recreate"), ESearchCase::IgnoreCase) == 0)
	{
		GPSOCacheMode = CacheMode::Recreate;
        UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: recreate PSO cache");
	}
	else if (strCacheMode.Compare(TEXT("append"), ESearchCase::IgnoreCase) == 0)
	{
		GPSOCacheMode = CacheMode::Append;
        UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: append to PSO cache");
	}
	else if (strCacheMode.Compare(TEXT("use"), ESearchCase::IgnoreCase) == 0)
	{
		GPSOCacheMode = CacheMode::Use;
        UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: use PSO cache");
	}
	else
	{
		GPSOCacheMode = CacheMode::Ignore;
        UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: ignore PSO cache");
	}
		
	if (GPSOCacheMode != CacheMode::Ignore)
	{
		NS::URL* url = PipelineCacheSaveLocation();
        UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: pso cache save location will be: %s", url->fileSystemRepresentation());
        
        MTL::BinaryArchiveDescriptor* archDesc = MTL::BinaryArchiveDescriptor::alloc()->init();
        check(archDesc);
        
		archDesc->setUrl(((GPSOCacheMode == CacheMode::Append) || (GPSOCacheMode == CacheMode::Use)) ? url : nullptr);
		MTL::Device* MTLDevice = Device.GetDevice();
		NS::Error * err = nullptr;
		GPSOBinaryArchive = MTLDevice->newBinaryArchive(archDesc, &err);
		if (err)
		{
			UE_LOGF(LogMetal, Error, "Error adding Pipeline Functions to Binary Archive: %s", url->fileSystemRepresentation());
		}
        archDesc->release();
	}
}

static void RelatePipelineStateToCache(const MTL::RenderPipelineDescriptor* PipelineDesc, NS::UInteger * outPipelineOpts)
{
	if (GPSOBinaryArchive && (GPSOCacheMode != CacheMode::Ignore))
	{
		if (GPSOCacheMode == CacheMode::Recreate || GPSOCacheMode == CacheMode::Append)
		{
			NS::Error * err = nullptr;
			bool bAddedBinaryPSO = GPSOBinaryArchive->addRenderPipelineFunctions(PipelineDesc, &err);
			if (err)
			{
				UE_LOGF(LogMetal, Warning, "Metal Pipeline Cache: Error adding Pipeline Functions to Binary Archive: %ls", *NSStringToFString(err->localizedDescription()));
			}
            else if(bAddedBinaryPSO)
            {
                GPSOHarvestCount++;
                if(GMetalBinaryCacheDebugOutput && GPSOHarvestCount % 100)
                {
                    UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: Harvested PSO count: %d", GPSOHarvestCount.load());
                }
            }
		}
	}
}

static void RelatePipelineStateToCache(const MTL::ComputePipelineDescriptor* PipelineDesc, NS::UInteger * outPipelineOpts)
{
	if (GPSOBinaryArchive && (GPSOCacheMode != CacheMode::Ignore))
	{
		if (GPSOCacheMode == CacheMode::Recreate || GPSOCacheMode == CacheMode::Append)
		{
			NS::Error* err = nullptr;
            bool bAddedBinaryPSO = GPSOBinaryArchive->addComputePipelineFunctions(PipelineDesc, &err);
			if (err)
			{
				UE_LOGF(LogMetal, Warning, "Metal Pipeline Cache: Error adding Pipeline Functions to Binary Archive: %ls", *NSStringToFString(err->localizedDescription()));
			}
            else if(bAddedBinaryPSO)
            {
                GPSOHarvestCount++;
                if(GMetalBinaryCacheDebugOutput && GPSOHarvestCount % 100)
                {
                    UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: Harvested PSO count: %d", GPSOHarvestCount.load());
                }
            }
		}
	}
}

/**
 * Harvester implementation using global PSO binary archive state.
 * Wraps the existing RelatePipelineStateToCache() functionality.
 */
class FMetalGlobalBinaryArchiveHarvester : public IMetalBinaryArchiveHarvester
{
public:
	virtual void HarvestRenderPipeline(const MTL::RenderPipelineDescriptor* Descriptor) override
	{
		NS::UInteger Unused = 0;
		RelatePipelineStateToCache(Descriptor, &Unused);
	}

	virtual void HarvestComputePipeline(const MTL::ComputePipelineDescriptor* Descriptor) override
	{
		NS::UInteger Unused = 0;
		RelatePipelineStateToCache(Descriptor, &Unused);
	}
};

static FMetalGlobalBinaryArchiveHarvester GBinaryArchiveHarvester;

IMetalBinaryArchiveHarvester* GetMetalBinaryArchiveHarvester()
{
	return &GBinaryArchiveHarvester;
}

void MetalConsoleCommandSavePipelineFileCache()
{
	UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: requesting PSO save...");
	{
		if (GPSOBinaryArchive && (GPSOCacheMode == CacheMode::Recreate || GPSOCacheMode == CacheMode::Append))
		{
			NS::URL* url = PipelineCacheSaveLocation();
			UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: Serialize harvested PSOs to: %s", url->fileSystemRepresentation());
            UE_LOGF(LogMetal, Log, "Metal Pipeline Cache: Serialized PSO Count: %d", GPSOHarvestCount.load());
            
			NS::Error* err = nullptr;
			GPSOBinaryArchive->serializeToURL(url, &err);
			if (err)
			{
				UE_LOGF(LogMetal, Error, "Metal Pipeline Cache: Error Serializing binary archive: %ls", *NSStringToFString(err->localizedDescription()));
			}
		}
	}
}

static FAutoConsoleCommand SavePipelineCacheCmd(
    TEXT("rhi.Metal.ShaderPipelineCache.Save"),
    TEXT("Save the current pipeline file cache."),
    FConsoleCommandDelegate::CreateStatic(MetalConsoleCommandSavePipelineFileCache));

#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
/**
 * Adds the function constants Metal Shader Converter's geometry emulation requires (as in IRRuntimeNewGeometryEmulationPipeline)
 * to a shader's specialization constants. Takes ownership of InValues, which may be null.
 * @param VertexOutputSizeInBytes the paired vertex shader's output size, required by the geometry (mesh) function only.
 */
static MTL::FunctionConstantValues* AddGeometryEmulationFunctionConstants(MTL::FunctionConstantValues* InValues, const uint32* VertexOutputSizeInBytes)
{
	MTL::FunctionConstantValues* Values = InValues ? InValues : MTL::FunctionConstantValues::alloc()->init();

	bool bTessellationEnabled = false;
	Values->setConstantValue(&bTessellationEnabled, MTL::DataTypeBool, NS::String::string("tessellationEnabled", NS::UTF8StringEncoding));

	if (VertexOutputSizeInBytes)
	{
		int32 OutputSize = (int32)*VertexOutputSizeInBytes;
		Values->setConstantValue(&OutputSize, MTL::DataTypeInt, NS::String::string("vertex_shader_output_size_fc", NS::UTF8StringEncoding));
	}

	return Values;
}
#endif

static FMetalShaderPipelinePtr CreateMTLRenderPipeline(FMetalDevice& Device, bool const bSync, FMetalGraphicsPipelineKey const& Key, const FGraphicsPipelineStateInitializer& Init, FMetalGraphicsPipelineState const* State)
{
	check(GPSOCacheMode != CacheMode::Uninitialized);

    FMetalVertexShader* VertexShader = (FMetalVertexShader*)Init.BoundShaderState.VertexShaderRHI;
    FMetalPixelShader* PixelShader = (FMetalPixelShader*)Init.BoundShaderState.PixelShaderRHI;

#if PLATFORM_SUPPORTS_MESH_SHADERS
    FMetalMeshShader* MeshShader = (FMetalMeshShader*)Init.BoundShaderState.GetMeshShader();
    FMetalAmplificationShader* AmplificationShader = (FMetalAmplificationShader*)Init.BoundShaderState.GetAmplificationShader();
#endif
    
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    FMetalGeometryShader* GeometryShader = (FMetalGeometryShader*)Init.BoundShaderState.GetGeometryShader();
#endif

    FMetalShaderPipeline* Pipeline = nullptr;

    // Standard render pipeline path (vertex/pixel shaders, no geometry emulation)
    if (VertexShader
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
        && !GeometryShader  // No geometry shader - use standard render path
#endif
	)
    {
		NS::Error* Error = nullptr;

		uint32 const NumActiveTargets = Init.ComputeNumValidRenderTargets();
        check(NumActiveTargets <= MaxSimultaneousRenderTargets);

		Pipeline = new FMetalShaderPipeline(Device);
		METAL_DEBUG_OPTION(FMemory::Memzero(Pipeline->ResourceMask, sizeof(Pipeline->ResourceMask)));

		FMetalVertexDeclaration* VertexDecl = (FMetalVertexDeclaration*)Init.BoundShaderState.VertexDeclarationRHI;
		MTLVertexDescriptorPtr MaskedVertexDesc = GetMaskedVertexDescriptor(VertexDecl->Layout.VertexDesc, VertexShader->Bindings.InOutMask);

		// Create stage-in linked shader references if needed (for bindless path)
		TArray<FMetalShaderReference> VertexLinkedShaders;
#if METAL_USE_METAL_SHADER_CONVERTER
		if (IsMetalBindlessEnabled() && State->StageInFunctionBytecode.Num() > 0)
		{
			dispatch_data_t LibraryData = dispatch_data_create(State->StageInFunctionBytecode.GetData(), State->StageInFunctionBytecode.Num(), nil, DISPATCH_DATA_DESTRUCTOR_DEFAULT);

			FMetalCompilationResult LibResult = Device.GetCompiler()->CompileLibrary(LibraryData);
			if (!LibResult.bSuccess)
			{
				UE_LOGF(LogMetal, Error, "Failed to compile stage-in library: %ls", LibResult.Error ? *NSStringToFString(LibResult.Error->description()) : TEXT("Unknown error"));
				delete Pipeline;
				return nullptr;
			}

			MTLLibraryPtr StageInLib = LibResult.Library;

			// Add shader reference for the stage-in function
			// The compiler will create the appropriate linked function type (MTL::LinkedFunctions or MTL4::StaticLinkingDescriptor)
			FMetalShaderReference StageInRef;
			StageInRef.Library = StageInLib;
			StageInRef.FunctionName = TEXT("irconverter_stage_in_shader");
			VertexLinkedShaders.Add(StageInRef);
		}
#endif

		bool bEnableValidation = false;
#if !UE_BUILD_SHIPPING
		if (Device.IsShaderValidationEnabled())
		{
			switch ((EMetalShaderValidationType)GMetalShaderValidationType)
			{
				case EMetalShaderValidationType::All:
				case EMetalShaderValidationType::RenderPipelineOnly:
					bEnableValidation = true;
					break;
				case EMetalShaderValidationType::ShaderName:
					if ((PixelShader && FString(PixelShader->GetShaderName()).Contains(GMetalShaderValidationShaderName)) ||
						(VertexShader && FString(VertexShader->GetShaderName()).Contains(GMetalShaderValidationShaderName)))
					{
						bEnableValidation = true;
					}
					break;
				default:
					break;
			}
		}
#endif

		FMetalBlendState* BlendState = (FMetalBlendState*)Init.BlendState;
		FMetalRenderPipelineConfig Config = BuildRenderPipelineConfig(
			Device,
			VertexShader,
			PixelShader,
			Init,
			BlendState,
			IsMetalBindlessEnabled() ? nullptr : MaskedVertexDesc.get(),
			VertexLinkedShaders,
			((GPSOCacheMode == CacheMode::Append) || (GPSOCacheMode == CacheMode::Use)) ? GPSOBinaryArchive : nullptr,
			bEnableValidation);

		Config.Harvester = &GBinaryArchiveHarvester;

#if ENABLE_METAL_GPUPROFILE
		NS::String* VertexName = VertexShader->GetFunctionNameNS();
		NS::String* FragmentName = PixelShader ? PixelShader->GetFunctionNameNS() : NS::String::string("", NS::UTF8StringEncoding);
		FString Label = FString::Printf(TEXT("%s+%s"), *NSStringToFString(VertexName), *NSStringToFString(FragmentName));
		Config.Label = FStringToNSString(Label);
#endif

		NS::UInteger RenderOption = MTL::PipelineOptionNone;
		if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
		{
			RenderOption = MTL::PipelineOptionArgumentInfo | MTL::PipelineOptionBufferTypeInfo;
		}

		FMetalPipelineResult PipelineResult = Device.GetCompiler()->CreateRenderPipeline(Config, (MTL::PipelineOption)RenderOption);
		Pipeline->RenderPipelineState = PipelineResult.RenderPipeline;
		Pipeline->RenderPipelineReflection = PipelineResult.RenderReflection;
		Error = PipelineResult.Error;

		UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Failed to generate a pipeline state object: %ls", Error ? *NSStringToFString(Error->description()) : TEXT("Unknown error"));
		UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Vertex shader: %ls", *NSStringToFString(VertexShader->GetSourceCode()));
		UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Pixel shader: %ls", PixelShader ? *NSStringToFString(PixelShader->GetSourceCode()) : TEXT("NULL"));
		UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Vertex Descriptor: %ls", *NSStringToFString(VertexDecl->Layout.VertexDesc->description()));
		UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Masked Vertex Descriptor: %ls", *NSStringToFString(MaskedVertexDesc->description()));
		UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Failed to generate a render pipeline state object:\n\n %ls\n\n", Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));

		// We need to pass a failure up the chain, so we'll clean up here.
		if (Pipeline->RenderPipelineState.get() == nullptr)
		{
			delete Pipeline;
			return nullptr;
		}

#if METAL_DEBUG_OPTIONS
		// Reset the pipeline descriptor to release MTLFunction/MTLLibrary references it retains.
		Pipeline->RenderDesc.reset();

		Pipeline->VertexSource = VertexShader->GetSourceCode();
		Pipeline->VertexSource->retain();

		Pipeline->FragmentSource = PixelShader ? PixelShader->GetSourceCode() : nullptr;
		if (Pipeline->FragmentSource)
		{
			Pipeline->FragmentSource->retain();
		}
#endif
#if METAL_DEBUG_OPTIONS
		if (GFrameCounter > 3)
		{
			UE_LOGF(LogMetal, Verbose, "Created a hitchy pipeline state for hash %llx %llx %llx", (uint64)Key.RenderPipelineHash.RasterBits, (uint64)(Key.RenderPipelineHash.TargetBits), (uint64)Key.VertexDescriptorHash.VertexDescHash);
		}
#endif
    }
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
    // Geometry shader emulation path - uses mesh pipeline with vertex->object, geometry->mesh mapping
    else if (VertexShader && GeometryShader)
	{
		NS::Error* Error = nullptr;

		uint32 const NumActiveTargets = Init.ComputeNumValidRenderTargets();
		check(NumActiveTargets <= MaxSimultaneousRenderTargets);

		Pipeline = new FMetalShaderPipeline(Device);
		METAL_DEBUG_OPTION(FMemory::Memzero(Pipeline->ResourceMask, sizeof(Pipeline->ResourceMask)));

		// Stage-in linked shader refs (required by config)
		TArray<FMetalShaderReference> ObjectLinkedShaders;
		if (State->StageInFunctionBytecode.Num() > 0)
		{
			dispatch_data_t LibraryData = dispatch_data_create(State->StageInFunctionBytecode.GetData(), State->StageInFunctionBytecode.Num(), nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);

			FMetalCompilationResult LibResult = Device.GetCompiler()->CompileLibrary(LibraryData);
			if (!LibResult.bSuccess)
			{
				UE_LOGF(LogMetal, Error, "Failed to compile stage-in library: %ls", LibResult.Error ? *NSStringToFString(LibResult.Error->description()) : TEXT("Unknown error"));
				delete Pipeline;
				return nullptr;
			}

			MTLLibraryPtr StageInLib = LibResult.Library;

			FMetalShaderReference StageInRef;
			StageInRef.Library = StageInLib;
			StageInRef.FunctionName = TEXT("irconverter_stage_in_shader");
			ObjectLinkedShaders.Add(StageInRef);
		}

		bool bEnableValidation = false;
		if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
		{
			bEnableValidation = true;
		}

		FMetalBlendState* BlendState = (FMetalBlendState*)Init.BlendState;
		FMetalMeshRenderPipelineConfig Config = BuildMeshRenderPipelineConfig(
			Device, PixelShader, Init, BlendState, ObjectLinkedShaders, nullptr, bEnableValidation);

		// Set shader references for geometry emulation:
		// Object shader = vertex shader's object function (for geometry emulation)
		Config.ObjectShader.Library = VertexShader->GetLibrary();
		Config.ObjectShader.FunctionName = NSStringToFString(VertexShader->GetObjectFunctionNameNS());
		Config.ObjectShader.ConstantValues = NS::TransferPtr(AddGeometryEmulationFunctionConstants(
			VertexShader->BuildFunctionConstantValues(Init.BoundShaderState.VertexShaderSpecializationConstants), nullptr));

		Config.MeshShader.Library = GeometryShader->GetLibrary();
		Config.MeshShader.FunctionName = NSStringToFString(GeometryShader->GetFunctionNameNS());
		Config.MeshShader.ConstantValues = NS::TransferPtr(AddGeometryEmulationFunctionConstants(
			GeometryShader->BuildFunctionConstantValues(Init.BoundShaderState.GeometryShaderSpecializationConstants), &VertexShader->Bindings.OutputSizeVS));

#if ENABLE_METAL_GPUPROFILE
		FString LabelName = FString::Printf(TEXT("%s+%s+%s"),
			*Config.MeshShader.FunctionName,
			*Config.ObjectShader.FunctionName,
			!Config.FragmentShader.FunctionName.IsEmpty() ? *Config.FragmentShader.FunctionName : TEXT(""));
		Config.Label = FStringToNSString(LabelName);
#endif

		NS::UInteger RenderOption = MTL::PipelineOptionNone;
        if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
        {
            RenderOption = MTL::PipelineOptionArgumentInfo | MTL::PipelineOptionBufferTypeInfo;
        }

        // Note: Binary Archive does not support Mesh shaders, so no RelatePipelineStateToCache call
        FMetalPipelineResult PipelineResult = Device.GetCompiler()->CreateMeshRenderPipeline(Config, (MTL::PipelineOption)RenderOption);
        Pipeline->RenderPipelineState = PipelineResult.RenderPipeline;
        Pipeline->RenderPipelineReflection = PipelineResult.RenderReflection;
        Error = PipelineResult.Error;

        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Failed to generate a pipeline state object: %ls", Error ? *NSStringToFString(Error->description()) : TEXT("Unknown error"));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Mesh shader: %ls", *NSStringToFString(GeometryShader->GetSourceCode()));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Object shader: %ls", *NSStringToFString(VertexShader->GetSourceCode()));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Pixel shader: %ls", PixelShader ? *NSStringToFString(PixelShader->GetSourceCode()) : TEXT("NULL"));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Failed to generate a mesh render pipeline state object:\n\n %ls\n\n", Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));

        // We need to pass a failure up the chain, so we'll clean up here.
		if(Pipeline->RenderPipelineState.get() == nullptr)
		{
			delete Pipeline;
			return nullptr;
		}
#if METAL_DEBUG_OPTIONS
        Pipeline->MeshSource = GeometryShader->GetSourceCode();
        Pipeline->ObjectSource = VertexShader->GetSourceCode();
        // The pipeline destructor releases FragmentSource; the string is owned by the shader.
        Pipeline->FragmentSource = PixelShader ? PixelShader->GetSourceCode() : nil;
        if (Pipeline->FragmentSource)
        {
            Pipeline->FragmentSource->retain();
        }
#endif
    }
#endif
#if PLATFORM_SUPPORTS_MESH_SHADERS
    // Native mesh shader pipeline path
    else if (MeshShader)
    {
        NS::Error* Error = nullptr;

        uint32 const NumActiveTargets = Init.ComputeNumValidRenderTargets();
        check(NumActiveTargets <= MaxSimultaneousRenderTargets);

        Pipeline = new FMetalShaderPipeline(Device);
        METAL_DEBUG_OPTION(FMemory::Memzero(Pipeline->ResourceMask, sizeof(Pipeline->ResourceMask)));

		bool bEnableValidation = false;
		if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
		{
			bEnableValidation = true;
		}

		// Native mesh shaders don't use linked shaders (no stage-in function needed)
		FMetalBlendState* BlendState = (FMetalBlendState*)Init.BlendState;
		TArray<FMetalShaderReference> EmptyLinkedShaders;
		FMetalMeshRenderPipelineConfig Config = BuildMeshRenderPipelineConfig(
			Device, PixelShader, Init, BlendState, EmptyLinkedShaders, nullptr, bEnableValidation);

		// Mesh shader (required)
		Config.MeshShader.Library = MeshShader->GetLibrary();
		Config.MeshShader.FunctionName = NSStringToFString(MeshShader->GetFunctionNameNS());
		Config.MeshShader.ConstantValues = NS::TransferPtr(
			MeshShader->BuildFunctionConstantValues(Init.BoundShaderState.MeshShaderSpecializationConstants));

		if (AmplificationShader)
		{
			Config.ObjectShader.Library = AmplificationShader->GetLibrary();
			Config.ObjectShader.FunctionName = NSStringToFString(AmplificationShader->GetFunctionNameNS());
			Config.ObjectShader.ConstantValues = NS::TransferPtr(
				AmplificationShader->BuildFunctionConstantValues(Init.BoundShaderState.AmplificationShaderSpecializationConstants));
		}

#if ENABLE_METAL_GPUPROFILE
		FString LabelName = FString::Printf(TEXT("%s+%s+%s"),
			*Config.MeshShader.FunctionName,
			!Config.ObjectShader.FunctionName.IsEmpty() ? *Config.ObjectShader.FunctionName : TEXT(""),
			!Config.FragmentShader.FunctionName.IsEmpty() ? *Config.FragmentShader.FunctionName : TEXT(""));
		Config.Label = FStringToNSString(LabelName);
#endif

		NS::UInteger RenderOption = MTL::PipelineOptionNone;
		if (Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
		{
			RenderOption = MTL::PipelineOptionArgumentInfo | MTL::PipelineOptionBufferTypeInfo;
		}

        // Note: Binary Archive does not support Mesh shaders, so no RelatePipelineStateToCache call
        FMetalPipelineResult PipelineResult = Device.GetCompiler()->CreateMeshRenderPipeline(Config, (MTL::PipelineOption)RenderOption);
        Pipeline->RenderPipelineState = PipelineResult.RenderPipeline;
        Pipeline->RenderPipelineReflection = PipelineResult.RenderReflection;
        Error = PipelineResult.Error;

        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Failed to generate a pipeline state object: %ls", Error ? *NSStringToFString(Error->description()) : TEXT("Unknown error"));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Mesh shader: %ls", *NSStringToFString(MeshShader->GetSourceCode()));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Object shader: %ls", AmplificationShader ? *NSStringToFString(AmplificationShader->GetSourceCode()) : TEXT("NULL"));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Pixel shader: %ls", PixelShader ? *NSStringToFString(PixelShader->GetSourceCode()) : TEXT("NULL"));
        UE_CLOGF((Pipeline->RenderPipelineState.get() == nullptr), LogMetal, Error, "Failed to generate a mesh render pipeline state object:\n\n %ls\n\n", Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));

        // We need to pass a failure up the chain, so we'll clean up here.
        if(Pipeline->RenderPipelineState.get() == nullptr)
        {
			delete Pipeline;
            return nullptr;
        }

#if METAL_DEBUG_OPTIONS
		// Reset the pipeline descriptor to release MTLFunction/MTLLibrary references it retains.
		Pipeline->MeshRenderDesc.reset();

        Pipeline->MeshSource = MeshShader->GetSourceCode();
        Pipeline->ObjectSource = AmplificationShader ? AmplificationShader->GetSourceCode() : nil;
        // The pipeline destructor releases FragmentSource; the string is owned by the shader.
        Pipeline->FragmentSource = PixelShader ? PixelShader->GetSourceCode() : nil;
        if (Pipeline->FragmentSource)
        {
            Pipeline->FragmentSource->retain();
        }
#endif
    }
#endif
    else
    {
        checkNoEntry();
    }

	if (Pipeline && Device.GetRuntimeDebuggingLevel() >= EMetalDebugLevelFastValidation)
	{
		Pipeline->InitResourceMask(Init);
	}
	
    return !bSync ? nullptr : FMetalShaderPipelinePtr(Pipeline);
}

FMetalShaderPipelinePtr GetMTLRenderPipeline(bool const bSync, FMetalGraphicsPipelineState const* State, const FGraphicsPipelineStateInitializer& Init)
{
	return FMetalShaderPipelineCache::Get().GetRenderPipeline(bSync, State, Init);
}

void ReleaseMTLRenderPipeline(FMetalShaderPipelinePtr Pipeline)
{
	FMetalShaderPipelineCache::Get().ReleaseRenderPipeline(Pipeline);
}

FMetalPipelineStateCacheManager::FMetalPipelineStateCacheManager(FMetalDevice& Device)
{
	FMetalShaderPipelineCache::Create(Device);
	
#if PLATFORM_IOS
	ApplicationWillDeactivateDelegateHandle = FCoreDelegates::ApplicationWillDeactivateDelegate.AddStatic(&FShaderPipelineCache::PauseBatching);
	ApplicationHasReactivatedDelegateHandle = FCoreDelegates::ApplicationHasReactivatedDelegate.AddStatic(&FShaderPipelineCache::ResumeBatching);
	
	OnShaderPipelineCachePreOpenDelegate = FShaderPipelineCache::GetCachePreOpenDelegate().AddRaw(this, &FMetalPipelineStateCacheManager::OnShaderPipelineCachePreOpen);
	OnShaderPipelineCacheOpenedDelegate = FShaderPipelineCache::GetCacheOpenedDelegate().AddRaw(this, &FMetalPipelineStateCacheManager::OnShaderPipelineCacheOpened);
	OnShaderPipelineCachePrecompilationCompleteDelegate = FShaderPipelineCache::GetPrecompilationCompleteDelegate().AddRaw(this, &FMetalPipelineStateCacheManager::OnShaderPipelineCachePrecompilationComplete);
#endif
}

FMetalPipelineStateCacheManager::~FMetalPipelineStateCacheManager()
{
	FCoreDelegates::ApplicationWillDeactivateDelegate.Remove(ApplicationWillDeactivateDelegateHandle);
	FCoreDelegates::ApplicationHasReactivatedDelegate.Remove(ApplicationHasReactivatedDelegateHandle);
	
	if (OnShaderPipelineCacheOpenedDelegate.IsValid())
	{
		FShaderPipelineCache::GetCacheOpenedDelegate().Remove(OnShaderPipelineCacheOpenedDelegate);
	}
	
	if (OnShaderPipelineCachePrecompilationCompleteDelegate.IsValid())
	{
		FShaderPipelineCache::GetPrecompilationCompleteDelegate().Remove(OnShaderPipelineCachePrecompilationCompleteDelegate);
	}
}

void FMetalPipelineStateCacheManager::OnShaderPipelineCachePreOpen(FString const& Name, EShaderPlatform Platform, bool& bReady)
{
	// only do this when haven't gotten a full pso cache already
	struct stat FileInfo;
	static FString PrivateWritePathBase = FString([NSSearchPathForDirectoriesInDomains(NSLibraryDirectory, NSUserDomainMask, YES) objectAtIndex:0]) + TEXT("/");
	FString Result = PrivateWritePathBase + FString([NSString stringWithFormat:@"/Caches/%@/com.apple.metal/functions.data", [NSBundle mainBundle].bundleIdentifier]);
	FString Result2 = PrivateWritePathBase + FString([NSString stringWithFormat:@"/Caches/%@/com.apple.metal/usecache.txt", [NSBundle mainBundle].bundleIdentifier]);
	if (stat(TCHAR_TO_UTF8(*Result), &FileInfo) != -1 && ((FileInfo.st_size / 1024 / 1024) > GMetalCacheMinSize) && stat(TCHAR_TO_UTF8(*Result2), &FileInfo) != -1)
	{
		bReady = false;
		FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Background);
	}
	else
	{
		bReady = true;
		FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Precompile);
	}
}

void FMetalPipelineStateCacheManager::OnShaderPipelineCacheOpened(FString const& Name, EShaderPlatform Platform, uint32 Count, const FGuid& VersionGuid, FShaderPipelineCache::FShaderCachePrecompileContext& ShaderCachePrecompileContext)
{
	ShaderCachePrecompileContext.SetPrecompilationIsSlowTask();
}

void FMetalPipelineStateCacheManager::OnShaderPipelineCachePrecompilationComplete(uint32 Count, double Seconds, const FShaderPipelineCache::FShaderCachePrecompileContext& ShaderCachePrecompileContext)
{
	// Want to ignore any subsequent Shader Pipeline Cache opening/closing, eg when loading modules
	FShaderPipelineCache::GetCachePreOpenDelegate().Remove(OnShaderPipelineCachePreOpenDelegate);
	FShaderPipelineCache::GetCacheOpenedDelegate().Remove(OnShaderPipelineCacheOpenedDelegate);
	FShaderPipelineCache::GetPrecompilationCompleteDelegate().Remove(OnShaderPipelineCachePrecompilationCompleteDelegate);
	OnShaderPipelineCachePreOpenDelegate.Reset();
	OnShaderPipelineCacheOpenedDelegate.Reset();
	OnShaderPipelineCachePrecompilationCompleteDelegate.Reset();
}
