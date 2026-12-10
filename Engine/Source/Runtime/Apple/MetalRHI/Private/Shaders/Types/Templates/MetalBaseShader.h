// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalBaseShader.h: Metal RHI Base Shader Class Template.
=============================================================================*/

#pragma once

#include "Apple/ScopeAutoreleasePool.h"
#include "Containers/Set.h"
#include "Misc/Paths.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "MetalCommandQueue.h"
#include "MetalCompiler.h"
#include "MetalDevice.h"
#include "MetalProfiler.h"
#include "MetalShaderResources.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "Serialization/MemoryReader.h"
#include "Shaders/Debugging/MetalShaderDebugCache.h"
#include "Shaders/MetalCompiledShaderKey.h"
#include "Shaders/MetalCompiledShaderCache.h"
#include "Shaders/MetalShaderUnloadHooks.h"
#include "Templates/SharedPointer.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RHICoreShader.h"
#include <atomic>


extern MTL::LanguageVersion ValidateVersion(uint32 Version);

/** Set to 1 to enable shader debugging (makes the driver save the shader source) */
#define DEBUG_METAL_SHADERS (UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT)


class FMetalShaderPipeline;
class FMetalUnloadingIoStoreShaderCodeArchive;
typedef TSharedPtr<FMetalShaderPipeline, ESPMode::ThreadSafe> FMetalShaderPipelinePtr;

/**
 * Metal objects created for a shader. Owned separately from the shader so that the shader library it was created from can
 * release them before the library's memory is unmapped, without touching a shader that may be getting destroyed.
 */
struct FMetalShaderObjects
{
	~FMetalShaderObjects()
	{
		Release();
	}

	/**
	 * Releases owned Metal objects and evicts tracked cache entries. Idempotent. Callers must stop requesting functions and
	 * pipelines before release. Pending async results cannot repopulate the cache.
	 */
	void Release()
	{
		FScopeLock PipelinesScopeLock(&ComputePipelinesLock);
		FScopeLock IndirectCommandBufferPipelineScopeLock(&IndirectCommandBufferPipelineLock);
		FWriteScopeLock WriteLock(Lock);
		FScopeLock ReleasedScopeLock(&ReleasedLock);
		bReleased = true;
		for (const FMetalCompiledShaderKey& Key : CompiledShaderCacheKeys)
		{
			GetMetalCompiledShaderCache().Remove(Key);
		}
		CompiledShaderCacheKeys.Empty();
		ComputePipelines.Empty();
		IndirectCommandBufferComputePipeline.Reset();
		Functions.Empty();
		Library.reset();
	}

	/** Guards Library, Functions and CompiledShaderCacheKeys, and the owning shader's LibraryFunctionIndex. */
	mutable FRWLock Lock;

	// This is the MTLLibrary for the shader so we can dynamically refine the MTLFunction
	MTLLibraryPtr Library;

	// Compiled MTLFunctions keyed by spec const hash (0 = unspecialized).
	TMap<uint64, MTLFunctionPtr> Functions;

	/** Compiled shader cache entries this shader looked up or added, including ones only async compiles add. */
	TSet<FMetalCompiledShaderKey> CompiledShaderCacheKeys;

	/** Guards bReleased. Async compile completions take it and may run while Lock is held, so it must never be held while acquiring Lock. */
	FCriticalSection ReleasedLock;
	bool bReleased = false;

	/** Guards ComputePipelines. Held for all of Release, so pipeline creation cannot interleave with it. Acquired before Lock, never while it is held. */
	FCriticalSection ComputePipelinesLock;

	// Compute pipelines keyed by specialization constant hash (0 = no spec constants)
	TMap<uint64, FMetalShaderPipelinePtr> ComputePipelines;

	/**
	 * Guards IndirectCommandBufferComputePipeline and bIndirectCommandBufferPipelineFailed. Held for a whole variant compile,
	 * which is why it is separate from ComputePipelinesLock: GetPipeline() must not wait on a variant compile, except
	 * behind a Release(). Acquired after ComputePipelinesLock and before Lock.
	 */
	FCriticalSection IndirectCommandBufferPipelineLock;

	/**
	 * Unspecialized compute pipeline created with indirect command buffer support, for native shader bundle dispatch. Bundles
	 * that use it hold references until the GPU has run them; the last reference removes it from residency.
	 */
	FMetalShaderPipelinePtr IndirectCommandBufferComputePipeline;

	/** Set once the indirect command buffer variant failed to compile, so it is not recompiled on every bundle. */
	bool bIndirectCommandBufferPipelineFailed = false;

	// Idle shader unloader state (MetalUnloadingIoStoreShaderCodeArchive.cpp). Left at its defaults while the unloader is inactive.

	/** The device Library is rebuilt through. Set by Init, before the shader is shared with any other thread. */
	FMetalDevice* Device = nullptr;

	/** When Library was last handed out or rebuilt. The hand-out stamps it without Lock; the unload pass compares it under Lock. */
	std::atomic<double> LastUsedTime{0.0};

	/** The archive Library can be rebuilt from, null until the shader is registered and once that archive detaches. Guarded by Lock. */
	FMetalUnloadingIoStoreShaderCodeArchive* UnloaderArchive = nullptr;

	/** Index of the shader in UnloaderArchive. Guarded by Lock. */
	int32 ShaderIndex = INDEX_NONE;
};

struct FMetalShaderData
{
    /** External bindings for this shader. */
    FMetalShaderBindings Bindings;
    
    /* Argument encoders for shader IABs */
    TMap<uint32, MTL::ArgumentEncoder*> ArgumentEncoders;

    /* Tier1 Argument buffer bitmasks */
    TMap<uint32, TBitArray<>> ArgumentBitmasks;

    /* Uniform buffer static slots */
    TArray<FUniformBufferStaticSlot> StaticSlots;

    /** The binding for the buffer side-table if present */
    int32 SideTableBinding = -1;

    /** CRC & Len for name disambiguation */
    uint32 SourceLen = 0;
    uint32 SourceCRC = 0;

    /** Number of specialization constants declared by this shader (0 if none). */
    int32 NumSpecializationConstants = 0;

    /** Unique identifier for the owning FRHIShaderLibrary, used to scope the compiled shader cache per library. 0 if no library. */
    uint64 LibrarySeed = 0;

    /** True when Init built the library from the offline compiled code, the only thing it can be rebuilt from. */
    bool bOfflineCompiled = false;

    /** The shader's Metal objects. Never reassigned. Separate allocation lets expired archive weak pointers retain only the control block. */
    const TSharedRef<FMetalShaderObjects> Objects = MakeShareable(new FMetalShaderObjects());

    /** The debuggable text source */
    NS::String* MetalCodeNSString = nullptr;

    /** Index of the function (in the library) pointing to the function requested by the user (when GetCompiledFunction() is called with an explicit index). */
    uint32 LibraryFunctionIndex = -1;

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    /** Human-readable shader name (FShaderCodeName) for capture labels; empty when shader debug names are stripped. */
    FString DebugLabelName;
#endif

    /**
     * Build an MTL::FunctionConstantValues* from a spec-const value array. Returns nullptr when SpecConstants is empty.
     * The shader's MSC flag selects between the IRRuntime layout (UInt4-per-constant) and the direct MTL::DataTypeInt path.
     * Caller owns the returned pointer and must release() when finished.
     */
    MTL::FunctionConstantValues* BuildFunctionConstantValues(const FSpecializationContainerType& SpecConstants) const
    {
        if (SpecConstants.IsEmpty())
        {
            return nullptr;
        }

        MTL::FunctionConstantValues* Values = MTL::FunctionConstantValues::alloc()->init();
#if METAL_USE_METAL_SHADER_CONVERTER
        const bool bUseMSC = EnumHasAnyFlags(Bindings.Flags, EMetalBindingsFlags::UseMetalShaderConverter);
#endif
        for (int32 i = 0; i < SpecConstants.Num(); ++i)
        {
#if METAL_USE_METAL_SHADER_CONVERTER
            if (bUseMSC)
            {
                // MSC function constants require MTLDataTypeUInt4 (16 bytes per constant)
                IRRuntimeFunctionConstantValue FCValue = {};
                FCValue.i0 = SpecConstants[i];
                IRRuntimeSetFunctionConstantValue(Values, (uint16_t)i, &FCValue);
                continue;
            }
#endif
            int32 Value = SpecConstants[i];
            Values->setConstantValue(&Value, MTL::DataTypeInt, NS::UInteger(i));
        }
        return Values;
    }
};

/**
 * Builds an MTLLibrary from the offline compiled code SourceCode & BufferSize locate inside CreateShaderDesc.Code.
 * Shared by Init and the idle shader unloader, which rebuilds a library it released from the very same code.
 */
inline MTLLibraryPtr MetalBuildShaderLibrary(FMetalDevice& Device, const FRHICreateShaderDesc& CreateShaderDesc, const ANSICHAR* SourceCode, uint32 BufferSize, uint64 LibrarySeed)
{
	dispatch_data_t GCDBuffer;
	if (CreateShaderDesc.CodeOwner.IsValid())
	{
		// Hold a reference until the MTLLibrary is done using it
		__block auto OwnerCopy = CreateShaderDesc.CodeOwner;
		GCDBuffer = dispatch_data_create(SourceCode, BufferSize, nil, ^{
			OwnerCopy.Reset();
		});

		// Append seed data after the metallib content to prevent Metal's
		// newLibrary cache from returning a cached library. Metal's cache key appears
		// to be based on the full dispatch_data bytes, so appending unique data
		// ensures each library is treated as distinct.
		if (LibrarySeed != 0)
		{
			uint64* SeedData = new uint64;
			*SeedData = LibrarySeed;
			dispatch_data_t SeedBuffer = dispatch_data_create(SeedData, sizeof(uint64), nil, ^{ delete SeedData; });
			dispatch_data_t CombinedBuffer = dispatch_data_create_concat(GCDBuffer, SeedBuffer);
			dispatch_release(GCDBuffer);
			dispatch_release(SeedBuffer);
			GCDBuffer = CombinedBuffer;
		}
	}
	else
	{
		// Create a copy of the memory
		GCDBuffer = dispatch_data_create(SourceCode, BufferSize, nil, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
	}

	// load up the already compiled shader
	FMetalCompilationResult CompileResult = Device.GetCompiler()->CompileLibrary(GCDBuffer);
	dispatch_release(GCDBuffer);

	if (!CompileResult.bSuccess)
	{
		UE_LOGF(LogMetal, Display, "Failed to create library: %ls", *NSStringToFString(CompileResult.Error->description()));
	}

	return CompileResult.Library;
}

template<typename BaseResourceType, int32 ShaderType>
class TMetalBaseShader : public BaseResourceType, public FMetalShaderData
{
public:
	enum
	{
		StaticFrequency = ShaderType
	};

	TMetalBaseShader(FMetalDevice& MetalDevice) : Device(MetalDevice)
	{
		// void
	}

	virtual ~TMetalBaseShader()
	{
		this->Destroy();
	}

	void Init(const FRHICreateShaderDesc& CreateShaderDesc, FMetalCodeHeader& Header, MTLLibraryPtr InLibrary, bool bBinaryCompiled = false, bool bUseExtendedCodeSection = false);
	void Destroy();

	virtual FString GetFunctionName()
	{
		return FString::Printf(TEXT("Main_%0.8x_%0.8x"), SourceLen, SourceCRC);
	}

	/** The shader's MTLLibrary, for high-level pipeline creation. Rebuilt on demand if the unloader released it. */
	MTLLibraryPtr GetLibrary() const
	{
		if (MetalShaderUnload::IsActive())
		{
			return MetalShaderUnload::GetShaderLibrary(Device, Objects);
		}
		FReadScopeLock ReadLock(Objects->Lock);
		return Objects->Library;
	}

	/**
	 * Gets the shader function name as NS::String for high-level pipeline creation.
	 * Uses the library function index if available, otherwise generates the name.
	 */
	NS::String* GetFunctionNameNS() const
	{
		FReadScopeLock ReadLock(Objects->Lock);
		if (LibraryFunctionIndex != -1 && Objects->Library.get() != nullptr)
		{
			// Autoreleased like the fallback below, so the name outlives a concurrent Release of the library.
			return ((NS::String*)Objects->Library->functionNames()->object(LibraryFunctionIndex))->retain()->autorelease();
		}
		return FStringToNSString(const_cast<TMetalBaseShader*>(this)->GetFunctionName());
	}

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	/** Readable name for GPU-capture debug groups; falls back to the Metal function name when the debug name was stripped. */
	NS::String* GetDebugLabelNS() const
	{
		return DebugLabelName.IsEmpty() ? GetFunctionNameNS() : FStringToNSString(DebugLabelName);
	}
#endif

	/**
	 * Gets the Metal source code as an NSString if available or build a string with the hash & function name inside instead.
	 */
	NS::String* GetSourceCode();

	MTLFunctionPtr GetFunction(const FSpecializationContainerType& SpecConstants = {})
	{
		return GetCompiledFunction(false, -1, false, SpecConstants);
	}

protected:
	bool bIsExtendedBytecode = 0;

#if METAL_RHI_RAYTRACING
	/** 64-bit hash of GetFunctionName() captured at Init, so cache keys built later match the one the function was cached under. */
	uint64 FunctionNameHash = 0;
#endif

	FMetalCompiledShaderKey GetCompiledShaderKey(uint64 SpecConstHash) const
	{
		FMetalCompiledShaderKey Key(SourceLen, SourceCRC, LibrarySeed, SpecConstHash);
#if METAL_RHI_RAYTRACING
		Key.FunctionNameHash = FunctionNameHash;
		Key.bIsExtendedBytecode = bIsExtendedBytecode;
#endif
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
		Key.LibraryFunctionIndex = (int32)LibraryFunctionIndex;
#endif
		return Key;
	}

	FMetalDevice& Device;
	MTLFunctionPtr GetCompiledFunction(bool const bAsync = false, const int32 FunctionIndex = -1, bool bCompileToBinary = false, const FSpecializationContainerType& SpecConstants = {});
};


template<typename BaseResourceType, int32 ShaderType>
void TMetalBaseShader<BaseResourceType, ShaderType>::Init(const FRHICreateShaderDesc& CreateShaderDesc, FMetalCodeHeader& Header, MTLLibraryPtr InLibrary, bool bBinaryCompiled, bool bUseExtendedCodeSection)
{
	FShaderCodeReader ShaderCode(CreateShaderDesc.Code);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	DebugLabelName = ShaderCode.FindOptionalData(FShaderCodeName::Key);
#endif

	FMemoryReaderView Ar(CreateShaderDesc.Code, true);

	Ar.SetLimitSize(ShaderCode.GetActualShaderCodeSize());

	// was the shader already compiled offline?
	uint8 OfflineCompiledFlag;
	Ar << OfflineCompiledFlag;
	check(OfflineCompiledFlag == 0 || OfflineCompiledFlag == 1);

	// get the header
	Header.Serialize(Ar, BaseResourceType::ShaderResourceTable);

	ValidateVersion(Header.Version);

	// The Metal compilers emit the same code with or without CFLAG_ShaderBundle, so every shader is bundle-capable once
	// bundle dispatch is enabled.
	this->SetShaderBundleUsage(GMetalShaderBundleMode >= 1);

#if PLATFORM_SUPPORTS_SPECIALIZATION_CONSTANTS
	if (FDataDrivenShaderPlatformInfo::GetSupportsSpecializationConstants(GMaxRHIShaderPlatform))
	{
		this->SetSpecializationConstants(Header.SpecializationConstantData.Values.Num() > 0);
		this->SetSpecializationExclusions(Header.SpecializationConstantData.GetExclusionMap());
	}
#endif

	SourceLen = Header.SourceLen;
	SourceCRC = Header.SourceCRC;
	NumSpecializationConstants = Header.SpecializationConstantData.Values.Num();

	// If this triggers than a level above us has failed to provide valid shader data and the cook is probably bogus
	UE_CLOGF(Header.SourceLen == 0 || Header.SourceCRC == 0, LogMetal, Fatal, "Invalid Shader Bytecode provided.");

	// remember where the header ended and code (precompiled or source) begins
	int32 CodeOffset = Ar.Tell();
	uint32 BufferSize = ShaderCode.GetActualShaderCodeSize() - CodeOffset;
	const ANSICHAR* SourceCode = (ANSICHAR*)CreateShaderDesc.Code.GetData() + CodeOffset;

	if (bUseExtendedCodeSection)
	{
		int32 ExtendedCodeDataOffset = Header.RayTracing.ExtendedCodeDataOffset;
		int32 ExtendedCodeDataSize = Header.RayTracing.ExtendedCodeDataSize;

		ANSICHAR const* SourceCodeExtended = nullptr;
		if (ExtendedCodeDataOffset != -1 && ExtendedCodeDataSize != -1)
		{
			int32 ExtendedCodeStartOffset = CodeOffset + ExtendedCodeDataOffset;
			SourceCodeExtended = (ANSICHAR*)CreateShaderDesc.Code.GetData() + ExtendedCodeStartOffset;	
		}
		else
		{
			SourceCodeExtended = (ANSICHAR*)ShaderCode.FindOptionalDataAndSize(EShaderOptionalDataKey::VendorExtension, ExtendedCodeDataSize);
		}
		
		check(SourceCodeExtended);
		check(ExtendedCodeDataSize != 0);
		
		BufferSize = (uint32)ExtendedCodeDataSize;
		SourceCode = SourceCodeExtended;
		
		bIsExtendedBytecode = true;
	}

	// Only archived shaders should be in here.
	UE_CLOGF(InLibrary && !(Header.CompileFlags & (1 << CFLAG_Archive)), LogMetal, Warning, "Shader being loaded wasn't marked for archiving but a MTLLibrary was provided - this is unsupported.");

	if (!OfflineCompiledFlag)
	{
		UE_LOGF(LogMetal, Display, "Loaded a text shader (will be slower to load)");
	}

	const bool bOfflineCompile = (OfflineCompiledFlag > 0);
	const bool bUseMetalShaderConverter = EnumHasAnyFlags(Header.Bindings.Flags, EMetalBindingsFlags::UseMetalShaderConverter); 
	
	const ANSICHAR* ShaderSource = ShaderCode.FindOptionalData(EShaderOptionalDataKey::SourceCode);
	bool bHasShaderSource = false;
	static bool bForceTextShaders = false;
	
	if(!bUseMetalShaderConverter)
	{
		bForceTextShaders = FParse::Param(FCommandLine::Get(),TEXT("metalshaderdebug"));
		bHasShaderSource = (ShaderSource && FCStringAnsi::Strlen(ShaderSource) > 0);
	}

	bOfflineCompiled = bOfflineCompile METAL_DEBUG_OPTION(&& !(bHasShaderSource && bForceTextShaders));
	
	if (!bHasShaderSource)
	{
#if !UE_BUILD_SHIPPING
		if(bForceTextShaders)
		{
			MetalCodeNSString = FMetalShaderDebugCache::Get().GetShaderCode(SourceLen, SourceCRC);
			if(MetalCodeNSString)
			{
				MetalCodeNSString->retain();
			}
			else
			{
				UE_LOGF(LogMetal, Warning, "-metalshaderdebug was used but shader source are unavailable, please use r.Shaders.ExtraData=1 or enable AllowsRuntimeShaderCompiling for the platform and add CFLAG_Debug to this shader before cooking.");
			}
		}
#endif
	}
	else if (bOfflineCompile && bHasShaderSource)
	{
		MetalCodeNSString = NS::String::string(ShaderSource, NS::UTF8StringEncoding);
		check(MetalCodeNSString);
		MetalCodeNSString->retain();
	}

	// Until construction finishes no other thread uses Library or Functions, so Init sets them without locking.
	Objects->Library = InLibrary;
	Objects->Device = &Device;

	LibrarySeed = reinterpret_cast<uint64>(CreateShaderDesc.Library);

	bool bNeedsCompiling = false;

#if METAL_RHI_RAYTRACING
	// Only ray tracing shaders override GetFunctionName(); every other name is derived from SourceLen/SourceCRC, which the key already holds.
	if (IsRayTracingShaderFrequency((EShaderFrequency)ShaderType))
	{
		FunctionNameHash = GetMetalFunctionNameHash(GetFunctionName());
	}
#endif

	const FMetalCompiledShaderKey Key = GetCompiledShaderKey(0);
	Objects->CompiledShaderCacheKeys.Add(Key);

	FCachedCompiledShader CachedShader = GetMetalCompiledShaderCache().Find(Key);
	if (CachedShader.Function)
	{
		Objects->Functions.Add(0, CachedShader.Function);
		if (!Objects->Library)
		{
			Objects->Library = CachedShader.Library;
		}
	}
	else
	{
		bNeedsCompiling = true;
	}

	Bindings = Header.Bindings;
	if (bNeedsCompiling || !Objects->Library)
	{
		if (bOfflineCompiled)
		{
			if (InLibrary)
			{
				Objects->Library = InLibrary;
			}
			else
			{
				// Archived shaders should never get in here.
				check(!(Header.CompileFlags & (1 << CFLAG_Archive)) || BufferSize > 0);
				Objects->Library = MetalBuildShaderLibrary(Device, CreateShaderDesc, SourceCode, BufferSize, LibrarySeed);
			}
		}
		else
		{
			MTL_SCOPED_AUTORELEASE_POOL;

			NS::String* ShaderString = ((OfflineCompiledFlag == 0) ? NS::String::string(SourceCode, NS::UTF8StringEncoding) : MetalCodeNSString);

            FString FinalShaderString;
			const FString ShaderName = ShaderCode.FindOptionalData(FShaderCodeName::Key);
			if(ShaderName.Len())
			{
                FinalShaderString = FString::Printf(TEXT("// %s\n"), *ShaderName);
			}

            FinalShaderString += NSStringToFString(ShaderString);
            FinalShaderString.Replace(TEXT("#pragma once"), TEXT(""));
            NS::String* NewShaderString = FStringToNSString(FinalShaderString);

			FMetalCompileOptions CompileOpts;

#if DEBUG_METAL_SHADERS
			static bool bForceFastMath = FParse::Param(FCommandLine::Get(), TEXT("metalfastmath"));
			static bool bForceNoFastMath = FParse::Param(FCommandLine::Get(), TEXT("metalnofastmath"));
			if (bForceNoFastMath)
			{
				CompileOpts.bFastMathEnabled = false;
			}
			else if (bForceFastMath)
			{
				CompileOpts.bFastMathEnabled = true;
			}
			else
#endif
			{
				CompileOpts.bFastMathEnabled = !(Header.CompileFlags & (1 << CFLAG_NoFastMath));
			}

#if !PLATFORM_MAC || DEBUG_METAL_SHADERS
            NS::Dictionary* PreprocessorMacros = nullptr;
#if !PLATFORM_MAC // Pretty sure that as_type-casts work on macOS, but they don't for half2<->uint on older versions of the iOS runtime compiler.
			PreprocessorMacros = NS::Dictionary::dictionary(NS::String::string("1", NS::UTF8StringEncoding),
                                                            NS::String::string("METAL_RUNTIME_COMPILER", NS::UTF8StringEncoding));
#endif
#if DEBUG_METAL_SHADERS
            PreprocessorMacros = NS::Dictionary::dictionary(NS::String::string("1", NS::UTF8StringEncoding),
                                                            NS::String::string("MTLSL_ENABLE_DEBUG_INFO", NS::UTF8StringEncoding));
#endif
            if(PreprocessorMacros)
            {
                CompileOpts.PreprocessorMacros = PreprocessorMacros;
            }
#endif

			MTL::LanguageVersion MetalVersion;
			switch (Header.Version)
			{
                case 8:
                    MetalVersion = MTL::LanguageVersion3_0;
                    break;
				case 7:
					MetalVersion = MTL::LanguageVersion2_4;
					break;
#if PLATFORM_MAC
				case 6:
					MetalVersion = MTL::LanguageVersion2_3;
					break;
				case 5:
					// Fall through
				case 0:
					// Fall through
				default:
					MetalVersion = MTL::LanguageVersion2_2;
					break;
#else
				case 0:
                    MetalVersion = MTL::LanguageVersion2_4;
                    break;
				case 9:
					MetalVersion = MTL::LanguageVersion3_1;
					break;
				default:
					UE_LOGF(LogRHI, Fatal, "Failed to create shader with unknown version %d: %ls", Header.Version, *NSStringToFString(NewShaderString));
					MetalVersion = MTL::LanguageVersion2_4;
					break;
#endif
			}
			CompileOpts.LanguageVersion = MetalVersion;
			CompileOpts.bPreserveInvariance = (ShaderType == SF_Vertex && MetalVersion > MTL::LanguageVersion2_2);

			FMetalCompilationResult CompileResult = Device.GetCompiler()->CompileLibrary(NewShaderString, CompileOpts);
			Objects->Library = CompileResult.Library;

			if (!CompileResult.bSuccess)
			{
				UE_LOGF(LogRHI, Error, "*********** Error\n%ls", *NSStringToFString(NewShaderString));
				UE_LOGF(LogRHI, Fatal, "Failed to create shader: %ls", *NSStringToFString(CompileResult.Error->description()));
			}
			else if (CompileResult.Error != nullptr)
			{
				// Warning...
				UE_LOGF(LogRHI, Warning, "*********** Warning\n%ls", *NSStringToFString(NewShaderString));
				UE_LOGF(LogRHI, Warning, "Created shader with warnings: %ls", *NSStringToFString(CompileResult.Error->description()));
			}

			MetalCodeNSString = NewShaderString;
			MetalCodeNSString->retain();
		}

		// Skip eager function compilation when specialization constants are present;
		// the function will be compiled later in GetFunction with the actual constant values.
		// Geometry shaders (emulated as mesh functions) always need per-pipeline function constants, e.g. the paired vertex shader's output size.
		if (Header.SpecializationConstantData.Values.IsEmpty() && ShaderType != SF_Geometry)
		{
			GetCompiledFunction(true, -1, bBinaryCompiled);
		}
	}
	SideTableBinding = Header.SideTable;

	UE::RHICore::InitStaticUniformBufferSlots(this);

#if RHI_INCLUDE_SHADER_DEBUG_DATA
    this->Debug.ShaderName = GetFunctionName();
#endif
}

template<typename BaseResourceType, int32 ShaderType>
void TMetalBaseShader<BaseResourceType, ShaderType>::Destroy()
{
    if(MetalCodeNSString)
    {
        MetalCodeNSString->release();
        MetalCodeNSString = nullptr;
    }
}

template<typename BaseResourceType, int32 ShaderType>
inline NS::String* TMetalBaseShader<BaseResourceType, ShaderType>::GetSourceCode()
{
	MTL_SCOPED_AUTORELEASE_POOL;
	
	if (!MetalCodeNSString)
	{
        FString ShaderString = FString::Printf(TEXT("Hash: %s, Name: %s"), *BaseResourceType::GetHash().ToString(), *GetFunctionName());
        MetalCodeNSString = FStringToNSString(ShaderString);
        MetalCodeNSString->retain();
	}
	return MetalCodeNSString;
}

template<typename BaseResourceType, int32 ShaderType>
MTLFunctionPtr TMetalBaseShader<BaseResourceType, ShaderType>::GetCompiledFunction(bool const bAsync, const int32 FunctionIndex, bool bCompileToBinary, const FSpecializationContainerType& SpecConstants)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	checkf(NumSpecializationConstants == 0 || SpecConstants.Num() == NumSpecializationConstants,
		TEXT("Shader expects %d specialization constants but %d were provided."), NumSpecializationConstants, SpecConstants.Num());

	const uint64 SpecConstHash = GetMetalSpecializationConstantsHash(SpecConstants);

	// FunctionIndex selects an entry point by index, used by the MSC path for geometry emulation.
	// Only relevant when there are no spec constants — if the requested index has changed, evict
	// the cached functions so a new entry point is compiled.
	const bool bNeedToRecreateFunction = SpecConstants.IsEmpty() && (LibraryFunctionIndex != FunctionIndex);

	// Fast path: read lock — covers the common case where the function is already compiled.
	if (!bNeedToRecreateFunction)
	{
		FReadScopeLock ReadLock(Objects->Lock);
		if (MTLFunctionPtr* Cached = Objects->Functions.Find(SpecConstHash))
		{
			return *Cached;
		}
	}

	// Through GetLibrary(), so that a library the unloader released is rebuilt first. Taken before the write lock
	// below, which isn't recursive. Nothing here writes it back, so a copy is enough.
	const MTLLibraryPtr Library = GetLibrary();

	FWriteScopeLock WriteLock(Objects->Lock);

	if (bNeedToRecreateFunction)
	{
		// Every function cached so far was built for the old entry point: drop them locally and from the
		// global cache (whose keys use the old index) before switching, so none are returned or orphaned.
		for (const auto& Entry : Objects->Functions)
		{
			GetMetalCompiledShaderCache().Remove(GetCompiledShaderKey(Entry.Key));
		}
		Objects->Functions.Empty();
		LibraryFunctionIndex = FunctionIndex;
	}
	else if (MTLFunctionPtr* Cached = Objects->Functions.Find(SpecConstHash))
	{
		// Another thread won the write lock first and populated Functions after we dropped the read lock.
		return *Cached;
	}

	const FMetalCompiledShaderKey Key = GetCompiledShaderKey(SpecConstHash);
	Objects->CompiledShaderCacheKeys.Add(Key);

	if (MTLFunctionPtr GlobalCached = GetMetalCompiledShaderCache().Find(Key).Function)
	{
		Objects->Functions.Add(SpecConstHash, GlobalCached);
		return GlobalCached;
	}

	// Build the function descriptor, selecting name by index for geometry emulation or by CRC hash otherwise.
	NS::String* Name = (LibraryFunctionIndex != -1) ? (NS::String*)Library->functionNames()->object(LibraryFunctionIndex) : FStringToNSString(GetFunctionName());
	MTL::FunctionDescriptor* Descriptor = MTL::FunctionDescriptor::alloc()->init();
	ON_SCOPE_EXIT { Descriptor->release(); };
	Descriptor->setName(Name);
	if (bCompileToBinary)
	{
		Descriptor->setOptions(MTLFunctionOptionCompileToBinary);
	}

	MTL::FunctionConstantValues* ConstantValues = BuildFunctionConstantValues(SpecConstants);
	ON_SCOPE_EXIT { if (ConstantValues) { ConstantValues->release(); } };
	if (ConstantValues)
	{
		Descriptor->setConstantValues(ConstantValues);
	}

	UE_CLOGF(!Library, LogMetal, Fatal,
		"GetCompiledFunction: Library is null! SourceLen=%u, SourceCRC=%u, bAsync=%d, FunctionIndex=%d",
		SourceLen, SourceCRC, bAsync, FunctionIndex);

	if (bAsync)
	{
		NS::Array* FunctionNames = Library->functionNames();
		check(FunctionNames->count());

		// Capture Key and Library by value; the Library smart pointer keeps the MTLLibrary alive until the callback fires.
		// The Descriptor lifetime is bounded by this scope's ON_SCOPE_EXIT — Metal's newFunction retains it as needed.
		// Once the shader's objects are destroyed or released, the result must not repopulate the cache.
		const TWeakPtr<FMetalShaderObjects> WeakObjects = Objects;
		Device.GetCompiler()->GetFunctionAsync(Library, Descriptor,
			[Key, Lib = Library, WeakObjects](FMetalFunctionResult FuncResult)
			{
				UE_CLOGF(!FuncResult.bSuccess, LogMetal, Error,
					"Failed to create function: %ls", *NSStringToFString(FuncResult.Error->description()));
				check(FuncResult.bSuccess);
				if (const TSharedPtr<FMetalShaderObjects> PinnedObjects = WeakObjects.Pin())
				{
					FScopeLock ReleasedScopeLock(&PinnedObjects->ReleasedLock);
					if (!PinnedObjects->bReleased)
					{
						GetMetalCompiledShaderCache().Add(Key, Lib, FuncResult.Function);
					}
				}
			});

		return MTLFunctionPtr();
	}

	FMetalFunctionResult FuncResult = Device.GetCompiler()->GetFunction(Library, Descriptor);
	UE_CLOGF(!FuncResult.bSuccess, LogMetal, Error,
		"Failed to create function: %ls", *NSStringToFString(FuncResult.Error->description()));
	UE_CLOGF(!FuncResult.bSuccess, LogMetal, Fatal,
		"*********** Error\n%ls", *NSStringToFString(GetSourceCode()));
	check(FuncResult.Function);

	{
		// Released or unloaded while this was compiling: hand the function out, but cache nothing of the stale library.
		FScopeLock ReleasedScopeLock(&Objects->ReleasedLock);
		if (!Objects->bReleased && Objects->Library == Library)
		{
			GetMetalCompiledShaderCache().Add(Key, Library, FuncResult.Function);
			Objects->Functions.Add(SpecConstHash, FuncResult.Function);
		}
	}

	return FuncResult.Function;
}
